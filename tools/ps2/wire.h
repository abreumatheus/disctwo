#pragma once

#define CARD_RPC 0x44543243
enum { READ_FRAME = 1, WRITE_FRAME = 2 };
enum { FRAME_BYTES = 128, FRAMES = 1024, CARD_BYTES = FRAMES * FRAME_BYTES };
typedef unsigned char byte;

// One SIF transaction per physical frame. Only memory card port 2 exists here.
typedef struct {
    int frame, result;
    unsigned int status, response;
    byte data[FRAME_BYTES];
} Message;
