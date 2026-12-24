#pragma once
#include <stdint.h>
#include <string.h>

namespace Drive {
// https://psx-spx.consoledev.net/cdromdrive/#cdrom-secret-unlock-commands
// Send returns true for a normal acknowledgement and fills the zero-padded
// reply for both acknowledgements and errors. Only a sector read proves access.
template <class Send>
bool requestUnlock(uint8_t (&reply)[16], Send send) {
    if (!send(0x19, "\x22")) return false;
    const char* region;
    if (!memcmp(reply, "for U/C", sizeof "for U/C")) region = "of America";
    else if (!memcmp(reply, "for Europe", sizeof "for Europe")) region = "(Europe)";
    else return false;

    const char* const params[] = {"", "Licensed by", "Sony", "Computer", "Entertainment", region, ""};
    for (unsigned i = 0; i < sizeof params / sizeof *params; ++i) {
        // INT5 with error 40h is the normal reply, even on success.
        // Other errors (e.g. a lid change) interrupt the sequence.
        if (send(0x50 + i, params[i]) || !(reply[0] & 1) || reply[1] != 0x40) return false;
    }
    return true;
}
}  // namespace Drive
