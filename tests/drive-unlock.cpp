// Host-side check of command order, parameters and replies. No console or BIOS needed.
#include "../src/player/drive-unlock.hh"
#include <cassert>
#include <cstdio>

static void check(const char* drive, const char* expected, unsigned interrupt = 0) {
    uint8_t reply[16]{};
    unsigned calls = 0;
    const char* args[] = {"", "Licensed by", "Sony", "Computer", "Entertainment", expected, ""};
    bool sent = Drive::requestUnlock(reply, [&](uint8_t cmd, const char* param) {
        ++calls;
        if (calls == 1) {
            assert(cmd == 0x19 && !strcmp(param, "\x22"));
            if (!drive) return false;
            strcpy(reinterpret_cast<char*>(reply), drive);
            return true;
        }
        assert(expected && calls <= 8 && cmd == 0x50 + calls - 2);
        assert(!strcmp(args[calls - 2], param) && strlen(param) <= 16);
        memset(reply, 0, sizeof reply);
        reply[0] = calls % 2 ? 0x11 : 0x03;  // lid open or spindle running
        reply[1] = calls == interrupt ? 0x08 : 0x40;
        return false;  // INT5
    });
    assert(sent == (expected && !interrupt));
    assert(calls == (interrupt ? interrupt : expected ? 8u : 1u));
}

int main() {
    check("for U/C", "of America");
    check("for Europe", "(Europe)");
    check("for Japan", nullptr);
    check("for U/C?", nullptr);
    check("for U/", nullptr);
    check(nullptr, nullptr);
    for (unsigned i = 2; i <= 8; ++i) check("for U/C", "of America", i);
    puts("Drive command checks passed");
}
