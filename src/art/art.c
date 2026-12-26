#include "art.h"

#include <string.h>

#define NEED 4096                       /* a step may use this much input */
#define PAD 640                         /* zeros after the end: more than one step can read there */
static u8 s_in[16384 + PAD] __attribute__((aligned(4)));
static const u8 *ip, *iend;             /* input not used yet */
static int s_eof, s_kind, s_stop;       /* s_stop: ART_DONE or worse */
static u32 s_size, s_fed, s_max;        /* bytes in the file, and taken; progress so far */
/* Everything big: coefficients of the largest progressive JPEG (188 x 188 blocks, 3 colours, 2 bytes) plus rows of pixels, or
 * the rows and the window of a PNG */
static u32 s_work[(188 * 188 * 3 * 2 + 8192) / 4], s_used;

typedef struct { u32 v; } __attribute__((packed, may_alias)) word;     /* at any address */
/* 1 KB of memory without wait states. The music decoders use it too, but keep nothing there between calls: good for one step. */
#ifdef __mips__
#define SPAD ((void *)0x1f800000)
/* Runs f with its stack at the end of the scratchpad, for f with more variables than registers. Interrupts have a stack of their own. */
static int fast(int (*f)(void)) {
  register int (*to)(void) __asm__("$25") = f; register int r __asm__("$2");
  __asm__ volatile("move $16, $29\n li $29, 0x1f8003f0\n jalr $25\n move $29, $16" : "=r"(r), "+r"(to) :
    : "$1", "$3", "$4", "$5", "$6", "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$16", "$24", "$31", "hi", "lo", "memory");
  return r;
}
#else
static u32 s_spad[256];
#define SPAD ((void *)s_spad)
static int fast(int (*f)(void)) { return f(); }
#endif
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* ---- shrinking: 3 x 3 evenly spread samples for each pixel of the result */
static u32 s_w, s_h, s_fw, s_fh;        /* result, picture as decoded */
static u16 s_x[ART_SIDE][3];            /* columns to sample */
static u16 s_sum[ART_SIDE][3];
static u32 s_out, s_rows;               /* row of the result being added up, samples it has */

static void scale(u32 w, u32 h, u32 fw, u32 fh) {      /* true size, size as decoded */
  u32 i, k, m = w > h ? w : h;
  s_w = (ART_SIDE * w / m + 1) & ~1; s_h = ART_SIDE * h / m; if (!s_w) s_w = 2; if (!s_h) s_h = 1;
  s_fw = fw; s_fh = fh; s_out = s_rows = 0;
  for (i = 0; i < s_w; i++) for (k = 0; k < 3; k++) s_x[i][k] = (i * 6 + 2 * k + 1) * fw / (s_w * 6);
  memset(s_sum, 0, sizeof s_sum);
}
static int wanted(u32 y) { return s_out < s_h && y == (s_out * 6 + 2 * s_rows + 1) * s_fh / (s_h * 6); }
static void added(void) {
  static u16 row[ART_SIDE] __attribute__((aligned(4)));
  u32 i;
  if (++s_rows < 3) return;
  for (i = 0; i < s_w; i++) { u16 *s = s_sum[i]; row[i] = 0x8000 | s[0] * 57 >> 12 | (s[1] * 57 >> 12) << 5 | (s[2] * 57 >> 12) << 10; }
  memset(s_sum, 0, sizeof s_sum);
  art_row(s_out++, row, s_w);
  s_rows = 0;
}

/* ---- PNG */
#define FAST 10
typedef struct { u32 fast[1 << FAST]; u16 count[16], sym[288]; } codes;
static codes s_lit, s_dist;
static u32 hold, z_st;                  /* bits read ahead, lowest first, and how many of the 32 are used up (only the lowest 5 bits count) */
static enum { P_HEAD, P_BLOCK, P_STORED, P_CODES } p_state;
static u32 p_last, p_left;
static u32 p_w, p_h, p_depth, p_type, p_bpp, p_row, p_y;       /* p_bpp: distance to the pixel on the left; p_row: bytes per row */
static u8 *p_line[2], *p_win; static u32 p_size, w_at, w_row;   /* window; where it ends, where the current row starts */
/* taking the file apart: only the data of IDAT chunks goes to s_in */
static enum { C_HEAD, C_IDAT, C_KEEP, C_SKIP } c_mode;
static u32 c_left, c_have; static u8 c_head[8], c_ihdr[13], c_pal[768], *c_to; static u32 c_room;
static int c_seen;

static void png_open(void) {
  p_state = P_HEAD; p_last = p_y = w_at = w_row = hold = 0;
  c_mode = C_SKIP, c_left = 8, c_have = c_seen = 0;
  memset(c_pal, 0, sizeof c_pal);
}
static u32 png_feed(const u8 *p, u32 n) {
  const u8 *from = p, *end = p + n; u8 *to = (u8 *)iend, *full = s_in + sizeof s_in - PAD;
  while (p < end) {
    if (c_mode == C_HEAD) {
      c_head[c_have++] = *p++;
      if (c_have < 8) continue;
      c_have = 0; c_left = be32(c_head); c_mode = C_SKIP;
      if (!memcmp(c_head + 4, "IDAT", 4)) c_mode = C_IDAT;
      else if (!memcmp(c_head + 4, "IHDR", 4) && c_left == 13) c_mode = C_KEEP, c_to = c_ihdr, c_room = 13, c_seen = 1;
      else if (!memcmp(c_head + 4, "PLTE", 4)) c_mode = C_KEEP, c_to = c_pal, c_room = sizeof c_pal;
      if (c_left > 0x7ffffff0) c_left = 0x7ffffff0;
      if (c_mode == C_SKIP) c_left += 4;          /* and the checksum */
      continue;
    }
    u32 k = end - p; if (k > c_left) k = c_left;
    if (c_mode == C_IDAT) { if (k > (u32)(full - to)) k = full - to; if (!k && c_left) break; memcpy(to, p, k); to += k; }
    if (c_mode == C_KEEP) { u32 c = k < c_room ? k : c_room; memcpy(c_to, p, c); c_to += c; c_room -= c; }
    p += k; c_left -= k;
    if (!c_left) { if (c_mode == C_SKIP) c_mode = C_HEAD; else c_mode = C_SKIP, c_left = 4; }
  }
  iend = to;
  return p - from;
}

/* Input is checked once per step: s_in holds enough for it, or ends with zeros. Refilled at 16 used bits, so there are always 17. */
#define ZFILL() do { if (st & 16) { h |= (u32)*(const u16 *)p << (-st & 31); st -= 16; p += 2; } } while (0)
#define ZOUT() (hold = h, z_st = st, ip = p)
#define ZIN() (h = hold, st = z_st, p = ip)
static u32 bits(int n) { u32 v = hold & ((1u << n) - 1), h = hold >> n, st = z_st + n; const u8 *p = ip; ZFILL(); ZOUT(); return v; }     /* up to 16 */
/* Entries of codes.fast. Literals: value << 8 | bits. Others have bit 31 set: base << 16 | extra bits << 8 | bits. The end of the block:
 * bit 30 as well. 3 << 30 alone: look at it with slow(). */
#define ZSLOW (3u << 30)
enum { LITERALS, LENGTHS, DISTANCES };
static const u16 z_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const u16 z_back[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const u8 z_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static u32 entry(int kind, u32 s) {
  if (kind == DISTANCES) return s > 29 ? ZSLOW : 1u << 31 | (u32)z_back[s] << 16 | (s > 3 ? (s >> 1) - 1 : 0) << 8;
  if (kind == LITERALS || s < 256) return s << 8;
  return s == 256 ? ZSLOW : s > 285 ? ZSLOW : 1u << 31 | (u32)z_base[s - 257] << 16 | z_more[s - 257] << 8;
}
static void build(codes *h, const u8 *len, u32 n, int kind) {
  u16 at[16], next[16]; u32 i, l, k, code = 0;
  memset(h->count, 0, sizeof h->count + sizeof h->sym);
  for (i = 0; i < 1 << FAST; i++) h->fast[i] = ZSLOW;
  for (i = 0; i < n; i++) h->count[len[i]]++;
  h->count[0] = at[0] = 0;
  for (l = 1; l < 16; l++) at[l] = at[l - 1] + h->count[l - 1], next[l] = code = (code + h->count[l - 1]) << 1;
  for (i = 0; i < n; i++) {
    if (!(l = len[i])) continue;
    h->sym[at[l]++] = i;
    u32 c = next[l]++, r = 0, e = entry(kind, i);
    if (l > FAST) continue;
    if (e != ZSLOW || i == 256) e |= l;
    for (k = 0; k < l; k++) r |= (c >> k & 1) << (l - 1 - k);
    for (; r < 1 << FAST; r += 1 << l) h->fast[r] = e;
  }
}
static __attribute__((noinline)) u32 slow(const codes *h, int kind) {      /* any code. Returns what the table would have; bits 0 if there is no such code */
  int code = 0, first = 0, index = 0, l;
  for (l = 1; l < 16; l++) {
    code |= hold >> (l - 1) & 1;
    const int c = h->count[l];
    if (code - c < first) { index += code - first; return index >= 0 && index < 288 ? entry(kind, h->sym[index]) | (entry(kind, h->sym[index]) == ZSLOW && h->sym[index] != 256 ? 0 : l) : ZSLOW; }
    index += c; first = (first + c) << 1; code <<= 1;
  }
  return ZSLOW;
}
#define ZSYM(e, t, kind) do { e = (t)->fast[h & ((1 << FAST) - 1)]; if (e == ZSLOW) { ZOUT(); e = slow(t, kind); } h >>= e & 31; st += e & 31; ZFILL(); } while (0)

static int lengths(u32 type) {          /* the code tables at the start of a block */
  static const u8 order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  u8 len[320]; u32 i, s;
  if (type == 1) {
    for (i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    build(&s_lit, len, 288, LENGTHS); memset(len, 5, 30); build(&s_dist, len, 30, DISTANCES);
    return 1;
  }
  const u32 nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
  memset(len, 0, 19);
  for (i = 0; i < nc; i++) len[order[i]] = bits(3);
  build(&s_lit, len, 19, LITERALS);
  for (i = 0; i < nl + nd;) {
    u32 h, st; const u8 *p;
    ZIN(); ZSYM(s, &s_lit, LITERALS); ZOUT();
    if (s >> 31) return 0;
    if ((s >>= 8) < 16) { len[i++] = s; continue; }
    u32 v = 0, n;
    if (s == 16) { if (!i) return 0; v = len[i - 1]; n = 3 + bits(2); }
    else if (s == 17) n = 3 + bits(3);
    else n = 11 + bits(7);
    if (i + n > nl + nd) return 0;
    while (n--) len[i++] = v;
  }
  build(&s_dist, len + nl, nd, DISTANCES); build(&s_lit, len, nl, LENGTHS);
  return 1;
}

/* Several bytes in one register: the carries between them are kept apart by treating the top bits on their own. */
#define LOW 0x7f7f7f7fu
#define ADD(a, b, m) ((((a) & LOW & (m)) + ((b) & LOW & (m))) ^ (((a) ^ (b)) & ~LOW & (m)))
#define MEAN(a, b) (((a) & (b)) + ((((a) ^ (b)) & 0xfefefefe) >> 1))
#define RGB 0xffffffu
/* a: left, b: above, c: above left. The usual definition compares three distances; this is the same with fewer steps. */
static inline __attribute__((always_inline)) u32 paeth(int a, int b, int c) {
  int up, left;
  if (a < b) { if (c >= b) return a; if (c <= a) return b; up = b - c; left = c - a; }
  else { if (c >= a) return b; if (c <= b) return a; up = c - b; left = a - c; }
  return 2 * up <= left ? a : 2 * left <= up ? b : c;
}
static const u8 *f_r, *f_u; static u8 *f_c;     /* filtered row, row above, result; the last two are aligned */
/* These work on whole words, and may run up to 11 bytes over the end of the row. */
static int unfilter4(void) {
  const u32 f = f_r[0], *u = (const u32 *)f_u, *end = (const u32 *)(f_u + p_row); const word *r = (const word *)(f_r + 1); u32 *c = (u32 *)f_c, a = 0;
  if (f == 1) for (; u < end; u++, r++, c++) { const u32 x = r->v; *c = a = ADD(a, x, ~0u); }
  else if (f == 3) for (; u < end; u++, r++, c++) { const u32 x = r->v, b = *u, m = MEAN(a, b); *c = a = ADD(m, x, ~0u); }
  else {
    u32 a0 = 0, a1 = 0, a2 = 0, a3 = 0, old = 0;
    for (; u < end; u++, r++, c++) {
      const u32 x = r->v, b = *u;
      a0 = (paeth(a0, b & 255, old & 255) + x) & 255; a1 = (paeth(a1, b >> 8 & 255, old >> 8 & 255) + (x >> 8)) & 255;
      a2 = (paeth(a2, b >> 16 & 255, old >> 16 & 255) + (x >> 16)) & 255; a3 = (paeth(a3, b >> 24, old >> 24) + (x >> 24)) & 255;
      *c = a0 | a1 << 8 | a2 << 16 | a3 << 24; old = b;
    }
  }
  return 1;
}
static int unfilter3(void) {            /* 4 pixels in 3 words */
  const u32 f = f_r[0], *u = (const u32 *)f_u, *end = (const u32 *)(f_u + p_row); const word *r = (const word *)(f_r + 1); u32 *c = (u32 *)f_c, a = 0;
#define FOURPIXELS(LOAD, PIXEL) \
    for (; u < end; u += 3, r += 3, c += 3) { \
      u32 x = r[0].v, y = r[1].v, z = r[2].v, o; LOAD \
      PIXEL(x, bx) o = a; PIXEL(x >> 24 | y << 8, bx >> 24 | by << 8) c[0] = o | a << 24; o = a >> 8; \
      PIXEL(y >> 16 | z << 16, by >> 16 | bz << 16) c[1] = o | a << 16; o = a >> 16; PIXEL(z >> 8, bz >> 8) c[2] = o | a << 8; \
    }
#define ABOVE const u32 bx = u[0], by = u[1], bz = u[2];
  if (f == 1) {
#define SUB(x, b) { const u32 x_ = x; a = ADD(a, x_, RGB); }
    FOURPIXELS(, SUB)
  } else if (f == 3) {
#define AVERAGE(x, b) { const u32 x_ = x, b_ = b, m_ = MEAN(a, b_); a = ADD(m_, x_, RGB); }
    FOURPIXELS(ABOVE, AVERAGE)
  } else {
    u32 a0 = 0, a1 = 0, a2 = 0, c0 = 0, c1 = 0, c2 = 0;
#define PAETH(x, b) { const u32 x_ = x, b_ = b, b0 = b_ & 255, b1 = b_ >> 8 & 255, b2 = b_ >> 16 & 255; \
    a0 = (paeth(a0, b0, c0) + x_) & 255; a1 = (paeth(a1, b1, c1) + (x_ >> 8)) & 255; a2 = (paeth(a2, b2, c2) + (x_ >> 16)) & 255; \
    c0 = b0; c1 = b1; c2 = b2; a = a0 | a1 << 8 | a2 << 16; }
    FOURPIXELS(ABOVE, PAETH)
  }
  return 1;
}
static __attribute__((noinline)) int unfilter(const u8 *r, u8 *c, const u8 *u) {     /* filtered row, result, row above */
  const u32 f = *r++, n = p_row, b = p_bpp; u32 i;
  if (f == 0) memcpy(c, r, n);
  else if (f == 2) for (i = 0; i < n; i += 4) { const u32 x = ((const word *)(r + i))->v, y = *(const u32 *)(u + i); *(u32 *)(c + i) = ADD(x, y, ~0u); }
  else if (f > 4) return 0;
  else if (b == 3 || b == 4) { f_r = r - 1; f_u = u; f_c = c; return fast(b == 3 ? unfilter3 : unfilter4); }
  else if (f == 1) for (i = 0; i < n; i++) c[i] = r[i] + c[(int)i - (int)b];
  else if (f == 3) for (i = 0; i < n; i++) c[i] = r[i] + ((c[(int)i - (int)b] + u[i]) >> 1);
  else for (i = 0; i < n; i++) c[i] = r[i] + paeth(c[(int)i - (int)b], u[i], u[(int)i - (int)b]);
  return 1;
}
static int png_row(void) {
  u8 *c = p_line[~p_y & 1]; u32 i, k;
  if (!unfilter(p_win + w_row, c, p_line[p_y & 1])) return 0;
  while (wanted(p_y)) {
    const u32 wide = p_depth >> 4, mask = (1 << p_depth) - 1;
    if (p_depth == 8 && (p_type == 2 || p_type == 6)) for (i = 0; i < s_w; i++) {      /* the usual ones, faster */
      const u8 *p = c + s_x[i][0], *q = c + s_x[i][1], *o = c + s_x[i][2]; u16 *const s = s_sum[i];
      if (p_type == 2 || (p[3] & q[3] & o[3]) == 255) { s[0] += p[0] + q[0] + o[0]; s[1] += p[1] + q[1] + o[1]; s[2] += p[2] + q[2] + o[2]; }
      else for (k = 0; k < 3; k++) { p = c + s_x[i][k]; const u32 a = p[3] + 1; s[0] += p[0] * a >> 8; s[1] += p[1] * a >> 8; s[2] += p[2] * a >> 8; }
    } else
    for (i = 0; i < s_w; i++) for (k = 0; k < 3; k++) {
      const u32 x = s_x[i][k]; const u8 *p; u32 r, g, b;
      if (p_depth < 8) {
        const u32 bit = x * p_depth, v = c[bit >> 3] >> (8 - p_depth - (bit & 7)) & mask;
        if (p_type == 3) p = c_pal + v * 3, r = p[0], g = p[1], b = p[2]; else r = g = b = v * 255 / mask;
      } else {
        p = c + x * p_bpp;
        if (p_type == 3) p = c_pal + *p * 3, r = p[0], g = p[1], b = p[2];
        else if (p_type & 2) r = p[0], g = p[1 << wide], b = p[2 << wide];
        else r = g = b = p[0];
        if (p_type & 4) { const u32 a = p[(p_type == 6 ? 3 : 1) << wide] + 1; r = r * a >> 8, g = g * a >> 8, b = b * a >> 8; }
      }
      s_sum[i][0] += r, s_sum[i][1] += g, s_sum[i][2] += b;
    }
    added();
  }
  p_y++; w_row += p_row + 1;
  if (w_at + p_row + 600 > p_size) {                      /* make room: only the last 32 KB can still be copied from */
    u32 by = w_at - 32768; if (by > w_row) by = w_row;
    memmove(p_win, p_win + by, w_at - by); w_at -= by; w_row -= by;
  }
  return 1;
}
static int png_head(void) {
  static const u8 channels[7] = {1, 0, 3, 1, 2, 0, 4};
  const u8 *h = c_ihdr;
  if (!c_seen) return ART_BAD;
  p_w = be32(h); p_h = be32(h + 4); p_depth = h[8]; p_type = h[9];
  if (!p_w || !p_h) return ART_BAD;
  if (p_w > ART_MAX_PNG || p_h > ART_MAX_PNG) return ART_BIG;
  if (p_type > 6 || !channels[p_type] || h[10] || h[11] || h[12]) return ART_BAD;      /* the last one: interlaced */
  if (p_depth != 8 && (p_depth != 16 || p_type == 3) && ((p_depth != 1 && p_depth != 2 && p_depth != 4) || channels[p_type] != 1 )) return ART_BAD;
  const u32 bit = channels[p_type] * p_depth, line = 8 + ((ART_MAX_PNG * 8 + 7) & ~7);
  p_bpp = bit < 8 ? 1 : bit / 8; p_row = (p_w * bit + 7) / 8;
  memset(s_work, 0, 2 * line);                            /* 8 bytes in front are the pixel left of the first one */
  p_line[0] = (u8 *)s_work + 8; p_line[1] = p_line[0] + line; p_win = (u8 *)s_work + 2 * line; p_size = sizeof s_work - 2 * line;
  scale(p_w, p_h, p_w, p_h);
  if (p_depth == 8 && (p_type == 2 || p_type == 6)) { u32 i; for (i = 0; i < 3 * s_w; i++) s_x[i / 3][i % 3] *= p_bpp; }       /* bytes */
  z_st = 32; hold = ((const u16 *)ip)[0] | (u32)((const u16 *)ip)[1] << 16; ip += 4;
  bits(16);                                               /* zlib header */
  p_state = P_BLOCK;
  return ART_MORE;
}
static u8 *z_w, *z_lim;
static int inflate(void) {              /* fills the window from z_w to z_lim or a little further, or to the end of the block */
  u32 h, st, e, d, n; const u8 *p; u8 *w = z_w, *const lim = z_lim;
  ZIN();
  while (w < lim) {
    e = s_lit.fast[h & ((1 << FAST) - 1)]; h >>= e & 31; st += e;
    if ((s32)e >= 0) { *w++ = e >> 8; ZFILL(); continue; }
    if (e == ZSLOW) {
      st -= e; ZOUT(); e = slow(&s_lit, LENGTHS); h >>= e & 31; st += e;
      if ((s32)e >= 0) { *w++ = e >> 8; ZFILL(); continue; }
      if (e == ZSLOW) return ART_BAD;
    }
    ZFILL();
    if (e >> 30 & 1) { p_state = P_BLOCK; break; }
    n = e >> 16 & 0x7fff; d = e >> 8 & 31; n += h & ((1u << d) - 1); h >>= d; st += d; ZFILL();
    ZSYM(e, &s_dist, DISTANCES);
    if (e == ZSLOW) return ART_BAD;
    d = e >> 8 & 31; const u32 more = h & ((1u << d) - 1); h >>= d; st += d; ZFILL();
    d = (e >> 16 & 0x7fff) + more;
    if (d > (u32)(w - p_win)) return ART_BAD;
    const u8 *f = w - d;
    if (d < 4) { u32 k = d == 1 ? 3 : d; const u8 *g = f; for (; k && n; k--, n--) *w++ = *g++; }       /* now it is 4 bytes away or more, and still in step */
    for (; n > 3; n -= 4, w += 4, f += 4) ((word *)w)->v = ((const word *)f)->v;
    while (n--) *w++ = *f++;
  }
  z_w = w; ZOUT();
  return ART_MORE;
}
static int png_step(void) {
  if (ip > iend) return ART_BAD;                          /* cut off: used the zeros behind the end */
  if (p_state == P_HEAD) return png_head();
  if (p_state == P_BLOCK) {
    if (p_last) return ART_BAD;                           /* the data ended before the picture did */
    p_last = bits(1); const u32 type = bits(2);
    if (type == 3) return ART_BAD;
    if (type) { p_state = P_CODES; return lengths(type) ? ART_MORE : ART_BAD; }
    bits(-z_st & 7); p_left = bits(16); bits(16); p_state = P_STORED;
    return ART_MORE;
  }
  u8 *w = p_win + w_at, *lim = p_win + w_row + p_row + 1;
  /* No more symbols than the input lasts for: each takes up to 6 bytes and makes at least one. */
  const u32 left = iend - ip, safe = s_eof ? left / 6 + 1 : left / 6 - 1;
  if (lim > w + safe) lim = w + safe;
  if (p_state == P_STORED) {
    for (; w < lim && p_left; p_left--) *w++ = bits(8);
    if (!p_left) p_state = P_BLOCK;
  } else {
    z_w = w; z_lim = lim;
    if (fast(inflate) != ART_MORE) return ART_BAD;
    w = z_w;
  }
  w_at = w - p_win;
  while (w_at - w_row > p_row) {
    if (!png_row()) return ART_BAD;
    if (p_y == p_h) return ART_DONE;
  }
  return ART_MORE;
}
static u32 png_progress(void) { return p_state == P_HEAD ? 0 : p_y * 100 / p_h; }

/* ---- JPEG. Each 8 x 8 block is decoded to only N x N pixels, N being 1, 2 or 4, which takes only its N x N lowest frequencies. */
#define SKIP 10
typedef struct { u16 fast[512]; u32 end[18]; int delta[17]; u8 sym[256]; } table;     /* 0: up to 9 bits in one look */
static table s_tab[2][4];
/* For frequencies that aren't needed: (zeros + 1) << 16 | bits of the code and its value. From 64 << 16 on the block is over, or, without
 * bits, the code is too long for this table. */
static u32 s_skip[4][1 << SKIP];
static signed char s_value[4][1 << SKIP];       /* the value, if it is in the table's 10 bits as well. LONG: decode this one the long way */
#define LONG -128
static u16 s_quant[4][64];
static struct { u32 id, h, v, tq, td, ta, n, bw, bh, stride, seen; int dc; u8 *pix; s16 *co; s32 q[25]; } s_c[3];
static u16 s_acc[3][ART_SIDE];          /* a row of the result being added up: brightness and two colours */
static u32 s_nc, s_hm, s_vm, s_mw, s_mh, s_prog, s_ri, s_until;     /* colours, blocks per unit, units, restart interval */
static u32 j_w, j_h;                    /* true size */
static enum { J_MARK, J_SKIP, J_SCAN, J_PSCAN, J_SHOW } j_state;
static u32 j_skip, j_x, j_y;
static u32 z_ss, z_se, z_al, z_n, z_c[3]; static int z_run;         /* the current scan */
static u32 jb, js; static int j_mark;   /* bits read ahead, highest first, and how many of the 32 are used up; stopped at a marker */
/* Which frequency, in zigzag order, belongs where in a block of 1 x 1, 2 x 2 or 4 x 4 */
static const u8 place[5][16] = {{0}, {0}, {0, 1, 2, 4}, {0}, {0, 1, 5, 6, 2, 4, 7, 13, 3, 8, 12, 17, 9, 11, 18, 24}};
static u8 where[5][25];                 /* the other way round. 16: not needed */
static u32 highest(u32 n) { return n == 1 ? 0 : n == 2 ? 4 : 24; }      /* the last frequency needed, in zigzag order */

static void jpeg_open(void) {
  j_state = J_MARK; s_nc = s_ri = 0; j_y = 0;
  memset(s_tab, 0, sizeof s_tab); memset(s_quant, 0, sizeof s_quant); memset(s_acc, 0, sizeof s_acc);
  u32 i, *k = (u32 *)s_skip; for (i = 0; i < 4 << SKIP; i++) k[i] = 64 << 16;
  memset(s_value, LONG, sizeof s_value); memset(where, 16, sizeof where);
  for (i = 0; i < 16; i++) { where[4][place[4][i]] = i; if (i < 4) where[2][place[2][i]] = i; }
  where[1][0] = 0;
}
/* The bit reader is w (bits), st (used up: refilled at 16, so a code and then its value always fit) and p (next byte), in registers.
 * Bits of st above the lowest 5 are free for other uses. */
#define OUT() (jb = w, js = st, ip = p)
#define IN() (w = jb, st = js, p = ip)
static __attribute__((noinline)) void jbyte(void) {         /* one byte, whatever it is. Nothing but zeros after a marker or the end */
  u32 c = 0;
  if (!j_mark && ip < iend) {
    c = *ip++;
    if (c == 255) { if (ip < iend && !*ip) ip++; else ip--, j_mark = 1, c = 0; }
  }
  jb |= c << ((js - 8) & 31); js -= 8;
}
#define REFILL() while (st & 16) { u32 u_; \
    if (!((unsigned long)p & 1) && (u_ = *(const u16 *)p, !(((u_ & 0x7f7f) + 0x0101) & u_ & 0x8080))) { w |= ((u_ >> 8 | u_ << 8) & 0xffff) << (st & 15); st -= 16; p += 2; }   /* two bytes, neither is 255 */ \
    else { OUT(); jbyte(); IN(); } }
#define USE(n) do { const u32 n_ = n; w <<= n_; st += n_; REFILL(); } while (0)
static __attribute__((noinline)) u32 jslow(const table *t) {            /* size << 8 | symbol */
  u32 l = 10; const u32 c = jb >> 16;
  while (l < 17 && c >= t->end[l]) l++;
  if (l > 16) return 16 << 8;                             /* no such code: damaged */
  return l << 8 | t->sym[((jb >> (32 - l)) + t->delta[l]) & 255];
}
#define SYM(t, s) do { u32 e_ = (t)->fast[w >> 23]; if (!e_) { OUT(); e_ = jslow(t); } s = e_ & 255; USE(e_ >> 8); } while (0)
#define VALUE(v, n) do { const u32 b_ = n; v = 0; if (b_) { v = w >> (32 - b_); if (!(w >> 31)) v -= (1 << b_) - 1; USE(b_); } } while (0)

/* The frequencies of a block from 1 to `high`: runs DO for each that isn't zero, with its place k and value v. Then skips the rest of
 * the block, which takes most of the time. The frequency to come next is in the upper half of st: 64 is the end. */
#define BLOCK(high, DO) do { \
    st = (st & 31) | 1 << 16; \
    while (st < ((high) + 1) << 16) { \
      const u32 i_ = w >> (32 - SKIP); \
      int v = value[i_]; \
      if (v != LONG) { const u32 e_ = skip[i_]; st += e_; w <<= e_ & 31; REFILL(); } \
      else { \
        u32 s; SYM(t, s); \
        if (!(s & 15) && s != 0xf0) { st = 64 << 16 | (st & 31); break; } \
        st += ((s >> 4) + 1) << 16; s &= 15; VALUE(v, s); \
      } \
      const u32 k = (st >> 16) - 1; \
      if (v && k <= (high)) { DO; } \
    } \
    if (st >= 64 << 16) st &= 31; else REST(); } while (0)
/* Skips what is left of a block, from the frequency in st on */
#define REST() do { \
    for (;;) { \
      const u32 e_ = skip[w >> (32 - SKIP)]; \
      st += e_; w <<= e_ & 31; \
      if (st < 64 << 16) { REFILL(); continue; } \
      if (e_ & 31) { REFILL(); break; } \
      st -= 64 << 16;                                     /* a long code, or one of those below */ \
      u32 s; SYM(t, s); \
      if (!(s & 15) && s != 0xf0) { if (s && s_prog) { s >>= 4; z_run = (1 << s) - 1 + (w >> (32 - s)); USE(s); } break; }   /* the next blocks are over as well */ \
      st += ((s >> 4) + 1) << 16; s &= 15; \
      if (s) USE(s); \
      if (st >= 64 << 16) break; \
    } \
    st &= 31; } while (0)

/* Quantisation with the constant factors of idct() built in, 12 bits of fraction */
static void factors(void) {
  u32 c, k, n;
  for (c = 0; c < s_nc; c++) {
    n = s_c[c].n; memset(s_c[c].q, 0, sizeof s_c[c].q);
    for (k = 0; k < n * n; k++) s_c[c].q[place[n][k]] = s_quant[s_c[c].tq][place[n][k]] * (n < 4 || !(k & 5) ? 512 : (k & 5) == 5 ? 874 : 669);       /* 1/8, * 1.3066 for odd rows, and for odd columns */
  }
}
static inline u32 clamp(int s) { return (u32)s > 255 ? s < 0 ? 0 : 255 : s; }
#define HALF ((128 << 12) + 2048)
static void idct(const int *b, u32 n, u8 *o, u32 stride) {              /* n: 2 or 4; b in zigzag order */
  if (n == 2) {
    const int d = b[0] + HALF, s = d + b[1], t = d - b[1], u = b[2] + b[4], v = b[2] - b[4];
    o[0] = clamp((s + u) >> 12); o[1] = clamp((t + v) >> 12); o += stride; o[0] = clamp((s - u) >> 12); o[1] = clamp((t - v) >> 12);
    return;
  }
  int *const t = (int *)SPAD + 25, i;
#define FOUR(a, b, c, d, w, x, y, z) do { const int e0 = (a) + (c), e1 = (a) - (c), b_ = b, d_ = d, o0 = b_ + (d_ * 53 >> 7), o1 = (b_ * 53 >> 7) - d_;     /* 53/128: tan(pi/8) */ \
    w = e0 + o0; x = e1 + o1; y = e1 - o1; z = e0 - o0; } while (0)
  FOUR(b[0], b[2], b[3], b[9], t[0], t[4], t[8], t[12]); FOUR(b[1], b[4], b[8], b[11], t[1], t[5], t[9], t[13]);
  FOUR(b[5], b[7], b[12], b[18], t[2], t[6], t[10], t[14]); FOUR(b[6], b[13], b[17], b[24], t[3], t[7], t[11], t[15]);
  for (i = 0; i < 16; i += 4, o += stride) {
    int w, x, y, z; FOUR(t[i] + HALF, t[i + 1], t[i + 2], t[i + 3], w, x, y, z);
    *(u32 *)o = clamp(w >> 12) | clamp(x >> 12) << 8 | clamp(y >> 12) << 16 | clamp(z >> 12) << 24;
  }
}
static void flat(int b, u32 n, u8 *o, u32 stride) {
  const u32 s = clamp((b + HALF) >> 12);
  if (n == 1) *o = s;
  else if (n == 2) *(u16 *)o = *(u16 *)(o + stride) = s * 0x101;
  else { const u32 v = s * 0x1010101; *(u32 *)o = v; o += stride; *(u32 *)o = v; o += stride; *(u32 *)o = v; o += stride; *(u32 *)o = v; }
}
static void ready(void);
static __attribute__((noinline)) int units(void) {          /* some units of a baseline JPEG, all in the same row */
  u32 w, st, s, c, bx, by, some; const u8 *p; int v, *const b = SPAD;
  IN();
  for (some = 0; some < 8 && j_x < s_mw && (iend - p >= NEED || s_eof); some++, j_x++) {
    if (s_ri || js == 32) { OUT(); ready(); IN(); }
    for (c = 0; c < s_nc; c++) {
      const table *const td = &s_tab[0][s_c[c].td], *const t = &s_tab[1][s_c[c].ta]; const u32 *const skip = s_skip[s_c[c].ta]; const signed char *const value = s_value[s_c[c].ta];
      const u32 n = s_c[c].n, high = highest(n), wide = s_c[c].h, stride = s_c[c].stride; const s32 *const q = s_c[c].q;
      u8 *row = s_c[c].pix + j_x * wide * n;
      for (by = s_c[c].v; by; by--, row += stride * n) for (bx = 0; bx < wide; bx++) {
        u8 *const o = row + bx * n; u32 any = 0;
        if (p > iend) p = iend;                           /* a block reads less than PAD */
        SYM(td, s); s &= 15; VALUE(v, s); v = s_c[c].dc += v;
        const int dc = v * q[0];
        if (n == 2) b[1] = b[2] = b[4] = 0; else if (n > 2) for (s = 1; s < 25; s++) b[s] = 0;
        BLOCK(high, (b[k] = v * q[k], any = 1));
        if (any) b[0] = dc, idct(b, n, o, stride); else flat(dc, n, o, stride);
      }
    }
    if (p > iend) p = iend;
    js = 0;
  }
  OUT();
  return ART_MORE;
}
/* A row of units is in the pixel buffers: add it to the result. Neighbouring samples are often in the same row, so count those first. */
static u32 u_have[3];                   /* row of the buffer whose sums are in the scratchpad */
static __attribute__((noinline)) void across(const u8 *p, u16 *to, u32 step) {      /* three samples for each pixel */
  u32 at = step / 2, i;
  for (i = 0; i < s_w; i++) { u32 s = p[at >> 16]; at += step; s += p[at >> 16]; at += step; s += p[at >> 16]; at += step; to[i] = s; }
}
static void add(u32 c, u32 row, u32 times) {
  u16 *const sums = (u16 *)SPAD + c * ART_SIDE, *a = s_acc[c]; const u16 *s = sums, *const end = s + s_w;
  if (u_have[c] != row) {
    u_have[c] = row;
    across(s_c[c].pix + row * s_c[c].stride, sums, (s_fw * s_c[c].h * s_c[c].n / (s_hm * s_c[0].n) << 16) / (3 * s_w));
  }
  if (times == 1) for (; s < end; s++, a++) *a += *s;
  else for (; s < end; s++, a++) *a += *s * times;
}
static void finish(void) {              /* a row of the result: from brightness and colours to red, green, blue */
  static u16 row[ART_SIDE] __attribute__((aligned(4)));
  u32 i;
#define FIVE(x) ((u32)(x) > 2295 ? (x) < 0 ? 0 : 31 : (x) * 57 >> 12)
  for (i = 0; i < s_w; i++) {
    const int l = s_acc[0][i];
    if (s_nc == 1) { row[i] = 0x8000 | FIVE(l) * 0x421; continue; }
    const int u = s_acc[1][i] - 1152, v = s_acc[2][i] - 1152, r = l + (v * 359 >> 8), g = l - ((u * 88 + v * 183) >> 8), b = l + (u * 454 >> 8);
    row[i] = 0x8000 | FIVE(r) | FIVE(g) << 5 | FIVE(b) << 10;
  }
  memset(s_acc, 0, sizeof s_acc);
  art_row(s_out++, row, s_w);
  s_rows = 0;
}
static void unit_row(void) {
  const u32 n = s_vm * s_c[0].n, y0 = j_y * n; u32 y, c, now[3] = {0}, times[3] = {0};
  for (c = 0; c < 3; c++) u_have[c] = ~0u;
  for (y = 0; y < n; y++) while (wanted(y0 + y)) {
    for (c = 0; c < s_nc; c++) {
      const u32 row = y * s_c[c].v * s_c[c].n / n;
      if (row != now[c]) { if (times[c]) add(c, now[c], times[c]); times[c] = 0; now[c] = row; }
      times[c]++;
    }
    if (++s_rows < 3) continue;
    for (c = 0; c < s_nc; c++) { if (times[c]) add(c, now[c], times[c]); times[c] = 0; }
    finish();
  }
  for (c = 0; c < s_nc; c++) if (times[c]) add(c, now[c], times[c]);
}

static void *take(u32 n) { u8 *p = (u8 *)s_work + s_used; n = (n + 3) & ~3; if (n > sizeof s_work - s_used) return 0; s_used += n; return p; }
static int frame(const u8 *s, u32 len) {
  u32 i, k, w, h, blocks = 0;
  if (s_nc || len < 6 || s[0] != 8) return ART_BAD;
  h = s[1] << 8 | s[2]; w = s[3] << 8 | s[4]; s_nc = s[5];
  if (!w || !h || (s_nc != 1 && s_nc != 3) || len < 6 + 3 * s_nc) return ART_BAD;
  if (w > ART_MAX_JPEG || h > ART_MAX_JPEG) return ART_BIG;
  s_hm = s_vm = 1;
  for (i = 0; i < s_nc; i++) {
    s_c[i].id = s[6 + 3 * i]; s_c[i].h = s[7 + 3 * i] >> 4; s_c[i].v = s[7 + 3 * i] & 15; s_c[i].tq = s[8 + 3 * i] & 3;
    if (s_nc == 1) s_c[i].h = s_c[i].v = 1;
    if (!s_c[i].h || s_c[i].h > 4 || !s_c[i].v || s_c[i].v > 4) return ART_BAD;
    blocks += s_c[i].h * s_c[i].v; s_c[i].seen = s_c[i].dc = 0;
    if (s_c[i].h > s_hm) s_hm = s_c[i].h;
    if (s_c[i].v > s_vm) s_vm = s_c[i].v;
  }
  if (blocks > 10 || s_c[0].h != s_hm || s_c[0].v != s_vm) return ART_BAD;
  s_mw = (w + 8 * s_hm - 1) / (8 * s_hm); s_mh = (h + 8 * s_vm - 1) / (8 * s_vm);
  /* Enough pixels for the result, where 4 x 4 per block are enough (ponytail: pictures below 288 get a bit soft). Fewer for
   * colour, where nobody sees it: a progressive JPEG has to fit into memory. */
  const u32 side = w > h ? w : h; u32 n = side >= 8 * ART_SIDE ? 1 : side >= 4 * ART_SIDE ? 2 : 4;
  for (;; n >>= 1) {
    if (!n) return ART_BAD;
    int fits = 1;
    s_used = 0;
    for (i = 0; i < s_nc; i++) {
      const u32 cs = side * s_c[i].h / s_hm;
      k = !i ? n : cs >= 3 * ART_SIDE ? 1 : cs >= 3 * ART_SIDE / 2 ? 2 : 4; if (k > n) k = n;
      s_c[i].n = k; s_c[i].bw = s_mw * s_c[i].h; s_c[i].bh = s_mh * s_c[i].v; s_c[i].stride = s_c[i].bw * k;
      if (!(s_c[i].pix = take(s_c[i].stride * s_c[i].v * k))) fits = 0;
      if (s_prog && !(s_c[i].co = take(s_c[i].bw * s_c[i].bh * k * k * 2))) fits = 0;
    }
    if (fits) break;
  }
  memset(s_work, 0, s_used);
  j_w = w; j_h = h;
  scale(w, h, (w * n + 7) / 8, (h * n + 7) / 8);
  return ART_MORE;
}
static int huffman(const u8 *s, u32 len) {
  while (len >= 17) {
    table *t = &s_tab[*s >> 4 & 1][*s & 3]; const u8 *count = s + 1; u32 code = 0, l, i, k, j = 0, total = 0;
    for (l = 0; l < 16; l++) total += count[l];
    if (total > 256 || len < 17 + total) return ART_BAD;
    const u32 to = *s & 3; u32 *const skip = *s >> 4 & 1 ? s_skip[to] : 0;
    memset(t, 0, sizeof *t); memcpy(t->sym, s + 17, total);
    if (skip) { memset(s_value[to], LONG, sizeof s_value[to]); for (i = 0; i < 1 << SKIP; i++) skip[i] = 64 << 16; }
    for (l = 1; l < 17; l++, code <<= 1) {
      t->delta[l] = j - code;
      for (i = 0; i < count[l - 1]; i++, code++, j++) {
        const u32 sym = t->sym[j], size = sym & 15; u32 all = l + size; if (!size && sym && sym != 0xf0) all = 99;       /* these are not in the table */
        if (skip && l <= SKIP && all <= 16) for (k = code << (SKIP - l); k < (code + 1) << (SKIP - l) && k < 1 << SKIP; k++) {
          const int v = size ? k >> (SKIP - all) & ((1 << size) - 1) : 0;
          skip[k] = (size || sym >> 4 == 15 ? (sym >> 4) + 1 : 64) << 16 | all;
          if (all <= SKIP && size < 8) s_value[to][k] = size && !(v >> (size - 1)) ? v - (1 << size) + 1 : v;
        }
        if (l <= 9) for (k = code << (9 - l); k < (code + 1) << (9 - l) && k < 512; k++) t->fast[k] = l << 8 | sym;
      }
      t->end[l] = code << (16 - l);
    }
    s += 17 + total; len -= 17 + total;
  }
  return ART_MORE;
}
static int scan(const u8 *s, u32 len) {
  u32 i, c, use = 0;
  if (!s_nc || !len || !(z_n = *s) || z_n > s_nc || len < 4 + 2 * z_n) return ART_BAD;
  for (i = 0, s++; i < z_n; i++, s += 2) {
    for (c = 0; c < s_nc && s_c[c].id != s[0]; c++);
    if (c == s_nc) return ART_BAD;
    z_c[i] = c; s_c[c].td = s[1] >> 4 & 3; s_c[c].ta = s[1] & 3;
    if (highest(s_c[c].n) >= s[2 * (z_n - i)]) use = 1;             /* s[2 * (z_n - i)]: the first frequency of this scan */
  }
  z_ss = s[0]; z_se = s[1]; z_al = s[2] & 15;
  jb = j_mark = z_run = j_x = j_y = 0; s_until = s_ri; js = 32;
  for (i = 0; i < s_nc; i++) s_c[i].dc = 0;
  if (!s_prog) { factors(); j_state = J_SCAN; return z_n == s_nc ? ART_MORE : ART_BAD; }
  if (z_ss > z_se || z_se > 63 || (z_ss ? z_n != 1 : z_se != 0) || z_al > 13) return ART_BAD;
  /* Later scans only refine values by a bit or two. Without them the picture is off by less than can be seen here. */
  j_state = use && !(s[2] >> 4) ? J_PSCAN : J_MARK;
  return ART_MORE;
}
static int marker(void) {               /* find the next one, and read what follows it */
  const u8 *e = iend - 3; u32 m, len; int r = ART_MORE;
  if (iend - ip < 4) return s_prog && s_nc && s_c[0].seen ? factors(), j_state = J_SHOW, j_y = 0, ART_MORE : ART_BAD;     /* cut off: show what there is */
  for (;; ip++) {
    while (!((unsigned long)ip & 3) && ip + 4 < e && !(((*(const u32 *)ip & 0x7f7f7f7f) + 0x01010101) & *(const u32 *)ip & 0x80808080)) ip += 4;       /* four bytes, none is 255 */
    if (ip >= e || (ip[0] == 255 && ip[1] && ip[1] != 255 && (ip[1] & 0xf8) != 0xd0)) break;
  }
  if (ip >= e || (!s_eof && iend - ip < NEED)) return ART_MORE;         /* the segment has to be in s_in as a whole */
  m = ip[1]; ip += 2;
  if (m == 0xd8 || m == 1) return ART_MORE;
  if (m == 0xd9) { ip = iend; s_eof = 1; return ART_MORE; }
  len = ip[0] << 8 | ip[1]; if (len < 2) return ART_BAD;
  ip += 2; len -= 2;
  const int known = m == 0xdb || m == 0xc4 || m == 0xdd || m == 0xda || (m >= 0xc0 && m <= 0xc2);
  if (m > 0xc2 && m < 0xd0 && m != 0xc4 && m != 0xc8 && m != 0xcc) return ART_BAD;      /* lossless and other rarities */
  if (!known) { j_skip = len; j_state = J_SKIP; return ART_MORE; }
  if (len > (u32)(iend - ip) || len > NEED - 4) return ART_BAD;
  const u8 *s = ip; ip += len;
  if (m == 0xc4) r = huffman(s, len);
  else if (m == 0xda) r = scan(s, len);
  else if (m == 0xdd) { if (len < 2) return ART_BAD; s_ri = s[0] << 8 | s[1]; }
  else if (m != 0xdb) { s_prog = m == 0xc2; r = frame(s, len); }
  else while (len) {
    const u32 t = *s++, wide = t >> 4 != 0; u32 i;
    if (--len < 64 << wide) return ART_BAD;
    for (i = 0; i < 64; i++, s += 1 + wide) s_quant[t & 3][i] = wide ? s[0] << 8 | s[1] : *s;
    len -= 64 << wide;
  }
  return r;
}
static void restart(void) {             /* every s_ri units, decoding starts afresh after a marker */
  u32 i;
  if (!s_ri || s_until--) return;
  s_until = s_ri - 1;
  while (iend - ip >= 2 && !(ip[0] == 255 && (ip[1] & 0xf8) == 0xd0)) { if (ip[0] == 255 && ip[1] && ip[1] != 255) return; ip++; }
  if (iend - ip >= 2) ip += 2;
  jb = j_mark = z_run = 0; js = 32;
  for (i = 0; i < s_nc; i++) s_c[i].dc = 0;
}
static void ready(void) { restart(); if (js == 32) jbyte(), jbyte(), jbyte(); }
static int pscan(void) {                /* a few units of a progressive scan that is needed */
  u32 c = z_c[0], i, a, b, k, u;
  const int one = z_n == 1;
  /* A scan of one colour leaves out blocks beyond the edge of the picture. */
  const u32 wide = one ? ((j_w * s_c[c].h + s_hm - 1) / s_hm + 7) / 8 : s_mw, high = one ? ((j_h * s_c[c].v + s_vm - 1) / s_vm + 7) / 8 : s_mh;
  for (u = 0; u < 8; u++) {
    u32 w, st, s; const u8 *p; int v;
    ready();
    if (z_run) z_run--;
    else {
      IN();
      if (p > iend) p = iend;
      if (!z_ss) for (i = 0; i < z_n; i++) {
        c = z_c[i]; const u32 h = one ? 1 : s_c[c].h, v_ = one ? 1 : s_c[c].v, sq = s_c[c].n * s_c[c].n; const table *const t = &s_tab[0][s_c[c].td];
        for (a = 0; a < v_; a++) for (b = 0; b < h; b++) {
          SYM(t, s); s &= 15; VALUE(v, s);
          s_c[c].co[((j_y * v_ + a) * s_c[c].bw + j_x * h + b) * sq] = (s_c[c].dc += v) << z_al;
        }
      } else {
        const table *const t = &s_tab[1][s_c[c].ta]; const u32 *const skip = s_skip[s_c[c].ta]; const u32 n = s_c[c].n, most = highest(n), high = most < z_se ? most : z_se, over = 63 - z_se;
        const u8 *const at = where[n]; s16 *const co = s_c[c].co + (j_y * s_c[c].bw + j_x) * n * n;
        for (k = z_ss; k <= high; k++) {
          SYM(t, s); const u32 r = s >> 4; s &= 15;
          if (!s) { if (r < 15) { if (r) { z_run = (1 << r) - 1 + (w >> (32 - r)); USE(r); } k = 64; break; } k += 15; continue; }
          k += r;
          if (k > high) { USE(s); k++; break; }
          VALUE(v, s); if (at[k] < 16) co[at[k]] = v << z_al;
        }
        if (k <= z_se) { st = (st & 31) | (k + over) << 16; REST(); }           /* `over`: so that 64 is the end here too */
      }
      if (p > iend) p = iend;
      OUT();
    }
    if (++j_x < wide) continue;
    j_x = 0;
    if (++j_y < high) continue;
    int all = 1;                        /* the scan is complete. Was it the last one we need? */
    for (i = 0; i < z_n; i++) if (z_se >= highest(s_c[z_c[i]].n)) s_c[z_c[i]].seen |= 2; else s_c[z_c[i]].seen |= 1;
    for (i = 0; i < s_nc; i++) if (!(s_c[i].seen & 2)) all = 0;
    j_state = all ? J_SHOW : J_MARK; j_y = 0; if (all) factors();
    break;
  }
  return ART_MORE;
}
static int jpeg_step(void) {
  u32 c, a, b, i, k;
  if (j_state == J_MARK) return marker();
  if (j_state == J_SKIP) {
    k = iend - ip; if (k > j_skip) k = j_skip;
    ip += k; j_skip -= k;
    if (!j_skip || !k) j_state = J_MARK;
    return ART_MORE;
  }
  if (j_state == J_PSCAN) return fast(pscan);
  if (j_state == J_SCAN) {
    fast(units);
    if (j_x < s_mw) return ART_MORE;
    j_x = 0;
  } else for (c = 0; c < s_nc; c++) {   /* J_SHOW: a progressive JPEG has all it needs */
    const u32 n = s_c[c].n, sq = n * n; const u8 *const at = place[n]; const s32 *const q = s_c[c].q; int *const t = SPAD;
    memset(t, 0, 25 * 4);
    for (a = 0; a < s_c[c].v; a++) {
      const s16 *co = s_c[c].co + (j_y * s_c[c].v + a) * s_c[c].bw * sq; u8 *o = s_c[c].pix + a * s_c[c].stride * n;
      for (b = 0; b < s_c[c].bw; b++, co += sq, o += n) {
        const int dc = co[0] * q[0]; u32 any = 0;
        for (i = 1; i < sq; i++) if (co[i]) { any = at[i]; t[any] = co[i] * q[any]; }
        if (any) { t[0] = dc; idct(t, n, o, s_c[c].stride); if (n == 2) t[1] = t[2] = t[4] = 0; else memset(t, 0, 25 * 4); } else flat(dc, n, o, s_c[c].stride);
      }
    }
  }
  unit_row();
  return ++j_y == s_mh ? ART_DONE : ART_MORE;
}
static u32 jpeg_progress(void) {
  if (s_nc && s_prog) return (s_fed - (iend - ip)) / (s_size / 100 + 1);      /* it usually ends well before 100 */
  return j_state == J_SCAN ? j_y * 100 / s_mh : 0;
}

/* ---- TIM: a short header, then the pixels as the console wants them */
static int tim_step(void) {
  u32 i;
  if (!s_fh) {
    const u32 *const h = (const u32 *)ip;
    if (iend - ip < 20 || h[0] != 0x10 || h[1] != 2) return ART_BAD;       /* 2: 16 bits, no palette */
    s_fw = h[4] & 0xffff; s_fh = h[4] >> 16;
    if (s_fw > ART_SIDE || s_fh > ART_SIDE) return ART_BIG;
    if (s_fw < 2 || !s_fh) return ART_BAD;
    s_w = s_fw & ~1; s_h = s_fh; ip += 20;
    return ART_MORE;
  }
  if (iend - ip < s_fw * 2) return ART_BAD;
  static u16 row[ART_SIDE] __attribute__((aligned(4)));
  for (i = 0; i < s_w; i++) row[i] = 0x8000 | ((const u16 *)ip)[i];
  ip += s_fw * 2;
  art_row(s_out++, row, s_w);
  return s_out == s_h ? ART_DONE : ART_MORE;
}

/* ---- */
void art_open(int kind, u32 size) {
  s_kind = kind; s_size = size; s_eof = s_stop = s_fed = s_max = s_used = s_out = 0; s_w = 2; s_h = 1;
  ip = iend = s_in;
  if (kind == ART_PNG) png_open(); else if (kind == ART_JPEG) jpeg_open(); else s_fh = 0;
}
u32 art_feed(const u8 *p, u32 n) {
  const u32 left = iend - ip;
  if (s_eof || s_stop) return n;
  if (ip != s_in) { memmove(s_in, ip, left); ip = s_in; iend = s_in + left; }
  if (s_kind == ART_PNG) return png_feed(p, n);
  if (n > sizeof s_in - PAD - left) n = sizeof s_in - PAD - left;
  memcpy((u8 *)iend, p, n); iend += n; s_fed += n;
  return n;
}
void art_end(void) { if (!s_eof) memset((u8 *)iend, 0, PAD); s_eof = 1; }
int art_step(void) {
  if (s_stop) return s_stop;
  if (iend - ip < NEED && !s_eof && !(s_kind == ART_JPEG && j_state == J_SHOW)) return ART_FEED;
  const int r = s_kind == ART_PNG ? png_step() : s_kind == ART_JPEG ? jpeg_step() : tim_step();
  if (r >= ART_DONE) s_stop = r;
  return r;
}
u32 art_progress(void) {
  u32 p = s_kind == ART_PNG ? png_progress() : s_kind == ART_JPEG ? jpeg_progress() : s_out * 100 / s_h;
  if (p > 100) p = 100;
  return s_max = p > s_max ? p : s_max;
}
void art_size(u32 *w, u32 *h) { *w = s_w; *h = s_h; }
