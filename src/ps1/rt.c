#include "rt.h"
#include <stdarg.h>
#include "font8x8_basic.h"    /* Third-party: Daniel Hepper, https://github.com/dhepper/font8x8, public domain */

#define GP0 REG32(0x1f801810)
#define GP1 REG32(0x1f801814)
#define T1_CNT REG32(0x1f801110)
#define T1_MODE REG32(0x1f801114)
#define T2_CNT REG32(0x1f801120)
#define T2_MODE REG32(0x1f801124)

static int cx, cy;
void rt_init(void) {
  REG32(0x1f801074) = 0;                     /* I_MASK: no interrupts */
  T1_MODE = 0x100;                           /* timer 1: count hblanks */
  T2_MODE = 0x200;                           /* timer 2: sysclk/8 */
  u32 pal = GP1 & 0x00100000;                /* keep whatever video standard the console booted in */
  GP1 = 0x00000000;
  GP1 = 0x08000001 | (pal ? 8 : 0);          /* 320x240 */
  GP1 = 0x05000000;
  GP1 = 0x06000000 | 0x260 | (0xc60 << 12);
  GP1 = pal ? 0x07000000 | 0x2b | (0x11b << 10) : 0x07000000 | 0x10 | (0x100 << 10);
  GP0 = 0x02000000; GP0 = 0; GP0 = (240 << 16) | 320;  /* clear to black */
  GP1 = 0x03000000;                          /* display on */
}
static void tty(int c) {
  register int a0 __asm__("$4") = c; register int t1 __asm__("$9") = 0x3d; register int t2 __asm__("$10") = 0xb0;
  __asm__ volatile("jalr %2; nop" : "+r"(a0), "+r"(t1), "+r"(t2) : : "$1","$2","$3","$5","$6","$7","$8","$11","$12","$13","$14","$15","$24","$25","$31","memory");
}
static void put(int c) {
  int x, y;
  if (c == '\n') { tty('\r'); tty('\n'); cx = 0; cy++; return; }
  tty(c);
  if (cx < 38 && cy < 28 && c < 128) {
    while (!(GP1 & 0x04000000)) ;
    GP0 = 0xa0000000; GP0 = ((8 + cy * 8) << 16) | (8 + cx * 8); GP0 = (8 << 16) | 8;
    for (y = 0; y < 8; y++) for (x = 0; x < 8; x += 2)
      GP0 = ((font8x8_basic[c][y] >> x & 1) ? 0x7fff : 0) | ((font8x8_basic[c][y] >> x & 2) ? 0x7fff0000 : 0);
  }
  cx++;
}
static void num(u32 v, u32 base, int width) {
  char b[12]; int n = 0;
  do b[n++] = "0123456789abcdef"[v % base]; while (v /= base);
  while (width-- > n) put(' ');
  while (n) put(b[--n]);
}
void print(const char *f, ...) {
  va_list ap; va_start(ap, f);
  for (; *f; f++) {
    if (*f != '%') { put(*f); continue; }
    int w = 0; f++;
    while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
    if (*f == 's') { const char *s = va_arg(ap, const char *); while (*s) { put(*s++); w--; } while (w-- > 0) put(' '); }
    else if (*f == 'u') num(va_arg(ap, u32), 10, w);
    else if (*f == 'd') { int v = va_arg(ap, int); if (v < 0) { put('-'); v = -v; } num(v, 10, w); }
    else if (*f == 'x') num(va_arg(ap, u32), 16, w);
    else if (*f == 'f') { u32 v = va_arg(ap, u32); num(v / 10, 10, w - 2); put('.'); num(v % 10, 10, 0); }
    else put(*f);
  }
  va_end(ap);
}

/* Timer 2 (sysclk/8) is exact but wraps every 15 ms; timer 1 (hblank) resolves the wraps. */
u32 cycles(void) {
  static u32 acc, p1, p2; static int started;
  u32 t1 = T1_CNT & 0xffff, t2 = T2_CNT & 0xffff;
  if (!started) { started = 1; p1 = t1; p2 = t2; }
  u32 fine = (t2 - p2) & 0xffff, coarse = ((t1 - p1) & 0xffff) * 269;  /* ~2153 cycles per hblank / 8 */
  while (fine + 32768 < coarse) fine += 65536;
  p1 = t1; p2 = t2; acc += fine;
  return acc * 8;
}

extern char _end[];
static char *heap;
void heap_reset(void) { heap = (char *)(((u32)_end + 15) & ~15); }
void *rt_malloc(unsigned long n) {
  char *p = heap; heap += (n + 7) & ~7ul;
  if ((u32)heap > 0x801f8000) { print("out of memory\n"); for (;;) ; }
  return p;
}
void *malloc(unsigned long n) { return rt_malloc(n); }
void free(void *p) { (void)p; }

/* The toolchain's libgcc is built for newer MIPS chips, so the few helpers GCC needs live here. */
void *memcpy(void *d, const void *s, unsigned long n) {
  u8 *a = d; const u8 *b = s;
  while (n && ((u32)a & 3)) *a++ = *b++, n--;
  if (!((u32)b & 3)) for (; n >= 4; n -= 4, a += 4, b += 4) *(u32 *)a = *(const u32 *)b;
  else for (; n >= 4; n -= 4, a += 4, b += 4) *(u32 *)a = ((const struct { u32 v; } __attribute__((packed)) *)b)->v;   /* lwl/lwr */
  while (n--) *a++ = *b++;
  return d;
}
void *memmove(void *d, const void *s, unsigned long n) {
  u8 *a = d; const u8 *b = s;
  if (a <= b) return memcpy(d, s, n);   /* memcpy above copies forwards */
  while (n--) a[n] = b[n];
  return d;
}
void *memset(void *d, int c, unsigned long n) {
  u8 *a = d; u32 w = (c & 255) * 0x01010101u;
  while (n && ((u32)a & 3)) *a++ = c, n--;
  for (; n >= 4; n -= 4, a += 4) *(u32 *)a = w;
  while (n--) *a++ = c;
  return d;
}
int memcmp(const void *p, const void *q, unsigned long n) { const u8 *a = p, *b = q; for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
typedef union { long long v; struct { u32 lo; s32 hi; } w; } DW;
long long __ashldi3(long long v, int n) { DW a = { v }, b; if (n >= 32) { b.w.hi = a.w.lo << (n - 32); b.w.lo = 0; } else if (n) { b.w.hi = (a.w.hi << n) | (a.w.lo >> (32 - n)); b.w.lo = a.w.lo << n; } else return v; return b.v; }
long long __lshrdi3(long long v, int n) { DW a = { v }, b; if (n >= 32) { b.w.lo = (u32)a.w.hi >> (n - 32); b.w.hi = 0; } else if (n) { b.w.lo = (a.w.lo >> n) | ((u32)a.w.hi << (32 - n)); b.w.hi = (u32)a.w.hi >> n; } else return v; return b.v; }
long long __ashrdi3(long long v, int n) { DW a = { v }, b; if (n >= 32) { b.w.lo = a.w.hi >> (n - 32); b.w.hi = a.w.hi >> 31; } else if (n) { b.w.lo = (a.w.lo >> n) | ((u32)a.w.hi << (32 - n)); b.w.hi = a.w.hi >> n; } else return v; return b.v; }
u64 __udivdi3(u64 a, u64 b) { u64 q = 0, r = 0; int i; if (!b) return ~0ull; for (i = 63; i >= 0; i--) { r = (r << 1) | ((a >> i) & 1); if (r >= b) { r -= b; q |= 1ull << i; } } return q; }
u64 __umoddi3(u64 a, u64 b) { return a - __udivdi3(a, b) * b; }
void *realloc(void *p, unsigned long n) { void *q = rt_malloc(n); if (p) memmove(q, p, n); return q; }
u32 __bswapsi2(u32 x) { u32 m = 0xff00ff; x = (x << 16) | (x >> 16); return ((x & m) << 8) | ((x >> 8) & m); }
u64 __bswapdi2(u64 x) { return ((u64)__bswapsi2((u32)x) << 32) | __bswapsi2((u32)(x >> 32)); }
