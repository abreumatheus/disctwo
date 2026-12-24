#pragma once
#include "../wire.h"

static byte checksum(const byte *p, int size) {
    byte value = 0;
    while (size--) value ^= *p++;
    return value;
}

// PS1 read responses contain an address echo, frame data, XOR and end marker.
// PS2 cards and other peripherals must never advance to the write stage.
static int valid_reply(const byte *rx, int frame, int writing) {
    // Bit 3 means newly inserted. Some third-party cards also set bit 5.
    if ((rx[1] & ~0x28) || rx[2] != 0x5a || rx[3] != 0x5d) return 0;
    if (writing) return rx[135] == 0x5c && rx[136] == 0x5d && rx[137] == 0x47;
    return rx[6] == 0x5c && rx[7] == 0x5d && rx[8] == (frame >> 8) &&
           rx[9] == (frame & 255) && checksum(rx + 8, 130) == rx[138] && rx[139] == 0x47;
}
