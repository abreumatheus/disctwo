/* gflac_asm.S - R3000A + GTE kernels for FLAC. Same pipeline rules as gmp3_asm.S; tools/sim.c checks them. */
#include "r3000.h"

/* ------------------------------------------------------------------------------------------
 * int gflac_rice(s32 *dst, int n, int k, struct bits *b, const u8 *end)
 * Codeword: q zeros, a one, k bits; value = zigzag(q<<k | bits). Short prefixes are a branch chain. Taking k+1
 * bits, stop bit included, yields bits + (1<<k), which makes the q = 1 case free.
 * A refill guarantees 17 bits, so the chain may use up to 16: q <= 3 for k <= 12, q <= 1 for k <= 14.
 * ------------------------------------------------------------------------------------------ */
#define DST  a0
#define END  a1
#define K    a2
#define BITS a3
#define C    t0                             /* bits, left-aligned */
#define N    t1                             /* valid bits - 17 */
#define PTR  t2
#define U    t3
#define T    t4
#define SH   t5                             /* 31 - k */
#define K1   t6                             /* 1 << k */
#define K2   t7                             /* 2 << k */
#define KB0  t8                             /* k + 1 */
#define KB1  t9
#define KB2  v0
#define KB3  v1
#define ADJ  s0
#define LIMIT at
.macro EMIT id                              /* undo zigzag, store, refill, next */
    andi  T, U, 1
    srl   U, U, 1
    subu  T, zero, T
    xor   U, U, T
    bgez  N, 8\id\()f
    sw    U, 0(DST)
    REFILL16 C, N, PTR, U, T
8\id: addiu DST, DST, 4
    bne   DST, END, 1b
    srlv  U, C, SH
    b     gflac_rice_done
    move  v0, zero
.endm
.macro RICELOOP deep
    srlv  U, C, SH
1:  bltz  C, 10f
    sll   C, C, 1
    bltz  C, 11f
    srlv  U, C, SH
    sll   C, C, 1
  .if \deep
    bltz  C, 12f
    srlv  U, C, SH
    sll   C, C, 1
    bltz  C, 13f
    srlv  U, C, SH
    sll   C, C, 1
    addiu N, N, -4                          /* q >= 4: one zero at a time */
    bgez  N, 21f
    addu  ADJ, K1, K2
  .else
    addiu N, N, -2
    bgez  N, 21f
    move  ADJ, K1
  .endif
20: REFILL16 C, N, PTR, U, T
    sltu  T, LIMIT, PTR
    bnez  T, gflac_rice_err
    nop
21: bltz  C, 22f
    addiu N, N, -1
    sll   C, C, 1
    bgez  N, 21b
    addu  ADJ, ADJ, K1
    b     20b
    nop
22: srlv  U, C, SH
    sllv  C, C, KB0
    subu  N, N, K
    addu  U, U, ADJ
    EMIT  4
10: sllv  C, C, K                           /* q = 0; C was already shifted by one */
    subu  N, N, KB0
    subu  U, U, K1
    EMIT  0
11: sllv  C, C, KB0
    subu  N, N, KB1
    EMIT  1
  .if \deep
12: sllv  C, C, KB0
    subu  N, N, KB2
    addu  U, U, K1
    EMIT  2
13: sllv  C, C, KB0
    subu  N, N, KB3
    addu  U, U, K2
    EMIT  3
  .endif
.endm
FUNC gflac_rice
    lw    LIMIT, 16(sp)
    addiu sp, sp, -8
    sw    s0, 0(sp)
    lw    PTR, 0(BITS)
    lw    C, 4(BITS)
    lw    N, 8(BITS)
    sll   END, END, 2
    addu  END, END, DST
    li    SH, 31
    subu  SH, SH, K
    li    K1, 1
    sllv  K1, K1, K
    sll   K2, K1, 1
    addiu KB0, K, 1
    addiu KB1, K, 2
    slti  T, K, 13
    beqz  T, gflac_rice_big
    addiu KB2, K, 3
    addiu KB3, K, 4
    RICELOOP 1
    .balign 16
gflac_rice_big:
    RICELOOP 0
gflac_rice_err:
    li    v0, 1
gflac_rice_done:
    sw    PTR, 0(BITS)
    sw    C, 4(BITS)
    sw    N, 8(BITS)
    lw    s0, 0(sp)
    jr    ra
    addiu sp, sp, 8
#undef DST
#undef END
#undef K
#undef BITS
#undef C
#undef N
#undef PTR
#undef U
#undef T
#undef SH
#undef K1
#undef K2
#undef KB0
#undef KB1
#undef KB2
#undef KB3
#undef ADJ
#undef LIMIT

/* ------------------------------------------------------------------------------------------
 * int gflac_lpc(s32 *out, const s32 *res, int groups, int wide)
 * s[n] = res[n] + (sum of c[j] * s[n-j] >> shift), three samples per step, nine per group.
 * History triple k is (s[n-1-3k], s[n-2-3k], s[n-3-3k]). One MVMVA with the matrix of lags
 *   (3k+1 3k+2 3k+3 / 3k+2 3k+3 3k+4 / 3k+3 3k+4 3k+5) adds its share to s[n], s[n+1] and s[n+2] at once.
 * What is left are c1*s[n], c2*s[n] and c1*s[n+1], done on the CPU while the GTE already works on the next step.
 * V0-V2 hold the three newest triples and take turns, so each step loads a single new vector.
 * Lags 10-12 (`wide`) are added once per group for the three steps ahead, whose history is already known.
 * Stops before the first group with a sample outside 16 bits and returns the groups completed.
 * Constants at scratchpad 0x300: m[4][5], c1, c2, shift. 0x360: lag 10-12 sums of steps B, C, next A; groups.
 * ------------------------------------------------------------------------------------------ */
#define OUT a0
#define RES a1
#define CNT a2
#define SH  a3
#define S0  s0
#define S1  s1
#define S2  s2
#define P0  s3
#define P1  s4
#define P2  s5
#define A0  t0
#define A1  t1
#define A2  t2
#define R0  t3
#define R1  t4
#define R2  t5
#define Q0  t6
#define Q1  t7
#define Q2  v0
#define X   v1
#define Y   s6
#define T   s7
#define E   gp
#define K8  fp
#define C1  at
#define C2  ra
.macro STEP n, m, o, off, w=-1              /* newest triple in V\n, then V\m, V\o; the new one replaces V\o */
    MV    0, \n, 0
    lw    R0, \off(RES)
    lw    R1, \off+4(RES)
    lw    R2, \off+8(RES)
    sw    S0, \off-12(OUT)                  /* previous step's samples */
    sw    S1, \off-8(OUT)
    sw    S2, \off-4(OUT)
    mfc2  A0, MAC1
    mfc2  A1, MAC2
    mfc2  A2, MAC3
    MV    1, \n, 0                          /* next step: this triple moves to lags 4-6 */
    addu  A0, A0, P0
  .if \w >= 0
    lw    X, \w(t9)
    lw    Y, \w+4(t9)
    addu  A0, A0, X
    lw    T, \w+8(t9)
    addu  A1, A1, Y
    addu  A2, A2, T
  .endif
    srav  A0, A0, SH
    addu  S0, A0, R0
    mult  S0, C1
    addu  A1, A1, P1
    addu  A2, A2, P2
    mfc2  P0, MAC1
    mfc2  P1, MAC2
    mfc2  P2, MAC3
    MV    2, \m, 0                          /* and the one before to lags 7-9 */
    mflo  X
    addu  A1, A1, X
    srav  A1, A1, SH
    mult  S0, C2
    addu  S1, A1, R1
    sll   Y, S1, 16
    addu  T, S0, K8
    or    E, E, T
    mfc2  Q0, MAC1
    mfc2  Q1, MAC2
    mfc2  Q2, MAC3
    mflo  X
    addu  A2, A2, X
    addu  P0, P0, Q0
    mult  S1, C1
    DTC   16, 2*\o+1                       /* S0 */
    addu  P1, P1, Q1
    addu  P2, P2, Q2
    addu  T, S1, K8
    or    E, E, T
    mflo  X
    addu  A2, A2, X
    srav  A2, A2, SH
    addu  S2, A2, R2
    andi  T, S2, 0xffff
    or    T, T, Y
    DTC   23, 2*\o                         /* T */
    addu  T, S2, K8
    or    E, E, T
.endm
.macro ENDGROUP                             /* E: anything outside 16 bits in this group? */
    srl   T, E, 16
    bnez  T, gflac_lpc_stop                 /* the caller redoes this group */
    nop
    addiu CNT, CNT, -1
    addiu OUT, OUT, 36
    addiu RES, RES, 36
    bnez  CNT, 1b
    move  E, zero
    b     gflac_lpc_done
    nop
.endm
FUNC gflac_lpc
    SAVE
    lui   t7, 0x1f80
    addiu t7, t7, 0x300
    LDMAT 0, t7, 0
    LDMAT 1, t7, 20
    LDMAT 2, t7, 40
    move  fp, a3                            /* wide */
    lw    C1, 80(t7)
    lw    C2, 84(t7)
    lw    SH, 88(t7)
    sw    a2, 0x84(t7)
    li    t6, 0xffff
.macro HIST v, off                          /* triple at out[off/4 .. off/4+2] -> V\v */
    lw    t0, \off+8(OUT)
    lw    t1, \off+4(OUT)
    lw    t2, \off(OUT)
    and   t0, t0, t6
    sll   t1, t1, 16
    or    t0, t0, t1
    DTC   8, 2*\v
    DTC   10, 2*\v+1
.endm
    beqz  fp, 2f
    move  P0, zero
    LDMAT 2, t7, 60                         /* lags 10-12 of the very first step */
    HIST  0, -48
    nop
    nop
    MV    2, 0, 0
    nop
    mfc2  P0, MAC1
    mfc2  P1, MAC2
    mfc2  P2, MAC3
    LDMAT 2, t7, 40
    b     3f
    nop
2:  move  P1, zero
    move  P2, zero
3:  HIST  0, -12
    HIST  1, -24
    HIST  2, -36
    lw    S0, -12(OUT)
    lw    S1, -8(OUT)
    MV    1, 1, 0
    lw    S2, -4(OUT)
    move  E, zero
    mfc2  t0, MAC1
    mfc2  t1, MAC2
    mfc2  t2, MAC3
    MV    2, 2, 0
    addu  P0, P0, t0
    addu  P1, P1, t1
    addu  P2, P2, t2
    mfc2  t0, MAC1
    mfc2  t1, MAC2
    mfc2  t2, MAC3
    addu  P0, P0, t0
    addu  P1, P1, t1
    addu  P2, P2, t2
    bnez  fp, gflac_lpc_wide
    li    K8, 0x8000
    b     1f
    nop
    .balign 16
1:  STEP  0, 1, 2, 0
    STEP  2, 0, 1, 12
    STEP  1, 2, 0, 24
    ENDGROUP

gflac_lpc_wide:
    sw    zero, 0x78(t7)                    /* first step's lag 10-12 sums are already in P */
    sw    zero, 0x7c(t7)
    sw    zero, 0x80(t7)
    move  t9, t7
1:  lw    A0, 60(t9)                        /* matrix of lags 10-12 replaces that of lags 7-9 for a moment */
    lw    A1, 64(t9)
    ctc2  A0, $16
    lw    A2, 68(t9)
    ctc2  A1, $17
    lw    t8, 76(t9)
    ctc2  A2, $18
    ctc2  A2, $19
    ctc2  t8, $20
    lw    X, 0x78(t9)
    lw    Y, 0x7c(t9)
    MV    2, 2, 0                           /* for step B */
    lw    T, 0x80(t9)
    addu  P0, P0, X
    addu  P1, P1, Y
    addu  P2, P2, T
    lw    R0, 40(t9)
    lw    R1, 44(t9)
    mfc2  A0, MAC1
    mfc2  A1, MAC2
    mfc2  A2, MAC3
    MV    2, 1, 0                           /* for step C */
    lw    R2, 48(t9)
    lw    t8, 56(t9)
    sw    A0, 0x60(t9)
    sw    A1, 0x64(t9)
    sw    A2, 0x68(t9)
    mfc2  A0, MAC1
    mfc2  A1, MAC2
    mfc2  A2, MAC3
    MV    2, 0, 0                           /* for step A of the next group */
    sw    A0, 0x6c(t9)
    sw    A1, 0x70(t9)
    sw    A2, 0x74(t9)
    mfc2  A0, MAC1
    mfc2  A1, MAC2
    mfc2  A2, MAC3
    ctc2  R0, $16
    ctc2  R1, $17
    ctc2  R2, $18
    ctc2  R2, $19
    ctc2  t8, $20
    sw    A0, 0x78(t9)
    sw    A1, 0x7c(t9)
    sw    A2, 0x80(t9)
    STEP  0, 1, 2, 0
    STEP  2, 0, 1, 12, 0x60
    STEP  1, 2, 0, 24, 0x6c
    ENDGROUP
gflac_lpc_done:
    sw    S0, -12(OUT)
    sw    S1, -8(OUT)
    sw    S2, -4(OUT)
gflac_lpc_stop:                             /* here S0-S2 belong to the rejected group: do not store */
    lui   t0, 0x1f80
    lw    t0, 0x384(t0)
    nop
    subu  v0, t0, CNT
    RESTORE_RET

/* void gflac_out(const s32 *a, const s32 *b, u32 *pcm, int n, int mode): undo stereo decorrelation, interleave.
 * mode 0: left/right (or mono twice), 1: left/side, 2: side/right, 3: mid/side. Two samples per turn. */
.macro JOIN mode, a, b
  .if \mode == 1
    subu  \b, \a, \b
  .elseif \mode == 2
    addu  \a, \a, \b
  .elseif \mode == 3
    addiu t8, \b, 1
    sra   t8, t8, 1
    addu  \a, \a, t8                        /* left = mid + ceil(side / 2) */
    subu  \b, \a, \b
  .endif
    PACK  t9, \a, \b
.endm
.macro OUTLOOP mode
1:  lw    t0, 0(a0)
    lw    t1, 0(a1)
    lw    t2, 4(a0)
    lw    t3, 4(a1)
    JOIN  \mode, t0, t1
    sw    t9, 0(a2)
    JOIN  \mode, t2, t3
    sw    t9, 4(a2)
    addiu a3, a3, -2
    addiu a0, a0, 8
    addiu a1, a1, 8
    bgtz  a3, 1b
    addiu a2, a2, 8
    jr    ra
    nop
.endm
FUNC gflac_out
    lw    t0, 16(sp)
    li    t1, 1
    beq   t0, t1, 11f
    li    t1, 2
    beq   t0, t1, 12f
    nop
    bnez  t0, 13f
    nop
    OUTLOOP 0
11: OUTLOOP 1
12: OUTLOOP 2
13: OUTLOOP 3
