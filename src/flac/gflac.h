/* gflac - 16-bit mono/stereo FLAC decoder for the PS1: Rice decoding in assembly, prediction on the GTE.
 * ponytail: 16-bit only, blocks up to 4608 samples (the FLAC subset limit up to 48 kHz), CRC-16 not checked (the
 * CD drive already corrects errors). 24-bit files return GFLAC_UNSUPPORTED; decode those with dr_flac. */
#ifndef GFLAC_H
#define GFLAC_H
#include "rt.h"
#define GFLAC_MAX_BLOCK 4608
enum { GFLAC_BAD = -1, GFLAC_UNSUPPORTED = -2 };
typedef struct {
  int rate, channels, bps;
  u32 slow;                          /* samples that needed the 64-bit C predictor */
  s32 *ch[2];                        /* decoded subframes, with room for 12 words before and 9 after */
} gflac;
/* Parse the metadata. Returns the offset of the first frame, or < 0. */
int gflac_open(gflac *f, const u8 *in, int len);
/* Decode one frame. Returns the number of stereo pairs, 0 at the end, or < 0. *used = input bytes consumed. */
int gflac_frame(gflac *f, const u8 *in, int len, s16 *pcm, int *used);
#endif
