#include "gflac.h"
#include <string.h>

/* Scratchpad: residuals of the current chunk, then the predictor's constants (offsets repeated in gflac_asm.S) */
#define CHUNK 189                    /* samples; a multiple of 9 */
#define RES ((s32 *)0x1f800000)
struct lpc { u32 m[4][5]; s32 c1, c2, shift; };
#define LPC ((struct lpc *)0x1f800300)

struct bits { const u8 *p; u32 cache; int n; };          /* n = valid bits - 17; p is even */
int  gflac_rice(s32 *dst, int n, int k, struct bits *b, const u8 *end);          /* 0 <= k <= 14; nonzero = ran off the end */
int  gflac_lpc(s32 *out, const s32 *res, int groups, int wide);                  /* returns groups of 9 that stayed within 16 bits */
void gflac_out(const s32 *a, const s32 *b, u32 *pcm, int n, int mode);           /* rounds n up to even */

/* --- bit reader --- */
static void fill(struct bits *b) { while (b->n < 0) { b->cache |= (u32)(b->p[0] << 8 | b->p[1]) << (-1 - b->n); b->p += 2; b->n += 16; } }
static void start(struct bits *b, const u8 *p) { b->cache = 0; b->n = -17; if ((u32)p & 1) { b->cache = (u32)*p++ << 24; b->n = -9; } b->p = p; fill(b); }
static u32 get(struct bits *b, int n) { u32 v = b->cache >> (32 - n); b->cache <<= n; b->n -= n; fill(b); return v; }   /* 1..17 bits */
static u32 get32(struct bits *b, int n) { u32 v = 0; if (n > 16) { v = get(b, 16); n -= 16; } return n ? v << n | get(b, n) : v; }
static s32 gets(struct bits *b, int n) { return n ? (s32)(get32(b, n) << (32 - n)) >> (32 - n) : 0; }

static int rice_wide(s32 *dst, int n, int k, struct bits *b, const u8 *end) {   /* k > 14: legal, but 16-bit encoders never use it */
  while (n--) { u32 q = 0; while (!get(b, 1)) { q++; if (b->p > end) return 1; } q = q << k | get32(b, k); *dst++ = (s32)(q >> 1) ^ -(s32)(q & 1); }
  return 0;
}

/* --- prediction --- */
static void lpc_slow(s32 *o, const s32 *r, int n, const s16 *c, int order, int shift) {
  int j; while (n-- > 0) { long long s = 0; for (j = 0; j < order; j++) s += (long long)o[-1 - j] * c[j]; *o++ = *r++ + (s32)(s >> shift); }
}
static int fits16(const s32 *o) { u32 e = 0; int j; for (j = 1; j <= 12; j++) e |= o[-j] + 0x8000; return !(e >> 16); }

/* RES holds n residuals, padded with zeros to a multiple of 9.
 * Why the fast path is exact: it works modulo 2^32, so a wrong sample would be off by a multiple of 2^(32-shift) >= 2^17.
 * True samples lie within +-2^16 (17-bit side channel), so any result that lands inside 16 bits must be the true one. */
static void predict(gflac *f, s32 *o, int n, const s16 *c, int order, int shift) {
  const s32 *r = RES; int d;
  while (n > 0) {
    if (order <= 12 && fits16(o)) { d = 9 * gflac_lpc(o, r, (n + 8) / 9, order > 9); o += d; r += d; n -= d; if (n <= 0) return; }
    d = order > 12 ? n : n < 18 ? n : 18;
    lpc_slow(o, r, d, c, order, shift); f->slow += d; o += d; r += d; n -= d;
  }
}

static int subframe(gflac *f, struct bits *b, const u8 *end, s32 *o, int bs, int bps) {
  static const s16 fixed[5][4] = { { 0 }, { 1 }, { 2, -1 }, { 3, -3, 1 }, { 4, -6, 4, -1 } };
  int type = get(b, 8), wasted = 0, order, shift = 0, i, j, k, m, left, part, method, pbits, raw; s16 c[32]; struct lpc *l = LPC;
  if (type & 0x80) return GFLAC_BAD;
  if (type & 1) { do { wasted++; if (wasted >= bps) return GFLAC_BAD; } while (!get(b, 1)); }
  type >>= 1; bps -= wasted;
  if (type == 0) { s32 v = gets(b, bps) << wasted; for (i = 0; i < bs; i++) o[i] = v; return 0; }
  if (type == 1) { for (i = 0; i < bs; i++) o[i] = gets(b, bps) << wasted; return 0; }
  memset(c, 0, sizeof c);
  if (type >= 32) order = type - 31; else if (type >= 8 && type <= 12) order = type - 8; else return GFLAC_BAD;
  if (order > bs) return GFLAC_BAD;
  for (i = 0; i < order; i++) o[i] = gets(b, bps);
  if (type >= 32) {
    int prec = get(b, 4) + 1; shift = gets(b, 5);
    if (prec == 16 || shift < 0) return GFLAC_BAD;
    for (i = 0; i < order; i++) c[i] = gets(b, prec);
  } else for (i = 0; i < order; i++) c[i] = fixed[order][i];
  for (k = 0; k < 4; k++) { const s16 *q = c + 3 * k;      /* row r predicts sample n+r from (s[-1], s[-2], s[-3]) of history triple k */
#define P2(a, b) (((a) & 0xffff) | (u32)(b) << 16)
    l->m[k][0] = P2(q[0], q[1]); l->m[k][1] = P2(q[2], q[1]); l->m[k][2] = l->m[k][3] = P2(q[2], q[3]); l->m[k][4] = q[4]; }
  l->c1 = c[0]; l->c2 = c[1]; l->shift = shift;

  method = get(b, 2); if (method > 1) return GFLAC_BAD;
  pbits = 4 + method; part = get(b, 4);
  if (bs & ((1 << part) - 1) || (bs >> part) < order) return GFLAC_BAD;
#define PARAM() (k = get(b, pbits), raw = k == (1 << pbits) - 1 ? (int)get(b, 5) : -1)   /* raw = width of an uncompressed partition */
  part = bs >> part; left = part - order; PARAM();
  for (i = order; i < bs; i += m) {
    m = bs - i; if (m > CHUNK) m = CHUNK;
    { int have = 0, t;
      while (have < m) {
        if (!left) { left = part; PARAM(); }
        t = m - have; if (t > left) t = left;
        if (raw >= 0) for (j = 0; j < t; j++) RES[have + j] = gets(b, raw);
        else if ((k <= 14 ? gflac_rice : rice_wide)(RES + have, t, k, b, end)) return GFLAC_BAD;
        have += t; left -= t;
      }
      while (have % 9) RES[have++] = 0; }
    predict(f, o + i, m, c, order, shift);
  }
  if (wasted) for (i = 0; i < bs; i++) o[i] <<= wasted;
  return 0;
}

/* --- container and frame headers --- */
int gflac_open(gflac *f, const u8 *in, int len) {
  int o = 4, i, last = 0;
  memset(f, 0, sizeof *f);
  if (len < 42 || in[0] != 'f' || in[1] != 'L' || in[2] != 'a' || in[3] != 'C' || in[4] & 0x7f) return GFLAC_BAD;
  f->rate = in[18] << 12 | in[19] << 4 | in[20] >> 4; f->channels = (in[20] >> 1 & 7) + 1; f->bps = ((in[20] & 1) << 4 | in[21] >> 4) + 1;
  while (!last && o + 4 <= len) { last = in[o] >> 7; o += 4 + (in[o + 1] << 16 | in[o + 2] << 8 | in[o + 3]); }
  if (o > len) return GFLAC_BAD;
  if (f->bps != 16 || f->channels > 2 || (in[10] << 8 | in[11]) > GFLAC_MAX_BLOCK) return GFLAC_UNSUPPORTED;
  for (i = 0; i < 2; i++) { s32 *p = rt_malloc((12 + GFLAC_MAX_BLOCK + 9) * 4); memset(p, 0, 48); f->ch[i] = p + 12; }
  return o;
}

int gflac_frame(gflac *f, const u8 *in, int len, s16 *pcm, int *used) {
  struct bits b; int bs, ca, h, i, j, n, e; u32 crc = 0; const u8 *end = in + len;
  *used = 0;
  if (len < 10) return 0;
  if (in[0] != 0xff || (in[1] & 0xfe) != 0xf8 || in[3] & 1) return GFLAC_BAD;
  h = 5; if (in[4] >= 0xc0) for (i = 0x40; in[4] & i; i >>= 1) h++;       /* frame/sample number, UTF-8 style */
  bs = in[2] >> 4; ca = in[3] >> 4; n = in[3] >> 1 & 7;
  if (bs == 6) bs = in[h] + 1, h++; else if (bs == 7) bs = (in[h] << 8 | in[h + 1]) + 1, h += 2;
  else bs = !bs ? 0 : bs == 1 ? 192 : bs < 6 ? 576 << (bs - 2) : 256 << (bs - 8);
  i = in[2] & 15; h += i == 12 ? 1 : i == 13 || i == 14 ? 2 : 0;
  for (i = 0; i < h; i++) for (crc ^= in[i], j = 0; j < 8; j++) crc = (crc << 1 ^ (crc & 0x80 ? 7 : 0)) & 0xff;
  if (crc != in[h] || !bs) return GFLAC_BAD;
  if (bs > GFLAC_MAX_BLOCK || (n && n != 4) || (ca > 1 && ca < 8) || ca > 10) return GFLAC_UNSUPPORTED;
  start(&b, in + h + 1);
  for (i = 0; i < (ca ? 2 : 1); i++)
    if ((e = subframe(f, &b, end, f->ch[i], bs, 16 + (ca == 9 ? !i : ca >= 8 ? i : 0)))) return e;
  *used = ((b.p - in) * 8 - (b.n + 17) + 7) / 8 + 2;                       /* + CRC-16 */
  if (*used > len) return GFLAC_BAD;
  gflac_out(f->ch[0], f->ch[ca ? 1 : 0], (u32 *)pcm, bs, ca < 8 ? 0 : ca - 7);
  return bs;
}
