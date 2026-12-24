#pragma once
#include "wire.h"

enum ScanStatus { SCAN_OK, READ_ERROR, UNSTABLE_DATA };
typedef struct {
    enum ScanStatus status;
    int frame;
    unsigned crc;
    int same_halves;
    int mc_header;
} Scan;
Scan scan_card(void);
