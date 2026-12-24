/* Runs the cover decoder on the PC: art kind file [piece] > pixels. Prints "w h" or what went wrong to stderr. See art.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "art.h"
static u16 out[ART_SIDE][ART_SIDE]; static u32 rows;
void art_row(u32 y, const u16 *p, u32 w) { if (y != rows++ || y >= ART_SIDE || w > ART_SIDE) abort(); memcpy(out[y], p, w * 2); }
int main(int argc, char **argv) {
  FILE *f = fopen(argv[2], "rb"); fseek(f, 0, SEEK_END); u32 n = ftell(f), at = 0, w, h, piece = argc > 3 ? atoi(argv[3]) : 8192, last = 0, steps = 0; int r;
  u8 *d = malloc(n + 1); rewind(f); if (fread(d, 1, n, f) != n) return 2;
  art_open(atoi(argv[1]), n);
  while ((r = art_step()) < ART_DONE) {
    u32 p = art_progress(); if (p < last || p > 100) abort(); last = p;
    if (++steps > 50000000) abort();                          /* never ends */
    if (r != ART_FEED) continue;
    if (at == n) { art_end(); continue; }
    u32 k = n - at < piece ? n - at : piece; u8 *c = malloc(k); memcpy(c, d + at, k); at += art_feed(c, k); free(c);
  }
  free(d); fclose(f); art_size(&w, &h);
  if (r != ART_DONE) { fprintf(stderr, r == ART_BIG ? "big\n" : "bad\n"); return 0; }
  if (rows != h) abort();
  fprintf(stderr, "%u %u read %u%%\n", w, h, n ? at / (n / 100 + 1) : 0);
  for (at = 0; at < h; at++) fwrite(out[at], 2, w, stdout);
  return 0;
}
