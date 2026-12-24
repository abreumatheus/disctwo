#define NEWLIB_PORT_AWARE
#include <kernel.h>
#include <unistd.h>
#include "device.h"
#include "scan.h"

int main(void) {
    init_card();
    screen("Insert your PS1 card in slot 2 now.");
    line(8, WHITE, "Automatic check. No controller required.");
    byte probe[FRAME_BYTES];
    for (int attempt = 1; ; ++attempt) {
        line(10, GOLD, "Looking for a PS1 card    %3d / 120", attempt);
        if (!read_frame(0, probe)) break;
        show_error(0);
        if (timed_out) halt("Slot 2 driver timed out.");
        if (attempt == 120) halt("No valid PS1 response. Restart to try again.");
        usleep(500000);
    }
    screen("Card detected. Leave it connected until both passes finish.");
    Scan s = scan_card();
    if (s.status != SCAN_OK) {
        show_error(s.frame);
        if (timed_out) halt("Slot 2 driver timed out.");
        halt(s.status == READ_ERROR ? "Read failed." : "Data changed between reads.");
    }
    screen("Finished. Both reads agree. No card writes.");
    line(9, WHITE, "Card CRC32       %08X", s.crc);
    line(11, WHITE, "disctwo CRC32    %08X", (unsigned)IMAGE_CRC);
    line(14, s.crc == IMAGE_CRC ? GREEN : GOLD, "%s",
         s.crc == IMAGE_CRC ? "CRC matches disctwo." : "CRC differs from disctwo.");
    line(16, WHITE, "MC signature     %s", s.mc_header ? "present" : "missing");
    line(18, WHITE, "64 KiB halves    %s", s.same_halves ? "identical" : "different");
    if (s.same_halves) line(20, GOLD, "Possible mirrored storage. Capacity unconfirmed.");
    line(23, WHITE, "Power off before removing the card.");
    for (;;) SleepThread();
}
