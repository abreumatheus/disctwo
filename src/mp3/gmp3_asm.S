/* gmp3_asm.S - hand-written R3000A + GTE kernels for MP3 synthesis.
 *
 * Why the GTE: MVMVA does a 3x3 matrix * vector (nine 16-bit MACs) in 8 cycles, while the CPU's
 * `mult` needs 9-13 cycles for ONE. Each stage below is phrased as "same small matrix, many
 * vectors", so matrices are loaded rarely and only vectors stream through.
 *
 * Rules every kernel relies on (tools/sim.c checks them):
 *   - a loaded register is not used by the next instruction
 *   - 2 instructions between loading a GTE register and the command that reads it
 *   - vectors rotate through V0/V1/V2 so a running command's inputs are never overwritten
 *   - 2 instructions between mfhi and the next mult
 *   - interrupts are off, or the handler saves GTE + scratchpad state
 */
#include "gmp3_tab.inc"
#include "r3000.h"

/* ------------------------------------------------------------------------------------------
 * u32 gmp3_huff(s32 *out, const struct seg *segs, struct bits *b, const u32 *pow43)
 * Decode Huffman pairs and dequantise in one pass: out = sign * x^(4/3) * gain. Returns OR of
 * magnitudes. The second coefficient's multiply overlaps the next codeword's table lookup.
 * ------------------------------------------------------------------------------------------ */
#define OUT a0
#define SEG a1
#define BITS a2
#define POW a3
#define CACHE t0
#define N t1
#define PTR t2
#define TAB t3
#define SH1 t4
#define GM t5
#define GS t6
#define END t7
#define MASK v0
#define CW v1
#define X s0
#define Y s1
#define S s2
#define V s3
#define T s4
#define LEN s5
#define LIN s6
#define K60 s7
#define SPAD t8
#define U t9
.macro READLIN dst                          /* 15 + linbits -> address of pow43 entry */
    bgez  N, 7f
    li    U, 32
    REFILL16 CACHE, N, PTR, U, T
    li    U, 32
7:  subu  U, U, LIN
    srlv  \dst, CACHE, U
    sllv  CACHE, CACHE, LIN
    subu  N, N, LIN
    addiu \dst, \dst, 15
    sll   \dst, \dst, 2
.endm
.macro HUFFLOOP lin
1:  beqz  LEN, 20f                          /* second-level table */
    andi  X, CW, 0x3c
2:  sllv  CACHE, CACHE, LEN
    subu  N, N, LEN
    beqz  X, 10f
    srl   Y, CW, 4
  .if \lin
    beq   X, K60, 30f
  .endif
    addu  X, X, SPAD
3:  lw    U, 0(X)
    sra   S, CACHE, 31
    mult  U, GM
    sll   CACHE, CACHE, 1
    addiu N, N, -1
    andi  Y, Y, 0x3c
    addu  T, Y, SPAD
    lw    U, 0(T)
    mfhi  V
    sllv  V, V, GS
    or    MASK, MASK, V
    xor   V, V, S
    subu  V, V, S
    beqz  Y, 11f
    sw    V, 0(OUT)
4:
  .if \lin
    beq   Y, K60, 31f
  .endif
5:  sra   S, CACHE, 31
    mult  U, GM
    sll   CACHE, CACHE, 1
    addiu N, N, -1
    bgez  N, 6f
    addiu OUT, OUT, 8
    REFILL16 CACHE, N, PTR, U, T
6:  srlv  T, CACHE, SH1
    sll   T, T, 1
    addu  T, T, TAB
    mfhi  V
    lhu   CW, 0(T)
    sllv  V, V, GS
    or    MASK, MASK, V
    xor   V, V, S
    subu  V, V, S
    sw    V, -4(OUT)
    bne   OUT, END, 1b
    srl   LEN, CW, 10
    b     gmp3_huff_seg
    nop
10: andi  Y, Y, 0x3c                        /* x == 0 */
    addu  T, Y, SPAD
    lw    U, 0(T)
    bnez  Y, 4b
    sw    zero, 0(OUT)
11: sw    zero, 4(OUT)                      /* y == 0 */
    bgez  N, 12f
    addiu OUT, OUT, 8
    REFILL16 CACHE, N, PTR, U, T
12: srlv  T, CACHE, SH1
    sll   T, T, 1
    addu  T, T, TAB
    lhu   CW, 0(T)
    nop
    bne   OUT, END, 1b
    srl   LEN, CW, 10
    b     gmp3_huff_seg
    nop
20: li    LEN, 32                           /* long code: CW is the number of a second-level table */
    subu  LEN, LEN, SH1                     /* = bits of the first level */
    sllv  CACHE, CACHE, LEN
    subu  N, N, LEN
    bgez  N, 21f
    lw    X, 24-28(SEG)                     /* sh2 = 32 - bits of the second level */
    REFILL16 CACHE, N, PTR, U, T
21: li    T, 1
    sllv  T, T, LEN
    subu  U, zero, X
    sllv  CW, CW, U
    addu  CW, CW, T
    srlv  T, CACHE, X
    addu  T, T, CW
    sll   T, T, 1
    addu  T, T, TAB
    lhu   CW, 0(T)
    nop
    srl   LEN, CW, 10
    b     2b
    andi  X, CW, 0x3c
  .if \lin
30: READLIN X
    b     3b
    addu  X, X, POW
31: READLIN T
    addu  T, T, POW
    lw    U, 0(T)
    b     5b
    nop
  .endif
.endm

FUNC gmp3_huff
    SAVE
    lw    PTR, 0(BITS)
    lw    CACHE, 4(BITS)
    lw    N, 8(BITS)
    move  MASK, zero
    lui   SPAD, 0x1f80
    li    K60, 60
gmp3_huff_seg:
    lw    T, 0(SEG)
    lw    TAB, 4(SEG)
    beqz  T, 90f
    sll   T, T, 3
    addu  END, OUT, T
    beqz  TAB, 80f
    lw    SH1, 8(SEG)
    lw    LIN, 12(SEG)
    lw    GM, 16(SEG)
    lw    GS, 20(SEG)
    bgez  N, 1f
    addiu SEG, SEG, 28
    REFILL16 CACHE, N, PTR, U, T
1:  srlv  T, CACHE, SH1
    sll   T, T, 1
    addu  T, T, TAB
    lhu   CW, 0(T)
    bnez  LIN, gmp3_huff_lin
    srl   LEN, CW, 10
    HUFFLOOP 0
gmp3_huff_lin:
    HUFFLOOP 1
80: addiu OUT, OUT, 8                       /* table 0: zeros */
    sw    zero, -8(OUT)
    bne   OUT, END, 80b
    sw    zero, -4(OUT)
    b     gmp3_huff_seg
    addiu SEG, SEG, 28
90: sw    PTR, 0(BITS)
    sw    CACHE, 4(BITS)
    sw    N, 8(BITS)
    RESTORE_RET
#undef OUT
#undef SEG
#undef BITS
#undef POW
#undef CACHE
#undef N
#undef PTR
#undef TAB
#undef SH1
#undef GM
#undef GS
#undef END
#undef MASK
#undef CW
#undef X
#undef Y
#undef S
#undef V
#undef T
#undef LEN
#undef LIN
#undef K60
#undef SPAD
#undef U

/* The spectrum used from here on lives XT bytes after the Huffman buffer: one 16-bit value per word, whose
 * upper half permanently holds 1. Loaded as a GTE vector that gives (value, 1, ...), and the matrices use
 * the 1 to add half an LSB, so the GTE's truncating shift becomes proper rounding. Hence `sh` everywhere. */
#define XT (2*612*4)
/* void gmp3_ms(s32 *m, s32 *s, int n, int shift): L=(M+S)>>shift, R=(M-S)>>shift, rounded (1/sqrt2 is in the gain) */
FUNC gmp3_ms
    li    t9, 1
    sllv  t9, t9, a3
    srl   t9, t9, 1
    sll   a2, a2, 2
    addu  a2, a2, a0
1:  lw    t0, 0(a0)
    lw    t1, 0(a1)
    addu  t0, t0, t9
    addu  t2, t0, t1
    subu  t3, t0, t1
    srav  t2, t2, a3
    srav  t3, t3, a3
    sh    t2, XT(a0)
    addiu a0, a0, 4
    sh    t3, XT(a1)
    bne   a0, a2, 1b
    addiu a1, a1, 4
    jr    ra
    nop

/* void gmp3_shift(s32 *x, int n, int shift): rounded arithmetic shift; n even */
FUNC gmp3_shift
    li    t9, 1
    sllv  t9, t9, a2
    srl   t9, t9, 1
    sll   a1, a1, 2
    addu  a1, a1, a0
1:  lw    t0, 0(a0)
    lw    t1, 4(a0)
    addu  t0, t0, t9
    addu  t1, t1, t9
    srav  t0, t0, a2
    srav  t1, t1, a2
    addiu a0, a0, 8
    sh    t0, XT-8(a0)
    bne   a0, a1, 1b
    sh    t1, XT-4(a0)
    jr    ra
    nop

/* void gmp3_halve(u32 *xt, int n): halve the tagged spectrum, rounded; n even */
FUNC gmp3_halve
    sll   a1, a1, 2
    addu  a1, a1, a0
1:  lh    t0, 0(a0)
    lh    t1, 4(a0)
    addiu t0, t0, 1
    addiu t1, t1, 1
    sra   t0, t0, 1
    sra   t1, t1, 1
    addiu a0, a0, 8
    sh    t0, -8(a0)
    bne   a0, a1, 1b
    sh    t1, -4(a0)
    jr    ra
    nop

/* ------------------------------------------------------------------------------------------
 * Plane rotations over every subband: used by alias reduction and by the DCT-IV pre-twiddle.
 * Each pass handles up to three (a,b) coefficient pairs, one matrix each, stepping one subband
 * (72 bytes) per iteration. a0 = first subband, a1 = iterations, a2 = matrices.
 * ------------------------------------------------------------------------------------------ */
.macro ROT3 A0, B0, A1, B1, A2_, B2_, mats
    LDMAT 0, a2, \mats
    LDMAT 1, a2, \mats+20
    LDMAT 2, a2, \mats+40
    move  t0, a0
    move  t1, a1
    lwc2  XY0, \A0(t0)
    lwc2  Z0, \B0(t0)
    lwc2  XY1, \A1(t0)
    lwc2  Z1, \B1(t0)
1:  MV    0, 0, 1
    lwc2  XY2, \A2_(t0)
    lwc2  Z2, \B2_(t0)
    addiu t1, t1, -1
    mfc2  t2, IR1
    mfc2  t3, IR2
    sh    t2, \A0(t0)
    sh    t3, \B0(t0)
    MV    1, 1, 1
    lwc2  XY0, \A0+72(t0)
    lwc2  Z0, \B0+72(t0)
    addiu t0, t0, 72
    mfc2  t2, IR1
    mfc2  t3, IR2
    sh    t2, \A1-72(t0)
    sh    t3, \B1-72(t0)
    MV    2, 2, 1
    lwc2  XY1, \A1(t0)
    lwc2  Z1, \B1(t0)
    mfc2  t2, IR1
    mfc2  t3, IR2
    sh    t2, \A2_-72(t0)
    bnez  t1, 1b
    sh    t3, \B2_-72(t0)
.endm
.macro ROT2 A0, B0, A1, B1, mats
    LDMAT 0, a2, \mats
    LDMAT 1, a2, \mats+20
    move  t0, a0
    move  t1, a1
    lwc2  XY0, \A0(t0)
    lwc2  Z0, \B0(t0)
    addiu t1, t1, -1
    nop
1:  MV    0, 0, 1
    lwc2  XY1, \A1(t0)
    lwc2  Z1, \B1(t0)
    addiu t0, t0, 72
    mfc2  t2, IR1
    mfc2  t3, IR2
    sh    t2, \A0-72(t0)
    sh    t3, \B0-72(t0)
    MV    1, 1, 1
    lwc2  XY0, \A0(t0)
    lwc2  Z0, \B0(t0)
    addiu t1, t1, -1
    mfc2  t2, IR1
    mfc2  t3, IR2
    sh    t2, \A1-72(t0)
    bgez  t1, 1b
    sh    t3, \B1-72(t0)
.endm
/* void gmp3_alias(u32 *xt, int boundaries, const u32 *mats) */
FUNC gmp3_alias
    ROT3  17*4,18*4, 16*4,19*4, 15*4,20*4, 0
    ROT3  14*4,21*4, 13*4,22*4, 12*4,23*4, 60
    ROT2  11*4,24*4, 10*4,25*4, 120
    jr    ra
    nop
/* void gmp3_twiddle(u32 *xt, int subbands, const u32 *mats): (x[2n], x[17-2n]) *= exp(-i pi(4n+1)/72) */
FUNC gmp3_twiddle
    ROT3  0*4,17*4, 2*4,15*4, 4*4,13*4, 0
    ROT3  6*4,11*4, 8*4,9*4, 10*4,7*4, 60
    ROT3  12*4,5*4, 14*4,3*4, 16*4,1*4, 120
    jr    ra
    nop

/* ------------------------------------------------------------------------------------------
 * u32 gmp3_dft9(const u32 *xt, u32 *z, int subbands, const u32 *mats)
 * 9-point complex DFT per subband. Bins come in conjugate-like pairs, so two 3x3 matrices (cos and
 * sin of 2*pi*nk/9 for n,k in {1,2,4}) cover the hard part; n = 3 and k = 0,3,6 are adds plus sqrt(3)/2.
 * Sums carry 12 fraction bits and are rounded once. Writes 9 packed (im<<16|re) words per subband.
 * Returns nonzero if anything overflowed 16 bits.
 * ------------------------------------------------------------------------------------------ */
.macro CHK r                                /* collect values outside s16 */
    addu  t9, \r, gp
    or    ra, ra, t9
.endm
.macro BIN k, re, im                        /* round, check, store one bin */
    sra   \re, \re, 12
    sra   \im, \im, 12
    CHK   \re
    CHK   \im
    PACK  t8, \re, \im
    sw    t8, (\k)*4(a1)
.endm
.macro BINPAIR k, Ar, Ai, Ur, Ui            /* Z[k] = T - iU, Z[9-k] = T + iU, T = P + A */
    addu  \Ar, \Ar, t0
    addu  \Ai, \Ai, t5
    addu  s0, \Ar, \Ui
    subu  v1, \Ai, \Ur
    subu  \Ar, \Ar, \Ui
    addu  \Ai, \Ai, \Ur
    BIN   \k, s0, v1
    BIN   9-\k, \Ar, \Ai
.endm
FUNC gmp3_dft9
    SAVE
    LDMAT 0, a3, 0
    LDMAT 1, a3, 20
    li    gp, 0x8000
    li    fp, 3547                          /* sqrt(3)/2 in Q12 */
    move  ra, zero
1:  lh    t0, 2*4(a0)                       /* re1 */
    lh    t1, 16*4(a0)                      /* re8 */
    lh    t2, 4*4(a0)                       /* re2 */
    lh    t3, 14*4(a0)                      /* re7 */
    addu  s0, t0, t1
    subu  s1, t0, t1                        /* s1r,d1r */
    lh    t4, 8*4(a0)                       /* re4 */
    lh    t5, 10*4(a0)                      /* re5 */
    addu  s2, t2, t3
    subu  s3, t2, t3                        /* s2r,d2r */
    addu  s4, t4, t5
    subu  s5, t4, t5                        /* s4r,d4r */
    CHK   s0
    CHK   s1
    CHK   s2
    CHK   s3
    CHK   s4
    CHK   s5
    addu  t6, s0, s2
    addu  t6, t6, s4                        /* sum of real sums */
    PACK  t8, s0, s2
    mtc2  t8, XY0                           /* V0 = sums, real */
    mtc2  s4, Z0
    lh    t0, 15*4(a0)                      /* im1 = x[17-2] */
    lh    t1, 1*4(a0)                       /* im8 */
    MV    0, 0, 0
    lh    t2, 13*4(a0)                      /* im2 */
    lh    t3, 3*4(a0)                       /* im7 */
    move  s0, t6
    lh    t4, 9*4(a0)                       /* im4 */
    lh    t5, 7*4(a0)                       /* im5 */
    mfc2  s2, MAC1                          /* A1r */
    mfc2  s4, MAC2                          /* A2r */
    mfc2  v0, MAC3                          /* A4r */
    addu  s6, t0, t1
    subu  s7, t0, t1                        /* s1i,d1i */
    addu  t6, t2, t3
    subu  t7, t2, t3                        /* s2i,d2i */
    addu  t0, t4, t5
    subu  t1, t4, t5                        /* s4i,d4i */
    CHK   s6
    CHK   s7
    CHK   t6
    CHK   t7
    CHK   t0
    CHK   t1
    addu  v1, s6, t6
    addu  v1, v1, t0                        /* sum of imaginary sums */
    PACK  t8, s6, t6
    mtc2  t8, XY1
    mtc2  t0, Z1
    subu  t2, s1, s3
    addu  t2, t2, s5                        /* e_r = d1r-d2r+d4r */
    MV    0, 1, 0                           /* cos * imaginary sums */
    mult  t2, fp
    PACK  t8, s1, s3
    mtc2  t8, XY2                           /* V2 = differences, real */
    mtc2  s5, Z2
    subu  t3, s7, t7
    addu  t3, t3, t1                        /* e_i */
    mfc2  s1, MAC1                          /* A1i */
    mfc2  s3, MAC2                          /* A2i */
    mfc2  s5, MAC3                          /* A4i */
    MV    1, 2, 0                           /* sin * real differences */
    mflo  t2                                /* h_r = .866 e_r */
    lh    t4, 6*4(a0)                       /* re3 */
    lh    t5, 12*4(a0)                      /* re6 */
    mult  t3, fp
    PACK  t8, s7, t7
    mtc2  t8, XY0                           /* V0 = differences, imaginary */
    mtc2  t1, Z0
    mfc2  s6, MAC1                          /* B1r */
    mfc2  s7, MAC2                          /* B2r */
    mfc2  t6, MAC3                          /* B4r */
    MV    1, 0, 0                           /* sin * imaginary differences */
    mflo  t3                                /* h_i */
    subu  t7, t4, t5                        /* d3r */
    addu  t4, t4, t5                        /* s3r */
    mult  t7, fp
    lh    t0, 0*4(a0)                       /* re0 */
    lh    t1, 11*4(a0)                      /* im3 */
    lh    t5, 5*4(a0)                       /* im6 */
    addiu a2, a2, -1
    mflo  t7                                /* g_r = .866 d3r */
    addu  s6, s6, t7                        /* U1r */
    subu  s7, s7, t7                        /* U2r */
    addu  t6, t6, t7                        /* U4r */
    subu  t7, t1, t5                        /* d3i */
    mult  t7, fp
    addu  t1, t1, t5                        /* s3i */
    lh    t5, 17*4(a0)                      /* im0 */
    /* bins 0, 3, 6; from here on sums carry 12 fraction bits plus the rounding half */
    addu  t9, t0, t4                        /* r0+s3r */
    addu  t8, t9, s0                        /* Z0r */
    sll   t9, t9, 12
    sll   s0, s0, 11
    subu  s0, t9, s0
    addiu s0, s0, 2048                      /* T3r */
    sll   t0, t0, 12
    sll   t4, t4, 11
    subu  t0, t0, t4
    addiu t0, t0, 2048                      /* P_r = r0 - s3r/2 */
    move  t4, t8
    addu  t9, t5, t1                        /* i0+s3i */
    addu  t8, t9, v1                        /* Z0i */
    sll   t9, t9, 12
    sll   v1, v1, 11
    subu  v1, t9, v1
    addiu v1, v1, 2048                      /* T3i */
    sll   t5, t5, 12
    sll   t1, t1, 11
    subu  t5, t5, t1
    addiu t5, t5, 2048                      /* P_i */
    CHK   t4
    CHK   t8
    PACK  t9, t4, t8
    sw    t9, 0(a1)
    addu  t4, s0, t3                        /* Z3 = T3 - i h */
    subu  t1, v1, t2
    BIN   3, t4, t1
    subu  t4, s0, t3                        /* Z6 = T3 + i h */
    addu  t1, v1, t2
    BIN   6, t4, t1
    mflo  t7                                /* g_i */
    mfc2  t1, MAC1                          /* B1i */
    mfc2  t2, MAC2                          /* B2i */
    mfc2  t3, MAC3                          /* B4i */
    addu  t1, t1, t7                        /* U1i */
    subu  t2, t2, t7                        /* U2i */
    addu  t3, t3, t7                        /* U4i */
    BINPAIR 1, s2, s1, s6, t1
    BINPAIR 2, s4, s3, s7, t2
    BINPAIR 4, v0, s5, t6, t3
    addiu a0, a0, 72
    bnez  a2, 1b
    addiu a1, a1, 36
    srl   v0, ra, 16
    RESTORE_RET

/* ------------------------------------------------------------------------------------------
 * void gmp3_window(const u32 *z, s32 *prev, s32 *y, int subband_pairs, const u32 *mats)
 * Post-twiddle + window + overlap-add + frequency inversion, all as one 3x3 matrix per output index:
 *   (y[i], y[17-i], new prev[i]) = M_i * (Re Z[k], Im Z[k], old prev[i])
 * Odd subbands use a second matrix with the frequency-inversion signs folded in.
 * y is [18][32] with 12 extra fraction bits, prev is [32][9] (rounded), z is [32][9].
 * ------------------------------------------------------------------------------------------ */
.macro WINROW i, k
    LDMAT 0, v0, \i*40
    LDMAT 1, v0, \i*40+20
    addiu t0, a0, \k*4
    addiu t1, a1, \i*4
    addiu t2, a2, \i*128
    addiu t3, a2, (17-\i)*128
    move  t4, a3
    lwc2  XY0, 0(t0)
    lwc2  Z0, 0(t1)
    nop
    nop
1:  MV    0, 0, 0
    lwc2  XY1, 36(t0)
    lwc2  Z1, 36(t1)
    addiu t4, t4, -1
    mfc2  t5, MAC3
    swc2  MAC1, 0(t2)
    swc2  MAC2, 0(t3)
    addiu t0, t0, 72
    MV    1, 1, 0
    addiu t5, t5, 2048
    sra   t5, t5, 12
    sw    t5, 0(t1)
    lwc2  XY0, 0(t0)
    lwc2  Z0, 72(t1)
    mfc2  t5, MAC3
    addiu t2, t2, 8
    swc2  MAC1, -4(t2)
    swc2  MAC2, 4(t3)
    addiu t5, t5, 2048
    sra   t5, t5, 12
    addiu t3, t3, 8
    sw    t5, 36(t1)
    bnez  t4, 1b
    addiu t1, t1, 72
.endm
FUNC gmp3_window
    lw    v0, 16(sp)
    nop
    WINROW 0, KIDX_0
    WINROW 1, KIDX_1
    WINROW 2, KIDX_2
    WINROW 3, KIDX_3
    WINROW 4, KIDX_4
    WINROW 5, KIDX_5
    WINROW 6, KIDX_6
    WINROW 7, KIDX_7
    WINROW 8, KIDX_8
    jr    ra
    nop

/* ------------------------------------------------------------------------------------------
 * Short blocks: three 6-point DCT-IVs per subband, then window + overlap.
 * ------------------------------------------------------------------------------------------ */
/* void gmp3_narrow(const u32 *xt, s16 *dst, int n): tagged words -> packed halfwords, n even */
FUNC gmp3_narrow
1:  lh    t0, 0(a0)
    lh    t1, 4(a0)
    addiu a2, a2, -2
    sh    t0, 0(a1)
    addiu a0, a0, 8
    sh    t1, 2(a1)
    bnez  a2, 1b
    addiu a1, a1, 4
    jr    ra
    nop

/* u32 gmp3_short6(const s16 *h, u32 *z, s32 *np, int subbands, const u32 *mats)
 * U[j] = sum x[k] cos(pi/24 (2j+1)(2k+1)) as four 3x3 blocks. h is [3 windows][192 lines].
 * z[sb] = U0[0..5],U1[3..5];  np[sb] = U1[0..2],U2[0..5]. Returns nonzero top half on overflow. */
.macro PASSU w, dst, off
    addiu t0, a0, \w*384
    addiu t1, \dst, \off*4
    move  t2, a3
    lwc2  XY0, 0(t0)
    lwc2  Z0, 8(t0)                         /* lines 0,1,4 */
    nop
    nop
1:  MV    0, 0, 0
    lwc2  XY1, 4(t0)                        /* lines 2,3,5 */
    lh    t3, 10(t0)
    addiu t0, t0, 12
    mtc2  t3, Z1
    mfc2  t4, MAC1
    mfc2  t5, MAC2
    mfc2  t6, MAC3
    MV    1, 1, 0
    lwc2  XY0, 0(t0)
    lwc2  Z0, 8(t0)
    addiu t2, t2, -1
    mfc2  t3, MAC1
    mfc2  t7, MAC2
    mfc2  t8, MAC3
    addu  t4, t4, t3
    addiu t4, t4, 2048
    sra   t4, t4, 12
    addu  t5, t5, t7
    addiu t5, t5, 2048
    sra   t5, t5, 12
    addu  t6, t6, t8
    addiu t6, t6, 2048
    sra   t6, t6, 12
    addu  t3, t4, v1
    or    v0, v0, t3
    addu  t3, t5, v1
    or    v0, v0, t3
    addu  t3, t6, v1
    or    v0, v0, t3
    sw    t4, 0(t1)
    sw    t5, 4(t1)
    sw    t6, 8(t1)
    bnez  t2, 1b
    addiu t1, t1, 36
.endm
FUNC gmp3_short6
    lw    t7, 16(sp)
    li    v1, 0x8000
    move  v0, zero
    LDMAT 0, t7, 0
    LDMAT 1, t7, 20
    PASSU 0, a1, 0
    lw    t7, 16(sp)
    nop
    LDMAT 0, t7, 40
    LDMAT 1, t7, 60
    PASSU 0, a1, 3
    PASSU 1, a1, 6
    lw    t7, 16(sp)                        /* values that go to the overlap: scaled by 1/sqrt(2) */
    nop
    LDMAT 0, t7, 80
    LDMAT 1, t7, 100
    PASSU 1, a2, 0
    PASSU 2, a2, 3
    lw    t7, 16(sp)
    nop
    LDMAT 0, t7, 120
    LDMAT 1, t7, 140
    PASSU 2, a2, 6
    jr    ra
    nop

/* void gmp3_ola(const s32 *u, const s32 *v, s32 *y1, s32 *y2, int subband_pairs, const u32 *mats, int add)
 * (y1,y2) =/+= M * (u,v) per subband; u,v step 9 words, y steps 1 word. mats: even, odd subbands. */
FUNC gmp3_ola
    lw    v0, 20(sp)
    lw    t0, 16(sp)
    lw    t1, 24(sp)
    LDMAT 0, v0, 0
    LDMAT 1, v0, 20
    lwc2  XY0, 0(a0)
    lwc2  Z0, 0(a1)
    bnez  t1, 2f
    addiu t0, t0, -1
1:  MV    0, 0, 0
    lwc2  XY1, 36(a0)
    lwc2  Z1, 36(a1)
    addiu a0, a0, 72
    swc2  MAC1, 0(a2)
    swc2  MAC2, 0(a3)
    MV    1, 1, 0
    lwc2  XY0, 0(a0)
    lwc2  Z0, 72(a1)
    addiu a1, a1, 72
    swc2  MAC1, 4(a2)
    swc2  MAC2, 4(a3)
    addiu a2, a2, 8
    addiu a3, a3, 8
    bnez  t0, 1b
    addiu t0, t0, -1
    jr    ra
    nop
2:  MV    0, 0, 0
    lw    t2, 0(a2)
    lw    t3, 0(a3)
    lwc2  XY1, 36(a0)
    lwc2  Z1, 36(a1)
    mfc2  t4, MAC1
    mfc2  t5, MAC2
    addu  t2, t2, t4
    addu  t3, t3, t5
    MV    1, 1, 0
    sw    t2, 0(a2)
    sw    t3, 0(a3)
    lw    t2, 4(a2)
    lw    t3, 4(a3)
    addiu a0, a0, 72
    addiu a1, a1, 72
    lwc2  XY0, 0(a0)
    lwc2  Z0, 0(a1)
    mfc2  t4, MAC1
    mfc2  t5, MAC2
    addu  t2, t2, t4
    addu  t3, t3, t5
    sw    t2, 4(a2)
    sw    t3, 4(a3)
    addiu a2, a2, 8
    addiu a3, a3, 8
    bnez  t0, 2b
    addiu t0, t0, -1
    jr    ra
    nop

/* ------------------------------------------------------------------------------------------
 * u32 gmp3_dct32(const s32 *y, u8 *w, int shift)
 * 32-point DCT-II on the CPU (it needs ~20-bit precision, more than the GTE has).
 * Factors come from scratchpad 0x40; working array is scratchpad 0xA0..0x11F. Each multiply
 * runs behind the adds and loads of its neighbours. Output C[m] is stored as halfwords into the synthesis history:
 *   row m-16, low half, this slot (m >= 16);  row 16-m, high half, next slot (m <= 16).
 * Returns nonzero in the top half if any output overflowed 16 bits.
 * ------------------------------------------------------------------------------------------ */
#define WROW 132                            /* bytes per history row: 33 words */
/* Radix-4 split into four 8-point sequences. DPREP forms stage i's sums and differences; DSTAGE i runs
 * its four multiplies while loading stage i+1. mfhi waits by itself, and small operands finish early. */
.macro DPREP i
    subu  t4, t0, t3
    addu  t0, t0, t3                        /* b0 */
    subu  t5, t1, t2
    addu  t1, t1, t2                        /* b1 */
    addu  t2, t0, t1
    subu  t6, t0, t1
    sw    t2, 0xA0+(\i)*4(gp)               /* E0 */
.endm
.macro DLOAD1 i
    lw    t0, (\i)*4(a0)
    lw    t1, (15-(\i))*4(a0)
    sra   t0, t0, 8
.endm
.macro DLOAD2 i
    lw    t2, (16+\i)*4(a0)
    lw    t3, (31-(\i))*4(a0)
    sra   t2, t2, 8
.endm
.macro DSTAGE i
    mult  t4, v0
    lw    a3, 0x48+\i*12(gp)
  .if \i < 7
    DLOAD1 \i+1
  .endif
    mfhi  t7
    sll   t7, t7, E32A_\i                   /* b3 */
    sra   t1, t1, 8
    mult  t5, v1
  .if \i < 7
    DLOAD2 \i+1
  .endif
    mfhi  t8
    sll   t8, t8, E32B_\i                   /* b2 */
    addu  t9, t7, t8
    mult  t6, a3
    sw    t9, 0xE0+\i*4(gp)                 /* O0 */
    subu  t9, t7, t8
  .if \i < 7
    sra   t3, t3, 8
    lw    v0, 0x40+(\i+1)*12(gp)
    lw    v1, 0x44+(\i+1)*12(gp)
  .endif
    mfhi  t7
    sll   t7, t7, E16_\i
    sw    t7, 0xC0+\i*4(gp)                 /* E1 */
    mult  t9, a3
  .if \i < 7
    DPREP \i+1
  .else
    LDFAC
  .endif
    mfhi  t7
    sll   t7, t7, E16_\i
    sw    t7, 0x100+\i*4(gp)                /* O1 */
.endm
.macro OUT m, r                             /* store C[m] (clobbers r) */
    srav  \r, \r, a2
    addu  t9, \r, v1
    or    v0, v0, t9
  .if \m >= 16
    sh    \r, ((\m)-16)*WROW(a1)
  .endif
  .if \m <= 16
    sh    \r, (16-(\m))*WROW+6(a1)
  .endif
.endm
.macro LDFAC                                /* factors of the 8-point stage, loaded under the last multiply */
    lui   s0, F8_0 >> 16
    ori   s0, s0, F8_0 & 0xffff
    lui   s1, F8_1 >> 16
    ori   s1, s1, F8_1 & 0xffff
    lui   s2, F8_2 >> 16
    ori   s2, s2, F8_2 & 0xffff
    lui   s3, F8_3 >> 16
    ori   s3, s3, F8_3 & 0xffff
    lui   s4, F4_0 >> 16
    ori   s4, s4, F4_0 & 0xffff
    lui   s5, F4_1 >> 16
    ori   s5, s5, F4_1 & 0xffff
    lui   s6, F2_0 >> 16
    ori   s6, s6, F2_0 & 0xffff
.endm
FUNC gmp3_dct32
    SAVE
    lui   gp, 0x1f80
    lw    v0, 0x40(gp)
    DLOAD1 0
    DLOAD2 0
    lw    v1, 0x44(gp)
    sra   t1, t1, 8
    sra   t3, t3, 8
    DPREP 0
    DSTAGE 0
    DSTAGE 1
    DSTAGE 2
    DSTAGE 3
    DSTAGE 4
    DSTAGE 5
    DSTAGE 6
    DSTAGE 7
    addiu a3, gp, 0xA0
    addiu ra, gp, 0x120
1:  /* 8-point DCT-II in place */
    lw    t0, 0(a3)
    lw    t7, 28(a3)
    lw    t1, 4(a3)
    lw    t6, 24(a3)
    subu  t8, t0, t7
    mult  t8, s0
    addu  t0, t0, t7                        /* p0 */
    lw    t2, 8(a3)
    lw    t5, 20(a3)
    subu  t9, t1, t6
    addu  t1, t1, t6                        /* p1 */
    lw    t3, 12(a3)
    mfhi  t7
    lw    t4, 16(a3)
    sll   t7, t7, E8_0                      /* q0 */
    mult  t9, s1
    subu  t8, t2, t5
    addu  t2, t2, t5                        /* p2 */
    subu  t9, t3, t4
    addu  t3, t3, t4                        /* p3 */
    addu  v0, t0, t3                        /* r0 */
    subu  t0, t0, t3
    mfhi  t6
    sll   t6, t6, E8_1                      /* q1 */
    addu  v1, t1, t2                        /* r1 */
    mult  t8, s2
    subu  t1, t1, t2
    addu  t2, v0, v1                        /* X0 */
    subu  v0, v0, v1
    sw    t2, 0(a3)
    mfhi  t5
    sll   t5, t5, E8_2                      /* q2 */
    subu  t8, t6, t5
    mult  t9, s3
    addu  t6, t6, t5                        /* u1 */
    mfhi  t4
    sll   t4, t4, E8_3                      /* q3 */
    subu  t9, t7, t4
    mult  v0, s6                            /* X4 */
    addu  t7, t7, t4                        /* u0 */
    addu  t2, t7, t6                        /* Q0 */
    subu  t7, t7, t6
    mfhi  v0
    sll   v0, v0, E2_0
    sw    v0, 16(a3)
    mult  t0, s4                            /* r2 */
    mfhi  t0
    sll   t0, t0, E4_0
    nop
    mult  t1, s5                            /* r3 */
    mfhi  t1
    sll   t1, t1, E4_1
    subu  t3, t0, t1
    mult  t3, s6                            /* t3 */
    addu  t0, t0, t1                        /* t2 */
    mfhi  t3
    sll   t3, t3, E2_0
    addu  t0, t0, t3
    mult  t9, s4                            /* u2 */
    sw    t3, 24(a3)                        /* X6 */
    sw    t0, 8(a3)                         /* X2 */
    mfhi  t9
    sll   t9, t9, E4_0
    nop
    mult  t8, s5                            /* u3 */
    mfhi  t8
    sll   t8, t8, E4_1
    subu  t5, t9, t8
    mult  t7, s6                            /* Q2 */
    addu  t9, t9, t8                        /* v2 */
    mfhi  t7
    sll   t7, t7, E2_0
    nop
    mult  t5, s6                            /* v3 = Q3 */
    addiu a3, a3, 32
    mfhi  t5
    sll   t5, t5, E2_0
    addu  t9, t9, t5                        /* Q1 */
    addu  t2, t2, t9                        /* X1 */
    addu  t9, t9, t7                        /* X3 */
    addu  t7, t7, t5                        /* X5 */
    sw    t2, 4-32(a3)
    sw    t9, 12-32(a3)
    sw    t7, 20-32(a3)
    bne   a3, ra, 1b
    sw    t5, 28-32(a3)
    /* recombine: E0,E1 -> even outputs; O0,O1 -> D, odd outputs = D[m]+D[m+1] */
    li    v1, 0x8000
    move  v0, zero
.macro FIN m
    lw    t0, 0xA0+\m*4(gp)                 /* E0[m] = C[4m] */
  .if \m == 0
    lw    t1, 0xC0(gp)
    lw    t3, 0x100(gp)
    lw    t5, 0xE0(gp)
  .endif
  .if \m < 7
    lw    t2, 0xC4+\m*4(gp)
    lw    t4, 0x104+\m*4(gp)
    lw    t6, 0xE4+\m*4(gp)
    addu  t1, t1, t2                        /* C[4m+2] */
    addu  t3, t3, t4                        /* D[2m+1] */
  .endif
    addu  t5, t5, t3                        /* C[4m+1] */
  .if \m < 7
    addu  t3, t3, t6                        /* C[4m+3] */
  .endif
    OUT   4*\m, t0
    OUT   4*\m+1, t5
    OUT   4*\m+2, t1
    OUT   4*\m+3, t3
  .if \m < 7
    move  t1, t2
    move  t3, t4
    move  t5, t6
  .endif
.endm
    FIN 0
    FIN 1
    FIN 2
    FIN 3
    FIN 4
    FIN 5
    FIN 6
    FIN 7
    RESTORE_RET

/* ------------------------------------------------------------------------------------------
 * void gmp3_poly(u32 *wl, u32 *wr, const u32 *coef, s16 *out1, s16 *out2)
 * 16-tap synthesis window for output samples j and 32-j of all 18 time slots, both channels.
 * wl == wr: mono, computed once and stored twice.
 * The row's history is copied to scratchpad once; six matrices (three per pass) cover the 16 taps.
 * Each history word holds A(age 2x) low and B(age 2x+1) high.
 * ------------------------------------------------------------------------------------------ */
#define PW 0x120                            /* scratch: left words(32) + left highs(22), then right */
#define PHD 128                             /* highs follow words */
#define PCH 216                             /* channel stride */
#define PPS 0x2E0                           /* partial sums: 18 * 2 channels * 2; PASS1 scribbles on the 16 bytes before */
.macro HCOPY src, dst                       /* RAM -> scratch, split highs, slide history by 18 */
    move  t0, \src
    addiu t1, gp, \dst
    addiu t2, t0, 72
1:  lw    t3, 0(t0)
    lw    t4, 4(t0)
    addiu t0, t0, 8
    srl   t5, t3, 16
    sw    t3, 0(t1)
    sw    t5, PHD(t1)
    srl   t5, t4, 16
    sw    t4, 4(t1)
    sw    t5, PHD+4(t1)
    bne   t0, t2, 1b
    addiu t1, t1, 8
    addiu t2, t0, 16
1:  lw    t3, 0(t0)
    lw    t4, 4(t0)
    addiu t0, t0, 8
    srl   t5, t3, 16
    sw    t3, 0(t1)
    sw    t5, PHD(t1)
    srl   t5, t4, 16
    sw    t4, 4(t1)
    sw    t5, PHD+4(t1)
    sw    t3, -80(t0)
    sw    t4, -76(t0)
    bne   t0, t2, 1b
    addiu t1, t1, 8
    addiu t2, t0, 40
1:  lw    t3, 0(t0)
    lw    t4, 4(t0)
    addiu t0, t0, 8
    sw    t3, 0(t1)
    sw    t4, 4(t1)
    addiu t1, t1, 8
    sw    t3, -80(t0)
    bne   t0, t2, 1b
    sw    t4, -76(t0)
    lw    t3, 0(t0)
    nop
    sw    t3, -72(t0)
.endm
.macro PASS1 src, off                       /* taps x = 0,1,2 plus A5, B5, A6 */
    addiu t0, gp, \src+56
    addiu t1, gp, PPS+\off
    li    t2, 17
    lwc2  XY0, 0(t0)
    lwc2  Z0, -40(t0)
    lwc2  XY1, -8(t0)
    lwc2  Z1, PHD-40(t0)
1:  MV    0, 0, 0                           /* meanwhile finish and store the previous slot */
    addu  t3, t3, t5
    addu  t4, t4, t6
    lwc2  XY2, -16(t0)
    lwc2  Z2, -48(t0)
    addiu t0, t0, 4
    sw    t3, -16(t1)
    mfc2  t3, MAC1
    sw    t4, -12(t1)
    mfc2  t4, MAC2
    MV    1, 1, 0
    addu  t3, t3, t7
    addu  t4, t4, t8
    lwc2  XY0, 0(t0)
    lwc2  Z0, -40(t0)
    addiu t1, t1, 16
    addiu t2, t2, -1
    mfc2  t5, MAC1
    mfc2  t6, MAC2
    MV    2, 2, 0
    addu  t3, t3, t5
    addu  t4, t4, t6
    lwc2  XY1, -8(t0)
    lwc2  Z1, PHD-40(t0)
    mfc2  t5, MAC1
    bgez  t2, 1b
    mfc2  t6, MAC2
    addu  t3, t3, t5
    addu  t4, t4, t6
    sw    t3, -16(t1)
    sw    t4, -12(t1)
.endm
.macro CLIPSTORE r, tmp, off, ptr, id, mono=0      /* r >>= 14, clamp only when needed */
    sra   \r, \r, 14
    addu  \tmp, \r, t9
    srl   \tmp, \tmp, 16
    bnez  \tmp, 8\id\()f
    sh    \r, \off(\ptr)
9\id:
.if \mono
    sh    \r, \off+2(\ptr)
.endif
.endm
.macro CLIPFIX r, off, ptr, id
8\id: sra \r, \r, 31
    xori  \r, \r, 0x7fff
    b     9\id\()b
    sh    \r, \off(\ptr)
.endm
.macro PASS2 src, off, ch, mono=0                   /* B6 with x=3, A7 with x=4, B7 */
    addiu t0, gp, \src+56
    addiu t1, gp, PPS+\off
    li    t2, 17
    move  t7, a3
    move  t8, v0
    lwc2  XY0, -24(t0)
    lwc2  Z0, PHD-48(t0)
    lwc2  XY1, -32(t0)
    lwc2  Z1, -56(t0)
1:  MV    0, 0, 0
    lw    t3, 0(t1)
    lw    t4, 4(t1)
    addiu t1, t1, 16
    lwc2  Z2, PHD-56(t0)
    addiu t0, t0, 4
    nop
    mfc2  t5, MAC1
    mfc2  t6, MAC2
    MV    1, 1, 0
    addu  t3, t3, t5
    addu  t4, t4, t6
    lwc2  XY0, -24(t0)
    lwc2  Z0, PHD-48(t0)
    addiu t7, t7, 128
    addiu t8, t8, 128
    mfc2  t5, MAC1
    mfc2  t6, MAC2
    MV    2, 2, 0
    addu  t3, t3, t5
    addu  t4, t4, t6
    lwc2  XY1, -32(t0)
    lwc2  Z1, -56(t0)
    nop
    nop
    mfc2  t5, MAC1
    mfc2  t6, MAC2
    addu  t3, t3, t5
    addu  t4, t4, t6
    CLIPSTORE t3, t5, \ch*2-128, t7, 1, \mono
    CLIPSTORE t4, t6, \ch*2-128, t8, 2, \mono
    bnez  t2, 1b
    addiu t2, t2, -1
    b     3f
    nop
    CLIPFIX t3, \ch*2-128, t7, 1
    CLIPFIX t4, \ch*2-128, t8, 2
3:
.endm
FUNC gmp3_poly
    addiu sp, sp, -8
    sw    gp, 0(sp)
    lw    v0, 24(sp)
    lui   gp, 0x1f80
    HCOPY a0, PW
    beq   a0, a1, 4f
    nop
    HCOPY a1, PW+PCH
4:
    LDMAT 0, a2, 0, 3
    LDMAT 1, a2, 12, 3
    LDMAT 2, a2, 24, 3
    lw    t7, 72(a2)                        /* rounding terms */
    lw    t8, 76(a2)
    PASS1 PW, 0
    beq   a0, a1, 4f
    nop
    PASS1 PW+PCH, 8
4:
    LDMAT 0, a2, 36, 3
    LDMAT 1, a2, 48, 3
    LDMAT 2, a2, 60, 3
    li    t9, 0x8000
    mtc2  zero, XY2
    beq   a0, a1, 4f
    nop
    PASS2 PW, 0, 0
    PASS2 PW+PCH, 8, 1
    b     5f
    nop
4:  PASS2 PW, 0, 0, 1
5:
    lw    gp, 0(sp)
    jr    ra
    addiu sp, sp, 8
