#define NEWLIB_PORT_AWARE
#include "input.h"
#ifdef _EE
#include <io_common.h>
#include <fileXio_rpc.h>
#include <unistd.h>
#else
#include "mock_usb.h"
#endif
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

// One new press at a time. A held direction repeats.
static unsigned tap(void) {
    static unsigned last;
    static int held;
    for (;;) {
        unsigned down = buttons();
        if (down != last) {
            last = down;
            held = 0;
            if (down) return down;
        } else if (down & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT) && ++held > 20 && held % 4 == 0) {
            return down;
        }
    }
}

enum { ROWS = 12 };

static void row(int i, int at, int count) {
    int y = 10 + i % ROWS;
    if (i >= count) line(y, WHITE, " ");
    else line(y, i == at ? GOLD : WHITE, "%c %s%s", i == at ? '>' : ' ',
              tail(entries[i].name, 68), entries[i].folder ? "/" : "");
}

static void choose(void) {
    for (;;) {
        screen("Choose the memory card image (.mcr or .mcd)");
        line(8, GREEN, "%s", tail(folder, 70));
        int count = list_folder();
        if (count < 0) line(10, RED, "%s", usb_error);
        if (count == 0) line(10, WHITE, "No .mcr or .mcd files in this folder.");
        line(23, WHITE, "X Open    CIRCLE Back    UP/DOWN Move    LEFT/RIGHT Page");
        int at = 0, shown = -1, opened = -1;
        while (opened < 0) {
            if (count > 0 && at != shown) {
                int top = at - at % ROWS;
                if (shown >= top && shown < top + ROWS) row(shown, at, count), row(at, at, count);
                else for (int i = top; i < top + ROWS; ++i) row(i, at, count);
                shown = at;
                line(22, WHITE, "%d of %d", at + 1, count);
            }
            unsigned key = tap();
            if (key == PAD_CIRCLE) {
                if (!parent_folder()) return;
                break;
            }
            if (count <= 0) continue;
            if (key == PAD_UP) at = at ? at - 1 : count - 1;
            if (key == PAD_DOWN) at = at + 1 < count ? at + 1 : 0;
            if (key == PAD_LEFT) at = at > ROWS ? at - ROWS : 0;
            if (key == PAD_RIGHT) at = at + ROWS < count ? at + ROWS : count - 1;
            if (key == PAD_CROSS && (opened = open_entry(at)) < 0) line(22, RED, "%s", usb_error);
        }
        if (opened == 1) return;
    }
}

int confirm(unsigned int old_crc, unsigned int new_crc) {
    screen("Confirm replacement of the PS1 card in slot 2");
    line(9, GREEN, "Backup verified    %s", backup);
    line(11, WHITE, "Current card       CRC32 %08X", old_crc);
    line(12, WHITE, "New contents       CRC32 %08X", new_crc);
    line(13, GOLD, "%s", tail(image, 70));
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
        const char *problem = !mounted ? usb_error : image[0] ? inspect_image(&crc) : "No file chosen yet.";
        screen(mounted ? "Insert your PS1 memory card in slot 2 now." :
                         "USB unavailable. Connect one FAT32 drive.");
        if (problem) line(8, RED, "%s", usb_error[0] ? usb_error : problem);
        else line(8, GREEN, "Ready to write    CRC32 %08X", crc);
        line(9, WHITE, "%s", tail(image, 70));
        line(11, WHITE, "SELECT      Recheck USB");
        if (mounted) {
            line(13, GOLD, "START       Choose a file");
            line(15, GOLD, "X           Back up card to USB");
        }
        if (!problem) {
            line(17, WHITE, "TRIANGLE    Compare card with the file");
            line(19, WHITE, "SQUARE      Back up, then offer to write the file");
        }
        line(21, WHITE, "Slot 1 is never accessed by this utility.");
        line(23, WHITE, "Power off from this menu when finished.");
        unsigned key = press(PAD_CROSS | PAD_TRIANGLE | PAD_SQUARE | PAD_SELECT | PAD_START);
        if (key & (key - 1) || key == PAD_SELECT) continue;
        if (mounted && key == PAD_START) choose();
        if (key == PAD_START) continue;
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
        // Only a hint: a real card with disctwo lite on it has equal halves too.
        if (mode == BACKUP && r.verified && r.same_halves)
            line(21, GOLD, "Both halves are the same. This may be a 64 KB card.");
        if (timed_out) halt("Card driver timed out. Do not retry until restart.");
        line(23, WHITE, "CIRCLE    Back to menu");
        press(PAD_CIRCLE);
    }
}
