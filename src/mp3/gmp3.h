/* gmp3 - MPEG-1, 2 and 2.5 Layer III decoder for the PS1, synthesis on the GTE.
 * ponytail: no mixed blocks or intensity stereo (LAME does not emit them); those frames return GMP3_UNSUPPORTED.
 * minimp3 has the missing pieces if such files ever matter. */
#ifndef GMP3_H
#define GMP3_H
#include "rt.h"
enum { GMP3_OK = 0, GMP3_END = 1, GMP3_SKIP = 2, GMP3_BAD = -1, GMP3_UNSUPPORTED = -2 };
typedef struct {
  int rate, samples;                 /* of the last frame: samples is 1152, or 576 below 32 kHz */
  u8 hdr[4];                         /* previous frame header */
  u8 ist[2][40];                     /* scalefactors the second granule may reuse */
  int main_len; u8 main[511 + 1441 + 7]; /* main data: up to 511 bytes from earlier frames plus this one's */
  s32 x[2][612];                     /* dequantised spectrum */
  u32 xt[2][612];                    /* normalised spectrum: 1<<16 | s16. Must directly follow x (XT in gmp3_asm.S) */
  u32 z[32][9];                      /* DFT output, packed im:re */
  s32 prev[2][2][32][9]; int prev_buf[2]; /* overlap (half an IMDCT at 1/sqrt2 scale, the rest is symmetry), double-buffered */
  s32 y[18][32];                     /* subband samples */
  u32 w[2][17][33];                  /* synthesis history: 14 old + 18 new slots + 1 */
  u32 mats[9][2][5]; int mat_key;    /* cached window matrices */
  int prev_type[2], prev_scale[2], prev_nb[2], y_nb;
  u32 retries, clamps;               /* how often the rescale-and-retry / clamping fallbacks ran */
} gmp3;
void gmp3_init(gmp3 *d);
/* Decode one frame into d->samples stereo pairs, also when it is mono. *used = input bytes consumed. */
int gmp3_frame(gmp3 *d, const u8 *in, int len, s16 *pcm, int *used);
#endif
