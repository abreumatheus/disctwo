#include "gmp3.h"
/* Third-party: minimp3 (https://github.com/lieff/minimp3), CC0-1.0.
 * minimp3 supplies the integer parsing (frame sync, side info, scalefactors). Its floating-point decoder is never
 * called, so the linker drops it. Its Huffman and window tables are converted by tools/gentab.py. */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"

extern const u32 gmp3_gain4[4], gmp3_aa[], gmp3_tw[], gmp3_dft9_tab[], gmp3_dct[24], gmp3_poly_tab[17 * 20], gmp3_short_tab[40];
extern const u8 gmp3_quad[2][64];
extern const u16 gmp3_huff_runs[], gmp3_huff_info[32][4];       /* info: offset, first-level bits, second-level bits, linbits */
extern u16 gmp3_huff_tab[];
extern const s16 gmp3_cur[144], gmp3_prv[72], gmp3_nxt[18], gmp3_swin[24];

struct seg { int pairs; const u16 *tab; int sh1, linbits; u32 gm; int gs, sh2; };
struct bits { const u8 *p; u32 cache; int n; };          /* n = valid bits - 17; p is even */

u32  gmp3_huff(s32 *out, const struct seg *s, struct bits *b, const u32 *pow43);
void gmp3_ms(s32 *m, s32 *s, int n, int shift);
void gmp3_shift(s32 *x, int n, int shift);
void gmp3_halve(u32 *xt, int n);
void gmp3_alias(u32 *xt, int boundaries, const u32 *mats);
void gmp3_twiddle(u32 *xt, int subbands, const u32 *mats);
u32  gmp3_dft9(const u32 *xt, u32 *z, int subbands, const u32 *mats);
void gmp3_window(const u32 *z, s32 *prev, s32 *y, int pairs, const u32 *mats);
void gmp3_narrow(const u32 *xt, s16 *dst, int n);
u32  gmp3_short6(const s16 *h, u32 *z, s32 *np, int subbands, const u32 *mats);
void gmp3_ola(const s32 *u, const s32 *v, s32 *y1, s32 *y2, int pairs, const u32 *mats, int add);
u32  gmp3_dct32(const s32 *y, u32 *w, int shift);
void gmp3_poly(u32 *wl, u32 *wr, const u32 *coef, s16 *out1, s16 *out2);

#define SPAD ((volatile u32 *)0x1f800000)
#define QD 26                       /* fraction bits of the dequantised spectrum */
#define HEADROOM_BITS 14            /* spectrum is scaled so its peak lies in [2^13, 2^14) */
#define MIN_SCALE 13
#define MAX_SCALE 24

static int clz(u32 x) { int n = 0; if (!x) return 32; if (!(x >> 16)) n += 16, x <<= 16; if (!(x >> 24)) n += 8, x <<= 8; if (!(x >> 28)) n += 4, x <<= 4; if (!(x >> 30)) n += 2, x <<= 2; return n + !(x >> 31); }
static s32 clamp16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* x^(4/3) in Q13, rounded, for x up to 15 + 8191. Computed because its 32 KB hardly compress on the memory card.
 * Each entry is the largest y with (2y-1)^3 <= x^4 * 2^42, found bit by bit above the previous one. The low 32 bits
 * of the cube can't matter: those of the right side are 0, and the cube is odd. */
static u32 gmp3_pow43[8207];
static void fill_pow43(void) {
  u32 x, y = 0, step;
  for (x = 1; x < 8207; x++) {
    const u64 x4 = (u64)(x * x) * (x * x) << 10;
    for (step = 1 << 17; step; step >>= 1) {
      const u32 a = 2 * (y + step) - 1; const u64 a2 = (u64)a * a;
      if ((a2 >> 32) * a + ((a2 & 0xffffffff) * a >> 32) < x4) y += step;
    }
    gmp3_pow43[x] = y;
  }
}

/* Expand the Huffman tables, see tools/gentab.py: 53 KB from 3 KB. */
static void fill_huff(void) {
  const u16 *in = gmp3_huff_runs; u16 *out = gmp3_huff_tab; int t;
  for (t = 0; t < 32; t++) {
    const u16 *h = gmp3_huff_info[t]; int bits = h[1], left = 1 << bits, subs = 0;
    if (!bits || gmp3_huff_tab + h[0] != out) continue;                 /* unused, or the same as an earlier one */
    while (left) {
      const int v = *in++; int n = 1;
      if (v < 1024) subs++; else n <<= bits - (v >> 10);
      for (left -= n; n; n--) *out++ = v;
      if (!left) bits = h[2], left = subs << bits, subs = 0;            /* on to the second level */
    }
  }
}

void gmp3_init(gmp3 *d) {
  int i;
  if (!gmp3_pow43[1]) fill_pow43(), fill_huff();
  memset(d, 0, sizeof *d);
  d->mat_key = -1;
  for (i = 0; i < 2 * 612; i++) d->xt[0][i] = 1 << 16;
  d->prev_scale[0] = d->prev_scale[1] = MAX_SCALE;
}

/* --- bit reader for the few things C reads (count1 region) --- */
static void fill(struct bits *b) { if (b->n < 0) { b->cache |= (u32)(b->p[0] << 8 | b->p[1]) << (-1 - b->n); b->p += 2; b->n += 16; } }
static void start(struct bits *b, const u8 *p, int bit) {
  b->cache = 0; b->n = -17;
  if (bit) { b->cache = (u32)*p++ << (24 + bit); b->n = -9 - bit; }
  if ((u32)p & 1) { b->cache |= (u32)*p++ << (7 - b->n); b->n += 8; }
  b->p = p; fill(b);
}
static int consumed(const struct bits *b, const u8 *p0) { return (b->p - p0) * 8 - (b->n + 17); }

static void gain(struct seg *s, int g) {   /* g in quarter-octave steps of attenuation */
  int net = QD - 12 - (g >> 2);
  s->gm = gmp3_gain4[g & 3]; s->gs = 0;
  if (net >= 0) s->gs = net > 17 ? 17 : net; else s->gm = -net > 30 ? 0 : s->gm >> -net;
}

/* Scalefactors as integers. Third-party: adapted from minimp3's L3_decode_scalefactors (CC0-1.0), both tables
 * included; without intensity stereo and the float output. */
static void scalefactors(const L3_gr_info_t *g, u8 *ist, bs_t *bs, u8 *scf, int mpeg1) {
  static const u8 parts[4][2][4] = { { { 6, 5, 5, 5 }, { 9, 9, 6, 12 } }, { { 6, 5, 5, 5 }, { 9, 9, 9, 9 } }, { { 6, 5, 7, 3 }, { 9, 9, 12, 6 } }, { { 11, 10, 0, 0 }, { 18, 18, 0, 0 } } };
  static const u8 sizes[16] = { 0,1,2,3, 12,5,6,7, 9,10,11,13, 14,15,18,19 }, mod[3][4] = { { 5, 5, 4, 4 }, { 5, 5, 4, 1 }, { 4, 3, 1, 1 } };
  int s = g->scalefac_compress, k = 0, i; u8 size[4];
  if (mpeg1) s = sizes[s], size[0] = size[1] = s >> 2, size[2] = size[3] = s & 3;
  else {                                   /* 400 + 100 + 12 combinations of the four sizes */
    if (s >= 500) s -= 500, k = 2; else if (s >= 400) s -= 400, k = 1;
    for (i = 3; i >= 0; i--) size[i] = s % mod[k][i], s /= mod[k][i];
    k++;
  }
  L3_read_scalefactors(scf, ist, size, parts[k][g->block_type == 2], bs, mpeg1 ? g->scfsi : 0);
}

/* Huffman-decode and dequantise one granule/channel. Returns end of nonzero data, or < 0. */
static int spectrum(gmp3 *d, const L3_gr_info_t *g, const u8 *scf, int ms, const u8 *p, int bit, int nbits, int ch, u32 *mag) {
  static const u8 pre[22] = { 0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2,0 };
  struct seg segs[48], *s = segs, bands[40]; struct bits b; s32 *x = d->x[ch]; short edge[40];
  int nb = g->n_long_sfb + g->n_short_sfb, i, c, w, r1, r2, big, pos, band, sm = 2 * (g->scalefac_scale + 1), gg = 210 - g->global_gain + (ms ? 2 : 0);

  for (c = w = pos = 0; c < nb; c++) {       /* 22 long bands, or 13 short bands x 3 windows */
    gain(&bands[c], gg + sm * scf[c] + (g->n_short_sfb ? 8 * g->subblock_gain[w] : g->preflag ? sm * pre[c] : 0));
    edge[c] = pos += g->sfbtab[c]; if (++w == 3) w = 0;
  }
  r1 = edge[g->region_count[0]]; i = g->region_count[0] + g->region_count[1] + 1; r2 = edge[i < nb ? i : nb - 1];
  big = g->big_values * 2; if (big > 576) return -1;
  for (pos = 0, band = 0; pos < big; s++) {
    int reg = pos < r1 ? 0 : pos < r2 ? 1 : 2, end = reg == 0 ? r1 : reg == 1 ? r2 : 576, t = g->table_select[reg]; const u16 *h = gmp3_huff_info[t];
    if (end > big) end = big;
    if (end > edge[band]) end = edge[band];
    *s = bands[band]; s->pairs = (end - pos) >> 1;
    if (t == 4 || t == 14) return -1;          /* not defined by the standard */
    s->tab = t ? gmp3_huff_tab + h[0] : 0; s->sh1 = 32 - h[1]; s->sh2 = 32 - h[2]; s->linbits = h[3];
    pos = end; if (pos == edge[band]) band++;
  }
  s->pairs = 0;
  start(&b, p, bit);
  *mag = gmp3_huff(x, segs, &b, gmp3_pow43);

  { /* count1 region: quadruples of 0/+-1 */
    const u8 *q = gmp3_quad[g->count1_table];
    s32 one = 0; int e = 0;
    while (pos <= 572) {
      if (consumed(&b, p) - bit >= nbits) break;
      fill(&b);
      int cw = q[b.cache >> 26], len = cw >> 4, save = pos; b.cache <<= len; b.n -= len;
      for (i = 8; i; i >>= 1, pos++) {
        if (pos >= e) { if (pos >= edge[band]) band++; e = edge[band]; one = (s32)(((u64)8192 * bands[band].gm) >> 32) << bands[band].gs; }
        if (!(cw & i)) x[pos] = 0;
        else { x[pos] = (s32)b.cache < 0 ? -one : one; b.cache <<= 1; b.n--; *mag |= one; }
      }
      if (consumed(&b, p) - bit > nbits) { pos = save; break; }     /* ran into padding: drop the quad */
    }
  }
  if (consumed(&b, p) - bit > nbits + 7 && pos <= big) return -1;
  for (i = pos; i & 1; i++) x[i] = 0;
  return i;
}

/* --- fallback: same maths in C, saturating. Rare. --- */
static void dct32_clamped(u32 *w, int shift) {  /* redo only the final recombination, from scratchpad */
  const volatile s32 *e0 = (volatile s32 *)SPAD + 0x28, *e1 = e0 + 8, *o0 = e0 + 16, *o1 = e0 + 24; int m, i; s16 *h = (s16 *)w; s32 c[4];
#define AT(a, i) ((i) < 8 ? (a)[i] : 0)
  for (m = 0; m < 8; m++) { s32 dd = o1[m] + AT(o1, m + 1);
    c[0] = e0[m]; c[1] = o0[m] + dd; c[2] = e1[m] + AT(e1, m + 1); c[3] = dd + AT(o0, m + 1);
    for (i = 0; i < 4; i++) { int k = 4 * m + i; s32 v = clamp16(c[i] >> shift); if (k >= 16) h[(k - 16) * 66] = v; if (k <= 16) h[(16 - k) * 66 + 3] = v; } }
}

/* Matrices for gmp3_window. Block type 2 has all-zero window entries: its share is added by overlap_short. */
static void build_mats(gmp3 *d, int bt, int bp, int dc, int dp) {
  int i, o, key = bt | bp << 2 | dc << 4 | dp << 9;
  if (d->mat_key == key) return;
  d->mat_key = key;
  for (i = 0; i < 9; i++) { const s16 *c = gmp3_cur + bt * 36 + i * 4, *p = gmp3_prv + bp * 18 + i * 2, *n = gmp3_nxt + i * 2;
    for (o = 0; o < 2; o++) { u32 *m = d->mats[i][o]; int s1 = o & i ? -1 : 1, s2 = o & (17 - i) ? -1 : 1;
#define P2(a, b) (((a) & 0xffff) | (u32)(b) << 16)
      m[0] = P2(s1 * c[0] >> dc, s1 * c[1] >> dc); m[1] = P2(s1 * p[0] >> dp, s2 * c[2] >> dc);
      m[2] = P2(s2 * c[3] >> dc, s2 * p[1] >> dp); m[3] = P2(n[0], n[1]); m[4] = 0; } }
}

/* One overlap of two short windows, centred on output `mid`: u is the falling window, v the rising one (either may be 0). */
static void overlap_short(gmp3 *d, int mid, const s32 *u, const s16 *wu, int du, const s32 *v, const s16 *wv, int dv, int pairs, int add) {
  int q, o; u32 m[2][5];
  m[0][3] = m[0][4] = m[1][3] = m[1][4] = 0;
  for (q = 0; q < 3; q++) { int t1 = mid - 1 - q, t2 = mid + q;
    int a = u ? -wu[8 - q] >> du : 0, b = v ? wv[2 - q] >> dv : 0, c = u ? -wu[9 + q] >> du : 0, e = v ? -wv[3 + q] >> dv : 0;
    for (o = 0; o < 2; o++) { int s1 = o & t1 ? -1 : 1, s2 = o & t2 ? -1 : 1; m[o][0] = s1 * a & 0xffff; m[o][1] = P2(s1 * b, s2 * c); m[o][2] = P2(0, s2 * e); }
    gmp3_ola((u ? u : v) + (u ? q : 0), v ? v - q : u, d->y[t1], d->y[t2], pairs, m[0], add); }
}

/* One granule of one channel: spectrum (scaled by 2^scale) -> synthesis history. */
static void hybrid(gmp3 *d, int ch, int bt, int nz, int scale, const u8 *width) {
  static s16 h[3][192] __attribute__((aligned(4)));
  u32 *x = d->xt[ch]; s32 *old = d->prev[ch][d->prev_buf[ch]][0], *new = old; int nb, nw, t, sb, c, w, bp = d->prev_type[ch], sy, dc, dp;
  while (nz > 1 && !((x[nz - 1] | x[nz - 2]) & 0xffff)) nz -= 2;   /* lines that rounded to zero cost nothing */
  if (bt == 2) { short sfb[14];
    for (t = c = 0; c < 14; c++) { sfb[c] = t; t += width[3 * c]; }
    for (c = 0; sfb[c] * 3 < nz; c++) ;                    /* bands with data */
    nb = (sfb[c] + 5) / 6; for (t = nz; t < sfb[c] * 3; t++) x[t] = 1 << 16;
    for (w = 0; w < 3; w++) { const u32 *s = x; int i;
      for (i = 0; i < c; i++) { int n = sfb[i + 1] - sfb[i]; gmp3_narrow(s + w * n, h[w] + sfb[i], n); s += 3 * n; }
      for (t = sfb[c]; t < nb * 6; t++) h[w][t] = 0; }
  } else {
    nb = (nz + 7) / 18 + 1; if (nb > 32) nb = 32;
    for (t = nz; t < nb * 18; t++) x[t] = 1 << 16;
  }
  nw = nb > d->prev_nb[ch] ? nb : d->prev_nb[ch]; nw = (nw + 1) & ~1; if (!nw) nw = 2;
  if (bt == 2 || bp == 2) { d->prev_buf[ch] ^= 1; new = d->prev[ch][d->prev_buf[ch]][0]; }
  /* A resonant subband can outgrow 16 bits: halve this channel's scale and redo just the transform. */
  if (bt == 2) {
    while (nb && gmp3_short6(h[0], d->z[0], new, nb, gmp3_short_tab) >> 16) { for (w = 0; w < 3; w++) for (t = 0; t < nb * 6; t++) h[w][t] = (h[w][t] + 1) >> 1; scale--; d->retries++; }
    memset(new + nb * 9, 0, (nw - nb) * 36);
  } else {
    if (nb > 1) gmp3_alias(x, nb - 1, gmp3_aa);
    gmp3_twiddle(x, nb, gmp3_tw);
    while (gmp3_dft9(x, d->z[0], nb, gmp3_dft9_tab)) { gmp3_halve(x, nb * 18); scale--; d->retries++; }
  }
  memset(d->z[nb], 0, (nw - nb) * 36);
  if (nw < d->y_nb) for (t = 0; t < 18; t++) for (sb = nw; sb < d->y_nb; sb++) d->y[t][sb] = 0;
  d->y_nb = nw;
  sy = scale < d->prev_scale[ch] ? scale : d->prev_scale[ch]; dc = scale - sy; dp = d->prev_scale[ch] - sy;
  if (bt != 2 || bp != 2) {
    build_mats(d, bt, bp, dc, dp);
    /* prev -> next overlap happens in place; for bt == 2 it must not touch the new overlap */
    gmp3_window(d->z[0], bt == 2 ? old : new, d->y[0], nw / 2, d->mats[0][0]);
  }
  { const s16 *wo = gmp3_swin + 12, *wn = gmp3_swin; const s32 *z = (s32 *)d->z[0];   /* windows for old overlap / new data */
    if (bp == 2) overlap_short(d, 3, old, wo, dp, old + 8, wo, dp, nw / 2, bt != 2);
    if (bp == 2 || bt == 2) overlap_short(d, 9, bp == 2 ? old + 3 : 0, wo, dp, bt == 2 ? z + 5 : 0, wn, dc, nw / 2, bt != bp);
    if (bt == 2) overlap_short(d, 15, z, wn, dc, z + 8, wn, dc, nw / 2, bp != 2); }
  d->prev_type[ch] = bt; d->prev_scale[ch] = scale; d->prev_nb[ch] = nb;
  for (t = 0; t < 18; t++) { u32 *w = d->w[ch][0] + 14 + t; if (gmp3_dct32(d->y[t], w, sy - 9) >> 16) { dct32_clamped(w, sy - 9); d->clamps++; } }
}

static int pick_scale(u32 mag) { int s = QD - (32 - clz(mag) - HEADROOM_BITS); return s > MAX_SCALE ? MAX_SCALE : s < MIN_SCALE ? MIN_SCALE : s; }

int gmp3_frame(gmp3 *d, const u8 *in, int len, s16 *pcm, int *used) {
  static s16 waste[18 * 64];
  L3_gr_info_t gi[4]; bs_t bs; u8 scf[40]; const u8 *p; int off = 0, size, begin, keep, late, ms, n, gr, ch, i, j, channels, mpeg1;
  *used = 0;
  if (len < 24) return GMP3_END;             /* the smallest frame: 8 kbps at 24 kHz */
  if (!hdr_valid(d->hdr) || !hdr_compare(d->hdr, in)) { int ff = 0; off = mp3d_find_frame(in, len, &ff, &size); if (!size) return GMP3_END; }
  p = in + off; len -= off;
  if (HDR_GET_LAYER(p) != 1 || HDR_IS_FREE_FORMAT(p)) return GMP3_UNSUPPORTED;
  size = hdr_frame_bytes(p, 0) + hdr_padding(p); if (size > len) return GMP3_END;
  *used = off + size; memcpy(d->hdr, p, 4); d->rate = hdr_sample_rate_hz(p); d->samples = hdr_frame_samples(p); ms = HDR_IS_MS_STEREO(p); channels = 2 - HDR_IS_MONO(p); mpeg1 = !!HDR_TEST_MPEG1(p);
  bs_init(&bs, p + 4, size - 4); if (HDR_IS_CRC(p)) get_bits(&bs, 16);
  if ((begin = L3_read_side_info(&bs, gi, p)) < 0) { d->main_len = 0; return GMP3_BAD; }
  p += 4 + bs.pos / 8; size -= 4 + bs.pos / 8;

  /* bit reservoir: keep the bytes this frame reaches back for, or all we may need later if they are missing */
  late = begin > d->main_len; keep = late ? d->main_len < 511 ? d->main_len : 511 : begin;
  memmove(d->main, d->main + d->main_len - keep, keep); memcpy(d->main + keep, p, size); d->main_len = keep + size;
  if (late) return GMP3_SKIP;
  bs_init(&bs, d->main, d->main_len); p = in + off;

  for (gr = 0; gr <= mpeg1; gr++) {
    int nz[2], scale[2]; u32 mag[2]; const L3_gr_info_t *g = gi + channels * gr;
    for (i = 0; i < 16; i++) SPAD[i] = gmp3_pow43[i];
    for (i = 0; i < 24; i++) SPAD[16 + i] = gmp3_dct[i];
    for (ch = 0; ch < channels; ch++) {
      int end = bs.pos + g[ch].part_23_length;
      if (g[ch].mixed_block_flag && g[ch].block_type == 2 || HDR_GET_STEREO_MODE(p) == MODE_JOINT_STEREO && HDR_TEST_I_STEREO(p)) return GMP3_UNSUPPORTED;
      scalefactors(&g[ch], d->ist[ch], &bs, scf, mpeg1);
      if (bs.pos > end || end > bs.limit) return GMP3_BAD;
      if ((nz[ch] = spectrum(d, &g[ch], scf, ms, d->main + (bs.pos >> 3), bs.pos & 7, end - bs.pos, ch, &mag[ch])) < 0) return GMP3_BAD;
      bs.pos = end;
    }
    if (ms) {
      n = nz[0] > nz[1] ? nz[0] : nz[1];
      for (ch = 0; ch < 2; ch++) for (i = nz[ch]; i < n; i++) d->x[ch][i] = 0;
      nz[0] = nz[1] = n; scale[0] = scale[1] = pick_scale(mag[0] + mag[1]);
      if (n) gmp3_ms(d->x[0], d->x[1], n, QD - scale[0]);
    } else for (ch = 0; ch < channels; ch++) { scale[ch] = pick_scale(mag[ch]); if (nz[ch]) gmp3_shift(d->x[ch], nz[ch], QD - scale[ch]); }
    for (ch = 0; ch < channels; ch++) hybrid(d, ch, g[ch].block_type, nz[ch], scale[ch], g[ch].sfbtab);
    for (j = 0; j < 17; j++)
      gmp3_poly(d->w[0][j], d->w[channels - 1][j], gmp3_poly_tab + j * 20, pcm + 2 * j, j == 0 || j == 16 ? waste : pcm + 2 * (32 - j));
    pcm += 1152;
  }
  return GMP3_OK;
}
