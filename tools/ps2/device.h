#pragma once
#include "wire.h"
#define WHITE 0xf6efeb
#define GOLD  0x48b8ff
#define GREEN 0xa3ee76
#define RED   0x8080ff

extern int timed_out;
void line(int y, unsigned color, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void screen(const char *title);
void halt(const char *reason) __attribute__((noreturn));
void module(const char *name, void *binary, int size);
void init_card(void);
void show_error(int frame);
void progress(const char *stage, int done);
int read_frame(int frame, byte *dst);

#define LOAD(name) do { extern byte name##_irx[]; extern unsigned int size_##name##_irx; \
    module(#name, name##_irx, size_##name##_irx); } while (0)

