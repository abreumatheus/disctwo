/* 16-bit PCM through the PS1's 4-bit ADPCM voices. ADPCM with filter 0 and shift 0 plays each nibble n as n * 4096, unaltered.
 * So every channel uses four voices, one per nibble of the sample, at volumes 1, 1/16, 1/256 and 1/4096; the mixer adds them up.
 * The voices' interpolation filter dulls the treble (-2.5 dB at 10 kHz, -5 dB at 15 kHz); a 7-tap filter undoes that first. */
#ifndef OUT_H
#define OUT_H
#include "rt.h"
#ifdef __cplusplus
extern "C" {
#endif
#define OUT_UNIT 252                  /* stereo samples per call: 9 ADPCM blocks per voice */
#define OUT_PLANE 576                 /* bytes between voices in the output: 4 calls make one batch of 36 blocks */
/* pcm: stereo samples; 3 before and 3 after the unit are read too. out: voice v's blocks go to out + v * OUT_PLANE.
 * Voices 0-3 are the left channel's nibbles, lowest first, 4-7 the right's. Uses the scratchpad and the GTE. */
void out_convert(const u32 *pcm, u32 *out);
#ifdef __cplusplus
}
#endif
#endif
