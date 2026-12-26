/* Decodes a JPEG, PNG or TIM cover to at most ART_SIDE x ART_SIDE pixels, in small steps so that music can play meanwhile.
 * One picture at a time. Leaves the GTE alone. Overwrites the scratchpad, where the
 * music decoders keep nothing between calls, and even has its stack there for a while. */
#pragma once
#include "rt.h"

#define ART_SIDE 144
#define ART_MAX_PNG 1000        /* wider or taller pictures are refused */
#define ART_MAX_JPEG 1500
enum { ART_JPEG = 1, ART_PNG, ART_TIM };                    /* kind of file; a TIM has to be 16 bit and no larger than ART_SIDE */
enum { ART_MORE, ART_FEED, ART_DONE, ART_BAD, ART_BIG };    /* what art_step returns; the last two: can't be shown, too many pixels */

void art_open(int kind, u32 size);      /* size of the file, for art_progress */
u32 art_feed(const u8 *p, u32 n);       /* the next n bytes of the file; returns how many it took */
void art_end(void);                     /* there are no more */
int art_step(void);                     /* work for a few ms at most */
u32 art_progress(void);                 /* 0 to 100, never goes back */
void art_size(u32 *w, u32 *h);          /* of the result; w is even */
/* Supplied by the user: receives the result from top to bottom, w pixels of 15 bits with bit 15 set, 4-byte aligned. */
void art_row(u32 y, const u16 *pixels, u32 w);
