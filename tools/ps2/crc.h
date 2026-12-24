#pragma once
#include "wire.h"

static unsigned int crc32(const byte *data) {
    unsigned int crc = ~0u;
    for (int i = 0; i < CARD_BYTES; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}
