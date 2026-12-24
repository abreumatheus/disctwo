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
typedef struct { u16 fast[1 << FAST], count[16], sym[288]; } codes;
static codes s_lit, s_dist;
static u32 hold; static int nb;         /* bits read ahead, lowest first */
static enum { P_HEAD, P_BLOCK, P_STORED, P_CODES } p_state;
static u32 p_last, p_left;
static u32 p_w, p_h, p_depth, p_type, p_bpp, p_row, p_y;       /* p_bpp: distance to the pixel on the left; p_row: bytes per row */
static u8 *p_line[2], *p_win; static u32 p_size, w_at, w_row;   /* window; where it ends, where the current row starts */
/* taking the file apart: only the data of IDAT chunks goes to s_in */
static enum { C_HEAD, C_IDAT, C_KEEP, C_SKIP } c_mode;
static u32 c_left, c_have; static u8 c_head[8], c_ihdr[13], c_pal[768], *c_to; static u32 c_room;
static int c_seen;

static void png_open(void) {
  p_state = P_HEAD; p_last = p_y = w_at = w_row = hold = nb = 0;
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

/* Input is checked once per step: s_in holds enough for it, or ends with zeros. */
#define FILL() do { hold |= ((const word *)ip)->v << nb; ip += (31 - nb) >> 3; nb |= 24; } while (0)
static u32 bits(int n) { u32 v; if (nb < n) FILL(); v = hold & ((1u << n) - 1); hold >>= n; nb -= n; return v; }
static void build(codes *h, const u8 *len, u32 n) {
  u16 at[16], next[16]; u32 i, l, k, code = 0;
  memset(h, 0, sizeof *h);
  for (i = 0; i < n; i++) h->count[len[i]]++;
  h->count[0] = at[0] = 0;
  for (l = 1; l < 16; l++) at[l] = at[l - 1] + h->count[l - 1], next[l] = code = (code + h->count[l - 1]) << 1;
  for (i = 0; i < n; i++) {
    if (!(l = len[i])) continue;
    h->sym[at[l]++] = i;
    u32 c = next[l]++, r = 0;
    if (l > FAST) continue;
    for (k = 0; k < l; k++) r |= (c >> k & 1) << (l - 1 - k);
    for (; r < 1 << FAST; r += 1 << l) h->fast[r] = i << 4 | l;
  }
}
static u32 slow(const codes *h) {       /* codes of more than FAST bits. 999: there is no such code */
  int code = 0, first = 0, index = 0, l;
  for (l = 1; l < 16; l++) {
    code |= hold & 1; hold >>= 1; nb--;
    const int c = h->count[l];
    if (code - c < first) { index += code - first; return index >= 0 && index < 288 ? h->sym[index] : 999; }
    index += c; first = (first + c) << 1; code <<= 1;
  }
  return 999;
}
#define SYM(h, s) do { const u32 e_ = (h)->fast[hold & ((1 << FAST) - 1)]; if (e_) hold >>= e_ & 15, nb -= e_ & 15, s = e_ >> 4; else s = slow(h); } while (0)

static int lengths(u32 type) {          /* the code tables at the start of a block */
  static const u8 order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  u8 len[320]; u32 i, s;
  if (type == 1) {
    for (i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    build(&s_lit, len, 288); memset(len, 5, 30); build(&s_dist, len, 30);
    return 1;
  }
  const u32 nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
  memset(len, 0, 19);
  for (i = 0; i < nc; i++) len[order[i]] = bits(3);
  build(&s_lit, len, 19);
  for (i = 0; i < nl + nd;) {
    if (nb < 15) FILL();
    SYM(&s_lit, s);
    if (s < 16) { len[i++] = s; continue; }
    u32 v = 0, n;
    if (s == 16) { if (!i) return 0; v = len[i - 1]; n = 3 + bits(2); }
    else if (s == 17) n = 3 + bits(3);
    else if (s == 18) n = 11 + bits(7);
    else return 0;
    if (i + n > nl + nd) return 0;
    while (n--) len[i++] = v;
  }
  build(&s_dist, len + nl, nd); build(&s_lit, len, nl);
  return 1;
}

static int unfilter(const u8 *r, u8 *c, const u8 *u) {     /* filtered row, result, row above */
  const u32 f = *r++, n = p_row, b = p_bpp; u32 i, ch;
  if (f == 0) memcpy(c, r, n);
  else if (f == 1) for (i = 0; i < n; i++) c[i] = r[i] + c[(int)i - (int)b];
  else if (f == 2) for (i = 0; i < n; i++) c[i] = r[i] + u[i];
  else if (f == 3) for (i = 0; i < n; i++) c[i] = r[i] + ((c[(int)i - (int)b] + u[i]) >> 1);
  else if (f == 4) for (ch = 0; ch < b; ch++) {           /* one channel at a time, so that left and upper left stay in registers */
    int left = 0, corner = 0; const u8 *q = r + ch, *v = u + ch, *e = r + n; u8 *o = c + ch;
    for (; q < e; q += b, v += b, o += b) {
      const int up = *v; int x = up - corner, y = left - corner, z = x + y;
      if (x < 0) x = -x; if (y < 0) y = -y; if (z < 0) z = -z;
      if (x > y || x > z) left = y <= z ? up : corner;
      corner = up; *o = left = (left + *q) & 255;
    }
  } else return 0;
  return 1;
}
static int png_row(void) {
  u8 *c = p_line[~p_y & 1]; u32 i, k;
  if (!unfilter(p_win + w_row, c, p_line[p_y & 1])) return 0;
  while (wanted(p_y)) {
    const u32 wide = p_depth >> 4, mask = (1 << p_depth) - 1;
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
  bits(16);                                               /* zlib header */
  p_state = P_BLOCK;
  return ART_MORE;
}
static int png_step(void) {
  static const u16 base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const u16 back[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const u8 more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  u32 s, d, n;
  if (ip > iend) return ART_BAD;                          /* cut off: used the zeros behind the end */
  if (p_state == P_HEAD) return png_head();
  if (p_state == P_BLOCK) {
    if (p_last) return ART_BAD;                           /* the data ended before the picture did */
    p_last = bits(1); const u32 type = bits(2);
    if (type == 3) return ART_BAD;
    if (type) { p_state = P_CODES; return lengths(type) ? ART_MORE : ART_BAD; }
    bits(nb & 7); p_left = bits(16); bits(16); p_state = P_STORED;
    return ART_MORE;
  }
  u8 *w = p_win + w_at, *lim = p_win + w_row + p_row + 1;
  /* No more symbols than the input lasts for: each takes up to 6 bytes and makes at least one. */
  const u32 left = iend - ip, safe = s_eof ? left / 6 + 1 : left / 6 - 1;
  if (lim > w + safe) lim = w + safe;
  if (p_state == P_STORED) {
    for (; w < lim && p_left; p_left--) *w++ = bits(8);
    if (!p_left) p_state = P_BLOCK;
  } else while (w < lim) {
    if (nb < 15) FILL();
    SYM(&s_lit, s);
    if (s < 256) { *w++ = s; continue; }
    if (s == 256) { p_state = P_BLOCK; break; }
    if ((s -= 257) > 28) return ART_BAD;
    n = base[s] + (more[s] ? bits(more[s]) : 0);
    if (nb < 15) FILL();
    SYM(&s_dist, d);
    if (d > 29) return ART_BAD;
    d = back[d] + (d > 3 ? bits((d >> 1) - 1) : 0);
    if (d > (u32)(w - p_win)) return ART_BAD;
    const u8 *f = w - d;
    if (d >= 4) for (; n > 3; n -= 4, w += 4, f += 4) ((word *)w)->v = ((const word *)f)->v;
    while (n--) *w++ = *f++;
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
typedef struct { u16 fast[512]; u32 end[18]; int delta[17]; u8 sym[256]; } table;     /* 0: up to 9 bits in one look */
static table s_tab[2][4];
static u16 s_quant[4][64];
static struct { u32 id, h, v, tq, td, ta, n, bw, bh, stride, seen; int dc; u8 *pix; s16 *co; } s_c[3];
static u16 s_cx[3][ART_SIDE][3];        /* s_x for each colour */
static u32 s_nc, s_hm, s_vm, s_mw, s_mh, s_prog, s_ri, s_until;     /* colours, blocks per unit, units, restart interval */
static u32 j_w, j_h;                    /* true size */
static enum { J_MARK, J_SKIP, J_SCAN, J_PSCAN, J_SHOW } j_state;
static u32 j_skip, j_x, j_y;
static u32 z_ss, z_se, z_al, z_n, z_c[3]; static int z_run;         /* the current scan */
static u32 jb; static int jn, j_mark;   /* bits read ahead, highest first; stopped at a marker */
static const u8 zig[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
  35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

static void jpeg_open(void) {
  j_state = J_MARK; s_nc = s_ri = 0; j_y = 0;
  memset(s_tab, 0, sizeof s_tab); memset(s_quant, 0, sizeof s_quant);
}
static void jfill(void) {
  for (; jn <= 24; jn += 8) {
    u32 c = 0;
    if (!j_mark && ip < iend) {
      c = *ip++;
      if (c == 255) { if (ip < iend && !*ip) ip++; else ip--, j_mark = 1, c = 0; }
    }
    jb |= c << (24 - jn);
  }
}
static u32 jbits(int n) { u32 v; if (!n) return 0; if (jn < n) jfill(); v = jb >> (32 - n); jb <<= n; jn -= n; return v; }
static int value(int n) { const int v = jbits(n); return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static u32 jslow(const table *t) {
  u32 l = 10; const u32 c = jb >> 16;
  while (l < 17 && c >= t->end[l]) l++;
  if (l > 16) { jb <<= 16; jn -= 16; return 0; }          /* no such code: damaged */
  const u32 s = t->sym[((jb >> (32 - l)) + t->delta[l]) & 255];
  jb <<= l; jn -= l;
  return s;
}
static inline u32 jsym(const table *t) {
  if (jn < 16) jfill();
  const u32 e = t->fast[jb >> 23];
  if (!e) return jslow(t);
  jb <<= e >> 8; jn -= e >> 8;
  return e & 255;
}

static void idct(const int *b, u32 n, u8 *o, u32 stride) {
  static const s16 two[2][2] = {{2896, 2896}, {2896, -2896}};
  static const s16 four[4][4] = {{2896, 3784, 2896, 1567}, {2896, 1567, -2896, -3784}, {2896, -1567, -2896, 3784}, {2896, -3784, 2896, -1567}};
  const s16 *m = n == 2 ? two[0] : four[0]; int t[4][4], s; u32 x, y, u, any = 0;
  for (u = 1; u < n * n; u++) any |= b[u];
  if (!any) {
    s = (b[0] >> 3) + 128; s = s < 0 ? 0 : s > 255 ? 255 : s;
    for (y = 0; y < n; y++, o += stride) for (x = 0; x < n; x++) o[x] = s;
    return;
  }
  for (y = 0; y < n; y++) for (x = 0; x < n; x++) { for (s = u = 0; u < n; u++) s += b[y * n + u] * m[x * n + u]; t[y][x] = s >> 8; }
  for (y = 0; y < n; y++, o += stride) for (x = 0; x < n; x++) {
    for (s = u = 0; u < n; u++) s += t[u][x] * m[y * n + u];
    s = (s >> 18) + 128; o[x] = s < 0 ? 0 : s > 255 ? 255 : s;
  }
}
static void block(u32 c, u8 *o) {       /* one block of a baseline JPEG */
  int b[16], v; const table *t = &s_tab[1][s_c[c].ta]; const u16 *q = s_quant[s_c[c].tq]; const u32 n = s_c[c].n; u32 k, r, s, z;
  for (k = 1; k < n * n; k++) b[k] = 0;
  s_c[c].dc += value(jsym(&s_tab[0][s_c[c].td]) & 15);
  b[0] = s_c[c].dc * q[0];
  /* Most of the time goes here, so this is jsym() and value() with everything in registers */
  u32 w = jb; int have = jn; const u8 *p = ip, *const end = iend;
#define OUT() (jb = w, jn = have, ip = p)
#define IN() (w = jb, have = jn, p = ip)
#define ATLEAST16() if (have < 16) { while (have <= 24 && p < end && (r = *p) != 255) w |= r << (24 - have), have += 8, p++; if (have < 16) OUT(), jfill(), IN(); }
  for (k = 1; k < 64; k++) {
    ATLEAST16();
    s = t->fast[w >> 23];
    if (s) { r = s >> 8; w <<= r; have -= r; } else OUT(), s = jslow(t), IN();
    r = s >> 4 & 15; s &= 15;
    if (!s) { if (r < 15) break; k += 15; continue; }
    k += r; z = zig[k & 63];
    if (have < (int)s) ATLEAST16();
    if ((z & 7) < n && z >> 3 < n) { v = w >> (32 - s); if (!(w >> 31)) v -= (1 << s) - 1; b[(z >> 3) * n + (z & 7)] = v * q[k & 63]; }
    w <<= s; have -= s;
  }
  OUT();
  idct(b, n, o, s_c[c].stride);
}
static void unit_row(void) {            /* a row of units is in the pixel buffers: add it to the result */
  const u32 n = s_vm * s_c[0].n, y0 = j_y * n; u32 y, i, k;
  for (y = 0; y < n; y++) while (wanted(y0 + y)) {
    const u8 *p[3]; for (i = 0; i < s_nc; i++) p[i] = s_c[i].pix + y * s_c[i].v * s_c[i].n / n * s_c[i].stride;
    for (i = 0; i < s_w; i++) {
      int l = 0, u = -384, v = -384;
      for (k = 0; k < 3; k++) l += p[0][s_cx[0][i][k]];
      u16 *s = s_sum[i];
      if (s_nc == 1) { s[0] += l, s[1] += l, s[2] += l; continue; }
      for (k = 0; k < 3; k++) u += p[1][s_cx[1][i][k]], v += p[2][s_cx[2][i][k]];
      const int r = l + (v * 359 >> 8), g = l - ((u * 88 + v * 183) >> 8), b = l + (u * 454 >> 8);
      s[0] += r < 0 ? 0 : r > 765 ? 765 : r; s[1] += g < 0 ? 0 : g > 765 ? 765 : g; s[2] += b < 0 ? 0 : b > 765 ? 765 : b;
    }
    added();
  }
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
  u32 c;
  for (c = 0; c < s_nc; c++) for (i = 0; i < s_w; i++) for (k = 0; k < 3; k++) s_cx[c][i][k] = s_x[i][k] * s_c[c].h * s_c[c].n / (s_hm * n);
  return ART_MORE;
}
static int huffman(const u8 *s, u32 len) {
  while (len >= 17) {
    table *t = &s_tab[*s >> 4 & 1][*s & 3]; const u8 *count = s + 1; u32 code = 0, l, i, k, j = 0, total = 0;
    for (l = 0; l < 16; l++) total += count[l];
    if (total > 256 || len < 17 + total) return ART_BAD;
    memset(t, 0, sizeof *t); memcpy(t->sym, s + 17, total);
    for (l = 1; l < 17; l++, code <<= 1) {
      t->delta[l] = j - code;
      for (i = 0; i < count[l - 1]; i++, code++, j++)
        if (l <= 9) for (k = code << (9 - l); k < (code + 1) << (9 - l) && k < 512; k++) t->fast[k] = l << 8 | t->sym[j];
      t->end[l] = code << (16 - l);
    }
    s += 17 + total; len -= 17 + total;
  }
  return ART_MORE;
}
static u32 highest(u32 n) { return n == 1 ? 0 : n == 2 ? 4 : 24; }      /* the last frequency needed, in zigzag order */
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
  jb = jn = j_mark = z_run = j_x = j_y = 0; s_until = s_ri;
  for (i = 0; i < s_nc; i++) s_c[i].dc = 0;
  if (!s_prog) { j_state = J_SCAN; return z_n == s_nc ? ART_MORE : ART_BAD; }
  if (z_ss > z_se || z_se > 63 || (z_ss ? z_n != 1 : z_se != 0) || z_al > 13) return ART_BAD;
  /* Later scans only refine values by a bit or two. Without them the picture is off by less than can be seen here. */
  j_state = use && !(s[2] >> 4) ? J_PSCAN : J_MARK;
  return ART_MORE;
}
static int marker(void) {               /* find the next one, and read what follows it */
  const u8 *e = iend - 3; u32 m, len; int r = ART_MORE;
  if (iend - ip < 4) return s_prog && s_nc && s_c[0].seen ? j_state = J_SHOW, j_y = 0, ART_MORE : ART_BAD;     /* cut off: show what there is */
  while (ip < e && !(ip[0] == 255 && ip[1] && ip[1] != 255 && (ip[1] & 0xf8) != 0xd0)) ip++;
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
  jb = jn = j_mark = z_run = 0;
  for (i = 0; i < s_nc; i++) s_c[i].dc = 0;
}
static int pscan(void) {                /* a few units of a progressive scan that is needed */
  u32 c = z_c[0], i, a, b, k, u;
  const int one = z_n == 1;
  /* A scan of one colour leaves out blocks beyond the edge of the picture. */
  const u32 wide = one ? ((j_w * s_c[c].h + s_hm - 1) / s_hm + 7) / 8 : s_mw, high = one ? ((j_h * s_c[c].v + s_vm - 1) / s_vm + 7) / 8 : s_mh;
  for (u = 0; u < 8; u++) {
    restart();
    if (!z_ss) for (i = 0; i < z_n; i++) {
      c = z_c[i]; const u32 h = one ? 1 : s_c[c].h, v = one ? 1 : s_c[c].v, sq = s_c[c].n * s_c[c].n;
      for (a = 0; a < v; a++) for (b = 0; b < h; b++) {
        s_c[c].dc += value(jsym(&s_tab[0][s_c[c].td]) & 15);
        s_c[c].co[((j_y * v + a) * s_c[c].bw + j_x * h + b) * sq] = s_c[c].dc << z_al;
      }
    } else if (z_run) z_run--;
    else {
      const table *t = &s_tab[1][s_c[c].ta]; const u32 n = s_c[c].n; s16 *co = s_c[c].co + (j_y * s_c[c].bw + j_x) * n * n;
      for (k = z_ss; k <= z_se; k++) {
        u32 r = jsym(t); const u32 s = r & 15; r >>= 4;
        if (!s) { if (r < 15) { z_run = (1 << r) - 1 + jbits(r); break; } k += 15; continue; }
        k += r; const int v = value(s) << z_al; const u32 z = zig[k & 63];
        if ((z & 7) < n && z >> 3 < n) co[(z >> 3) * n + (z & 7)] = v;
      }
    }
    if (++j_x < wide) continue;
    j_x = 0;
    if (++j_y < high) continue;
    int all = 1;                        /* the scan is complete. Was it the last one we need? */
    for (i = 0; i < z_n; i++) if (z_se >= highest(s_c[z_c[i]].n)) s_c[z_c[i]].seen |= 2; else s_c[z_c[i]].seen |= 1;
    for (i = 0; i < s_nc; i++) if (!(s_c[i].seen & 2)) all = 0;
    j_state = all ? J_SHOW : J_MARK; j_y = 0;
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
  if (j_state == J_PSCAN) return pscan();
  if (j_state == J_SCAN) {
    restart();
    for (c = 0; c < s_nc; c++) for (a = 0; a < s_c[c].v; a++) for (b = 0; b < s_c[c].h; b++)
      block(c, s_c[c].pix + (a * s_c[c].stride + j_x * s_c[c].h + b) * s_c[c].n);
    if (++j_x < s_mw) return ART_MORE;
    j_x = 0;
  } else for (c = 0; c < s_nc; c++) for (a = 0; a < s_c[c].v; a++) {    /* J_SHOW: a progressive JPEG has all it needs */
    const u32 n = s_c[c].n, sq = n * n; const u16 *q = s_quant[s_c[c].tq]; const s16 *co = s_c[c].co + (j_y * s_c[c].v + a) * s_c[c].bw * sq; int t[16]; u32 qq[16];
    for (k = 0; k < 64; k++) if ((zig[k] & 7) < n && zig[k] >> 3 < n) qq[(zig[k] >> 3) * n + (zig[k] & 7)] = q[k];
    for (b = 0; b < s_c[c].bw; b++, co += sq) { for (i = 0; i < sq; i++) t[i] = co[i] * qq[i]; idct(t, n, s_c[c].pix + (a * s_c[c].stride + b) * n, s_c[c].stride); }
  }
  unit_row();
  return ++j_y == s_mh ? ART_DONE : ART_MORE;
}
static u32 jpeg_progress(void) {
  if (s_nc && s_prog) return (s_fed - (iend - ip)) / (s_size / 100 + 1);      /* it usually ends well before 100 */
  return j_state == J_SCAN ? j_y * 100 / s_mh : 0;
}

/* ---- */
void art_open(int kind, u32 size) {
  s_kind = kind; s_size = size; s_eof = s_stop = s_fed = s_max = s_used = s_out = 0; s_w = 2; s_h = 1;
  ip = iend = s_in;
  if (kind == ART_PNG) png_open(); else jpeg_open();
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
  const int r = s_kind == ART_PNG ? png_step() : jpeg_step();
  if (r >= ART_DONE) s_stop = r;
  return r;
}
u32 art_progress(void) {
  u32 p = s_kind == ART_PNG ? png_progress() : jpeg_progress();
  if (p > 100) p = 100;
  return s_max = p > s_max ? p : s_max;
}
void art_size(u32 *w, u32 *h) { *w = s_w; *h = s_h; }
