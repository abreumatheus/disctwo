#pragma once
#include "wire.h"

enum Mode { BACKUP, COMPARE, RESTORE };

// Platform operations return zero on success.
int read_frame(int frame, byte *dst);
int write_frame(int frame, const byte *src);
int save_new(const byte *src);
int load_backup(byte *dst);
int load_image(byte *dst);
int confirm(unsigned int old_crc, unsigned int new_crc);
void progress(const char *stage, int done);

typedef struct {
    const char *message;
    int frame;
    int different;
    int wrote;
    int verified;
    int same_halves;
    unsigned int crc;
} Result;
const char *inspect_image(unsigned *crc);
Result run_job(enum Mode mode);
