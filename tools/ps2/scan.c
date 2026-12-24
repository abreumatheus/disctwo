#include <string.h>
#include "device.h"
#include "scan.h"
#include "crc.h"

// Keep reading physical frames even when the directory/header is invalid.
Scan scan_card(void) {
    static byte card[CARD_BYTES];
    byte again[FRAME_BYTES];
    for (int pass = 0; pass < 2; ++pass) {
        const char *stage = pass ? "Pass 2 of 2   Checking stability" : "Pass 1 of 2   Reading slot 2";
        for (int frame = 0; frame < FRAMES; ++frame) {
            progress(stage, frame);
            byte *first = card + frame * FRAME_BYTES;
            if (read_frame(frame, pass ? again : first))
                return (Scan){.status = READ_ERROR, .frame = frame};
            if (pass && memcmp(first, again, FRAME_BYTES))
                return (Scan){.status = UNSTABLE_DATA, .frame = frame};
        }
        progress(stage, FRAMES);
    }
    return (Scan){.status = SCAN_OK, .frame = -1, .crc = crc32(card),
                  .same_halves = !memcmp(card, card + CARD_BYTES/2, CARD_BYTES/2),
                  .mc_header = card[0] == 'M' && card[1] == 'C'};
}
