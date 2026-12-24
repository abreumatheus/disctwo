/* sim.c - tiny R3000A + GTE (MVMVA only) simulator with a PS1 timing model.
 *
 * Purpose: run the benchmark PS-EXE on a PC, get repeatable cycle estimates, and catch
 * pipeline hazards that silently corrupt data on the real chip.
 *
 * Timing model (a model, not a measurement - real hardware is the judge):
 *   instruction                 1 cycle if in the 4 KB direct-mapped I-cache
 *   I-cache miss                4 + words left in the 4-word line
 *   load, scratchpad            1 (no stall)         load, main RAM   6 (5 stall)
 *   store, main RAM             1, via a 4-entry write queue draining 1 per 4 cycles;
 *                               RAM loads wait for the queue to empty
 *   mult                        6 / 9 / 13 by magnitude of rs, runs in background; div 36
 *   MVMVA                       8, runs in background
 * Hazards reported: load-delay use, mult too soon after mfhi/mflo, GTE input written < 2
 * instructions before a command, GTE input overwritten while a command is running.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef uint32_t u32; typedef int32_t s32; typedef int16_t s16; typedef uint16_t u16;
typedef uint8_t u8; typedef int64_t s64; typedef uint64_t u64;

static u8 ram[2 << 20], spad[1024];
static u32 r[32], hi, lo, pc, npc;
static u64 cyc, insn;
static u32 gd[32], gc[32];
static u64 gte_done, mul_done, gdw[32], gcw[32], gte_in_d, gte_in_c, last_mf;
static u64 wq[4]; static int wqn;
static int ld_reg = -1; static u32 ld_val;
static u64 hazn, prof[1 << 19], st_ic, st_ld, st_wq, st_mul, st_gte;

static void hazard(const char *m) { if (hazn++ < 20) fprintf(stderr, "HAZARD %s at pc=%08x\n", m, pc); }
static void die(const char *m, u32 a) { fflush(stdout); fprintf(stderr, "SIM: %s %08x at pc=%08x ra=%08x\n", m, a, pc, r[31]); exit(2); }
static void wqdrain(void) { int j = 0; while (j < wqn && wq[j] <= cyc) j++; if (j) { memmove(wq, wq + j, (wqn - j) * 8); wqn -= j; } }

static u32 rd(u32 a, int sz) {
  u32 p = a & 0x1fffffff; u8 *m;
  if (a & (sz - 1)) die("unaligned read", a);
  if (p < 0x800000) {
    m = ram + (p & 0x1fffff); wqdrain();
    if (wqn) { u64 w = wq[wqn - 1] - cyc; st_wq += w; cyc += w; wqn = 0; }
    cyc += 5; st_ld += 5;
  } else if (p >= 0x1f800000 && p < 0x1f800400) m = spad + (p & 0x3ff);
  else {
    cyc += 3;
    if (p == 0x1f801110) return (cyc / 2146) & 0xffff;  /* timer 1: hblank (NTSC ~2146 cycles) */
    if (p == 0x1f801120) return (cyc / 8) & 0xffff;     /* timer 2: sysclk/8 */
    if (p == 0x1f801814) return 0x1c000000;             /* GPUSTAT: ready */
    if (p == 0x1f802080) return 0x314d4953;             /* "SIM1" */
    return 0;
  }
  return sz == 4 ? *(u32 *)m : sz == 2 ? *(u16 *)m : *m;
}
static void wr(u32 a, u32 v, int sz) {
  u32 p = a & 0x1fffffff; u8 *m;
  if (a & (sz - 1)) die("unaligned write", a);
  if (p < 0x800000) {
    m = ram + (p & 0x1fffff); wqdrain();
    if (wqn == 4) { u64 w = wq[0] - cyc; st_wq += w; cyc += w; wqdrain(); }
    u64 s = wqn ? wq[wqn - 1] : cyc; wq[wqn++] = s + 4;
  } else if (p >= 0x1f800000 && p < 0x1f800400) m = spad + (p & 0x3ff);
  else return;
  if (sz == 4) *(u32 *)m = v; else if (sz == 2) *(u16 *)m = v; else *m = v;
}

static void gte_wait(void) { if (gte_done > cyc) { st_gte += gte_done - cyc; cyc = gte_done; } }
static u32 gte_rd(int n) { gte_wait(); return ((n >= 8 && n <= 11) || n == 1 || n == 3 || n == 5) ? (u32)(s32)(s16)gd[n] : gd[n]; }
static void gte_wd(int n, u32 v) { if (gte_done > cyc && (gte_in_d >> n & 1)) hazard("GTE data reg overwritten during command"); gd[n] = v; gdw[n] = insn; }
static void gte_wc(int n, u32 v) { if (gte_done > cyc && (gte_in_c >> n & 1)) hazard("GTE ctrl reg overwritten during command"); gc[n] = v; gcw[n] = insn; }
static s32 l16(u32 v) { return (s16)v; }
static s32 h16(u32 v) { return (s16)(v >> 16); }
static void gte_cmd(u32 op) {
  if ((op & 0x3f) != 0x12) die("GTE op not modelled", op);
  gte_wait();
  int sf = (op >> 19 & 1) * 12, mx = op >> 17 & 3, vv = op >> 15 & 3, cv = op >> 13 & 3, lm = op >> 10 & 1, i, j;
  s32 V[3], M[9]; u64 id, ic;
  if (mx == 3 || cv == 2) die("odd MVMVA", op);
  if (vv < 3) { V[0] = l16(gd[vv * 2]); V[1] = h16(gd[vv * 2]); V[2] = l16(gd[vv * 2 + 1]); id = 3ull << (vv * 2); }
  else { for (i = 0; i < 3; i++) V[i] = l16(gd[9 + i]); id = 7 << 9; }
  u32 *c = gc + mx * 8;
  for (i = 0; i < 9; i++) M[i] = i & 1 ? h16(c[i / 2]) : l16(c[i / 2]);
  ic = 31ull << (mx * 8); if (cv < 3) ic |= 7ull << (cv * 8 + 5);
  for (i = 0; i < 32; i++) {
    if ((id >> i & 1) && insn - gdw[i] < 3 && gdw[i]) hazard("GTE data load too close to command");
    if ((ic >> i & 1) && insn - gcw[i] < 3 && gcw[i]) hazard("GTE ctrl load too close to command");
  }
  for (i = 0; i < 3; i++) {
    s64 s = cv < 3 ? (s64)(s32)gc[cv * 8 + 5 + i] << 12 : 0;
    for (j = 0; j < 3; j++) s += (s64)M[i * 3 + j] * V[j];
    s32 m = (s32)(s >> sf), t = m;
    gd[25 + i] = m; if (t > 32767) t = 32767; if (t < (lm ? 0 : -32768)) t = lm ? 0 : -32768; gd[9 + i] = t;
  }
  gte_in_d = id; gte_in_c = ic; gte_done = cyc + 8;
}

static void profile(const char *path) { /* nm -n output -> cycles per function */
  FILE *s = fopen(path, "r"); char n[256], pn[256] = "", t; u32 a, pa = 0, x; int k = 0, q, j;
  static struct { char n[64]; u64 c; } e[2048];
  while (s && fscanf(s, "%x %c %255s", &a, &t, n) == 3) {
    if ((t | 32) != 't') continue;
    if (pa && a > pa) { u64 c = 0; for (x = pa; x < a; x += 4) c += prof[(x & 0x1fffff) >> 2]; if (c && k < 2048) { snprintf(e[k].n, 64, "%s", pn); e[k++].c = c; } }
    pa = a; strcpy(pn, n);
  }
  if (s) fclose(s);
  for (q = 0; q < 25; q++) {
    int b = -1; for (j = 0; j < k; j++) if (e[j].c && (b < 0 || e[j].c > e[b].c)) b = j;
    if (b < 0) break;
    fprintf(stderr, "%10.3fM %5.1f%%  %s\n", e[b].c / 1e6, 100.0 * e[b].c / cyc, e[b].n); e[b].c = 0;
  }
}

int main(int argc, char **argv) {
  static u32 la[256]; static u8 vf[256]; /* I-cache: line address, first valid word */
  u8 h[2048]; FILE *f, *dump = 0; const char *syms = 0; int i;
  if (argc < 2) { fprintf(stderr, "usage: sim file.exe [-p nm-file] [-o dump of buffer returned in v0/v1]\n"); return 1; }
  if (!(f = fopen(argv[1], "rb"))) { perror(argv[1]); return 1; }
  if (fread(h, 1, 2048, f) != 2048 || memcmp(h, "PS-X EXE", 8)) die("not a PS-EXE", 0);
  u32 ta = *(u32 *)(h + 0x18), tl = *(u32 *)(h + 0x1c);
  if ((ta & 0x1fffff) + (u64)tl > sizeof ram) die("too big", tl);
  if (fread(ram + (ta & 0x1fffff), 1, tl, f) != tl) die("short file", tl);
  fclose(f);
  for (i = 2; i + 1 < argc; i += 2) { if (!strcmp(argv[i], "-p")) syms = argv[i + 1]; if (!strcmp(argv[i], "-o")) dump = fopen(argv[i + 1], "wb"); }
  pc = *(u32 *)(h + 0x10); npc = pc + 4; r[29] = 0x801ffff0; r[31] = 0xdead0000; memset(la, 0xff, sizeof la);

  while (pc != 0xdead0000) {
    u32 bv = pc & 0x1fffffff;
    if (bv == 0xa0 || bv == 0xb0 || bv == 0xc0) { /* BIOS: only putchar does anything */
      if ((bv == 0xb0 && r[9] == 0x3d) || (bv == 0xa0 && r[9] == 0x3c)) putchar(r[4]);
      if (ld_reg > 0) { r[ld_reg] = ld_val; ld_reg = -1; }
      pc = r[31]; npc = pc + 4; r[2] = 0; continue;
    }
    if (bv >= sizeof ram || bv & 3) die("bad pc", pc);
    u64 t0 = cyc; u32 ix = (bv >> 2) & 3, ln = (bv >> 4) & 255, cur = pc;
    if (la[ln] != bv >> 4 || ix < vf[ln]) { u32 w = 8 - ix; cyc += w; st_ic += w; la[ln] = bv >> 4; vf[ln] = ix; }
    u32 op = *(u32 *)(ram + bv); insn++; cyc++;
    int o = op >> 26, rs = op >> 21 & 31, rt = op >> 16 & 31, d = op >> 11 & 31, sh = op >> 6 & 31, fn = op & 63;
    u32 im = op & 0xffff, S = r[rs], T = r[rt], pv = ld_val, nn = npc + 4, wval = 0, nv = 0;
    s32 si = (s16)im; int pr = ld_reg, wreg = 0, ut = 0, us = 0, nl = -1; ld_reg = -1;
#define W(n, v) do { wreg = (n); wval = (v); } while (0)
#define BR(c) do { if (c) nn = pc + 4 + ((u32)si << 2); } while (0)
    switch (o) {
    case 0: us = ut = 1; switch (fn) {
      case 0: us = 0; W(d, T << sh); break;            case 2: us = 0; W(d, T >> sh); break;
      case 3: us = 0; W(d, (u32)((s32)T >> sh)); break; case 4: W(d, T << (S & 31)); break;
      case 6: W(d, T >> (S & 31)); break;              case 7: W(d, (u32)((s32)T >> (S & 31))); break;
      case 8: ut = 0; nn = S; break;                   case 9: ut = 0; W(d, pc + 8); nn = S; break;
      case 13: die("break", op); break;
      case 16: case 18: us = ut = 0; if (mul_done > cyc) { st_mul += mul_done - cyc; cyc = mul_done; } W(d, fn == 16 ? hi : lo); last_mf = insn; break;
      case 17: hi = S; break; case 19: lo = S; break;
      case 24: case 25: case 26: case 27:
        if (last_mf && insn - last_mf < 3) hazard("mult/div within 2 insns of mfhi/mflo");
        if (mul_done > cyc) { st_mul += mul_done - cyc; cyc = mul_done; }
        if (fn < 26) {
          u32 a = fn == 24 && (s32)S < 0 ? ~S : S; u64 p = fn == 24 ? (u64)((s64)(s32)S * (s32)T) : (u64)S * T;
          mul_done = cyc - 1 + (a < 0x800 ? 6 : a < 0x100000 ? 9 : 13); hi = p >> 32; lo = (u32)p;
        } else {
          mul_done = cyc + 35;
          if (!T) { lo = (fn == 26 && (s32)S < 0) ? 1 : ~0u; hi = S; }
          else if (fn == 27) { lo = S / T; hi = S % T; }
          else if (S == 0x80000000u && T == ~0u) { lo = S; hi = 0; }
          else { lo = (s32)S / (s32)T; hi = (s32)S % (s32)T; }
        } break;
      case 32: case 33: W(d, S + T); break; case 34: case 35: W(d, S - T); break;
      case 36: W(d, S & T); break; case 37: W(d, S | T); break; case 38: W(d, S ^ T); break; case 39: W(d, ~(S | T)); break;
      case 42: W(d, (s32)S < (s32)T); break; case 43: W(d, S < T); break;
      default: die("special", op); } break;
    case 1: us = 1; if (rt & 16) W(31, pc + 8); BR((rt & 1) ? (s32)S >= 0 : (s32)S < 0); break;
    case 3: W(31, pc + 8); /* fall through */
    case 2: nn = ((pc + 4) & 0xf0000000) | (op & 0x3ffffff) << 2; break;
    case 4: us = ut = 1; BR(S == T); break; case 5: us = ut = 1; BR(S != T); break;
    case 6: us = 1; BR((s32)S <= 0); break; case 7: us = 1; BR((s32)S > 0); break;
    case 8: case 9: us = 1; W(rt, S + si); break; case 10: us = 1; W(rt, (s32)S < si); break; case 11: us = 1; W(rt, S < (u32)si); break;
    case 12: us = 1; W(rt, S & im); break; case 13: us = 1; W(rt, S | im); break; case 14: us = 1; W(rt, S ^ im); break;
    case 15: W(rt, im << 16); break;
    case 16: if (rs == 0) { nl = rt; nv = 0; } break; /* COP0: ignored */
    case 18:
      if (op >> 25 & 1) gte_cmd(op);
      else switch (rs) {
        case 0: nl = rt; nv = gte_rd(d); break; case 2: nl = rt; gte_wait(); nv = gc[d]; break;
        case 4: ut = 1; gte_wd(d, T); break;    case 6: ut = 1; gte_wc(d, T); break;
        default: die("cop2", op); } break;
    case 32: us = 1; nl = rt; nv = (u32)(s32)(int8_t)rd(S + si, 1); break;
    case 33: us = 1; nl = rt; nv = (u32)(s32)(s16)rd(S + si, 2); break;
    case 35: us = 1; nl = rt; nv = rd(S + si, 4); break;
    case 36: us = 1; nl = rt; nv = rd(S + si, 1); break;
    case 37: us = 1; nl = rt; nv = rd(S + si, 2); break;
    case 34: case 38: { u32 a = S + si, m = rd(a & ~3u, 4), b = (a & 3) * 8, t = pr == rt ? pv : T; us = 1; nl = rt;
      nv = o == 34 ? (m << (24 - b)) | (b == 24 ? 0 : t & (0xffffffu >> b)) : (m >> b) | (b ? t & (0xffffff00u << (24 - b)) : 0); } break;
    case 40: us = ut = 1; wr(S + si, T, 1); break; case 41: us = ut = 1; wr(S + si, T, 2); break; case 43: us = ut = 1; wr(S + si, T, 4); break;
    case 42: case 46: { u32 a = S + si, b = (a & 3) * 8, p = a & 0x1fffffff, v; us = ut = 1;
      v = *(u32 *)(p < 0x800000 ? ram + (p & 0x1ffffc) : spad + (p & 0x3fc));
      v = o == 42 ? (T >> (24 - b)) | (b == 24 ? 0 : v & (0xffffff00u << b)) : (T << b) | (b ? v & (0xffffffu >> (24 - b)) : 0); wr(a & ~3u, v, 4); } break;
    case 50: us = 1; { u32 v = rd(S + si, 4); gte_wd(rt, v); } break;
    case 58: us = 1; { u32 v = gte_rd(rt); wr(S + si, v, 4); } break;
    default: die("opcode", op); }
    if (pr > 0 && ((us && rs == pr) || (ut && rt == pr)) && o != 34 && o != 38) hazard("load result used in delay slot");
    if (pr > 0 && nl != pr) r[pr] = pv;
    if (wreg) r[wreg] = wval;
    if (nl > 0) { ld_reg = nl; ld_val = nv; }
    r[0] = 0; pc = npc; npc = nn; prof[(cur & 0x1fffff) >> 2] += cyc - t0;
  }
  fflush(stdout);
  if (dump) { if (r[3]) fwrite(ram + (r[2] & 0x1fffff), 1, r[3], dump); fclose(dump); }
  fprintf(stderr, "sim: %.3fM cycles, %.3fM insns; stalls: icache %.2fM ramload %.2fM wqueue %.2fM mult %.2fM gte %.2fM; hazards %llu\n",
          cyc / 1e6, insn / 1e6, st_ic / 1e6, st_ld / 1e6, st_wq / 1e6, st_mul / 1e6, st_gte / 1e6, (unsigned long long)hazn);
  if (syms) profile(syms);
  return hazn ? 3 : 0;
}
