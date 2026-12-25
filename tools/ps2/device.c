#define NEWLIB_PORT_AWARE
#include <kernel.h>
#include <sifrpc.h>
#include <iopcontrol.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <debug.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "device.h"

static SifRpcClientData_t client __attribute__((aligned(64)));
// Give the DMA buffer complete cache lines, separate from application state.
static Message messages[2] __attribute__((aligned(64)));
#define msg messages[0]
int timed_out;

void line(int y, unsigned color, const char *fmt, ...) {
    // One row. The font only has ASCII, but file names can have anything.
    char text[74];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    for (char *c = text; *c; ++c) if (*c < ' ' || *c > '~') *c = '?';
    scr_clearline(y);
    scr_setXY(6, y);
    scr_setfontcolor(color);
    scr_printf("%s", text);
}

void screen(const char *title) {
    scr_clear();
#ifdef READ_ONLY
    line(4, GOLD, "CHECK2     READ ONLY                                SLOT 2");
#else
    line(4, GOLD, "CARD2                                               SLOT 2");
#endif
    line(6, WHITE, "%s", title);
}

void halt(const char *reason) {
    line(24, RED, "%s", reason);
    line(26, WHITE, "Power off before removing the card.");
    for (;;) SleepThread();
}

void module(const char *name, void *binary, int size) {
    int res = -1;
    line(10, WHITE, "Loading %s", name);
    int id = SifExecModuleBuffer(binary, size, 0, NULL, &res);
    if (id < 0 || res < 0 || res == 1) {
        line(12, RED, "Module %s failed (%d, %d)", name, id, res);
        halt("Could not start drivers.");
    }
}

void init_card(void) {
    // Discard the launcher's drivers. Do not start MCMAN or MCSERV.
    sceSifInitRpc(0);
    while (!SifIopReset(NULL, 0)) {}
    while (!SifIopSync()) {}
    sceSifInitRpc(0);
    init_scr();
    scr_setCursor(0);
    screen("Starting drivers. Leave memory card slot 2 empty.");
    if (sbv_patch_enable_lmb() != 0) halt("Cannot load embedded drivers.");
    LOAD(sio2man);
    LOAD(slot2);
    line(10, WHITE, "Connecting to slot 2...");
    for (int i = 0; i < 200 && !client.server; ++i) {
        if (sceSifBindRpc(&client, CARD_RPC, 0) < 0) break;
        usleep(10000);
    }
    if (!client.server) halt("No response from card driver.");
}

static int transact(int cmd, int frame) {
    if (timed_out) return -1;
    msg.frame = frame;
    msg.result = -1;
    if (sceSifCallRpc(&client, cmd, SIF_RPC_M_NOWAIT, &msg, sizeof msg,
                      &msg, sizeof msg, NULL, NULL) < 0) return -1;
    for (int i = 0; i < 2000; ++i) {
        if (!sceSifCheckStatRpc(&client)) return msg.frame == frame ? msg.result : -1;
        usleep(1000);
    }
    timed_out = 1;
    return -1;
}

int read_frame(int frame, byte *dst) {
    if (transact(READ_FRAME, frame)) return -1;
    memcpy(dst, msg.data, FRAME_BYTES);
    return 0;
}

#ifndef READ_ONLY
int write_frame(int frame, const byte *src) {
    memcpy(msg.data, src, FRAME_BYTES);
    return transact(WRITE_FRAME, frame);
}

#endif

void show_error(int frame) {
    line(11, WHITE, "Frame %d    SIO2 %08X    Reply %08X", frame, msg.status, msg.response);
}

void progress(const char *stage, int done) {
    if (done % 32) return;
    if (!done) line(14, WHITE, "%s", stage);
    char bar[33];
    for (int i = 0; i < 32; ++i) bar[i] = i < done / 32 ? '#' : '-';
    bar[32] = 0;
    line(16, GOLD, "[%s]  %4d / 1024", bar, done);
}
