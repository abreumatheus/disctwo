#define NEWLIB_PORT_AWARE
#include "input.h"
#include <io_common.h>
#include <fileXio_rpc.h>
#include <unistd.h>
#include "job.h"
#include "device.h"
#include "usb.h"

static byte pad_area[256] __attribute__((aligned(64)));

static void init_drivers(void) {
    init_card();
    LOAD(iomanX);
    LOAD(fileXio);
    LOAD(padman);
    LOAD(bdm);
    LOAD(bdmfs_fatfs);
    LOAD(usbd);
    LOAD(usbmass_bd);
    line(10, WHITE, "Connecting to USB file service...");
    if (fileXioInit() < 0) halt("Cannot start USB file service.");
    line(10, WHITE, "Opening controller port 1...");
    if (padInit(0) < 0 || !padPortOpen(0, 0, pad_area)) halt("Controller port 1 failed.");
}

static unsigned buttons(void) {
    static unsigned ticks;
    struct padButtonStatus pad = {0};
    usleep(20000);
    int state = padGetState(0, 0);
    int valid;
    unsigned down = poll_pad(state, &pad, &valid);
    if (ticks++ % 12 == 0) {
        const char *label = state == PAD_STATE_DISCONN ? "disconnected" :
            !valid ? "waiting" : (pad.mode >> 4) == PAD_TYPE_DIGITAL ?
            "digital" : "connected";
        line(25, WHITE, "Pad 1  %-12s  state %d   keys %04X   %c",
             label, state, down, "|/-\\"[(ticks / 12) % 4]);
    }
    return down;
}

static unsigned press(unsigned mask) {
    while (buttons() & mask) {}
    unsigned down;
    do down = buttons() & mask; while (!down);
    return down;
}

int confirm(unsigned int old_crc, unsigned int new_crc) {
    screen("Confirm replacement of the PS1 card in slot 2");
    line(9, GREEN, "Backup verified    %s", backup);
    line(11, WHITE, "Current card       CRC32 %08X", old_crc);
    line(12, WHITE, "USB WRITE.MCD      CRC32 %08X", new_crc);
    line(15, RED, "This replaces ALL data on the card in slot 2.");
    line(18, GOLD, "Hold L1 + R1 + START for 2 seconds to write.");
    line(20, WHITE, "CIRCLE    Cancel and keep the backup");
    while (buttons()) {}
    const unsigned chord = PAD_L1 | PAD_R1 | PAD_START;
    for (int held = 0; held < 100;) {
        unsigned down = buttons();
        if (down & PAD_CIRCLE) return 0;
        if (down == chord) ++held;
        else if (held) held = 0;
        else continue;
        if (held % 10 == 0) line(22, GOLD, "Hold    %3d%%", held);
    }
    screen("Keep the card and USB drive connected. Do not power off.");
    line(10, GREEN, "Backup    %s", backup);
    return 1;
}

int main(void) {
    init_drivers();
    for (;;) {
        screen("Checking USB. Leave slot 2 empty on startup.");
        line(10, WHITE, "Waiting for mass:/ (up to 10 seconds)...");
        int mounted = wait_usb() == 0;
        unsigned crc = 0;
        const char *problem = mounted ? inspect_image(&crc) : usb_error;
        screen(mounted ? "Insert your PS1 memory card in slot 2 now." :
                         "USB unavailable. Connect one FAT32 drive.");
        if (problem) line(8, RED, "%s", usb_error[0] ? usb_error : problem);
        else line(8, GREEN, "USB WRITE.MCD    131072 bytes    CRC32 %08X", crc);
        line(10, WHITE, "SELECT      Recheck USB");
        if (mounted) line(12, GOLD, "X           Back up card to USB");
        if (!problem) {
            line(14, WHITE, "TRIANGLE    Compare card with USB WRITE.MCD");
            line(16, WHITE, "SQUARE      Back up, then offer to write WRITE.MCD");
        } else {
            line(14, WHITE, "Compare and restore unavailable. Check USB first.");
        }
        line(20, WHITE, "Slot 1 is never accessed by this utility.");
        line(22, WHITE, "Power off from this menu when finished.");
        unsigned key = press(PAD_CROSS | PAD_TRIANGLE | PAD_SQUARE | PAD_SELECT);
        if (key & (key - 1) || key == PAD_SELECT) continue;
        if (!mounted || (problem && key != PAD_CROSS)) continue;
        usb_error[0] = 0;
        enum Mode mode = key == PAD_SQUARE ? RESTORE : key == PAD_TRIANGLE ? COMPARE : BACKUP;
        screen("Keep the card and USB drive connected. Do not power off.");
        Result r = run_job(mode);
        screen("Slot 2   /   Result");
        line(9, r.frame < 0 && r.verified ? GREEN : GOLD, "%s", r.message);
        if (usb_error[0]) line(11, RED, "%s", usb_error);
        else if (mode == COMPARE && r.different)
            line(11, WHITE, "First different frame    %d of 0-1023", r.frame);
        else if (r.frame >= 0) show_error(r.frame);
        if (r.verified && mode != COMPARE) {
            line(14, GREEN, "Backup    %s", backup);
            line(16, WHITE, "CRC32     %08X", r.crc);
        }
        if (!r.wrote) line(19, WHITE, "No card writes performed.");
        else if (r.frame >= 0) line(19, RED, "Card may be incomplete. Keep the backup.");
        if (timed_out) halt("Card driver timed out. Do not retry until restart.");
        line(23, WHITE, "CIRCLE    Back to menu");
        press(PAD_CIRCLE);
    }
}
