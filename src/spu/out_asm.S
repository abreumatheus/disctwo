/* out_asm.S - PCM to SPU voices, see out.h. Same pipeline rules as gmp3_asm.S; tools/sim.c checks them. */
#include "r3000.h"
#include "out_gain.h"

/* Treble correction: 7 symmetric taps, fitted to the inverse of the interpolation at 44.1 kHz (error below 0.07 dB up to
 * 20 kHz), times the overall gain. 16384 = 1.0 */
.equ H0, (15713 * OUT_GAIN + 5000) / 10000
.equ H1, -((3456 * OUT_GAIN + 5000) / 10000)
.equ H2, (745 * OUT_GAIN + 5000) / 10000
.equ H3, -((141 * OUT_GAIN + 5000) / 10000)

    .section .rodata
    .balign 4
fir:                                        /* samples n, n+1, n+2 from the triples before, at and after n */
    .hword H3, H2, H1,   0, H3, H2,   0,  0, H3, 0
    .hword H0, H1, H2,  H1, H0, H1,  H2, H1, H0, 0
    .hword H3,  0,  0,  H2, H3,  0,  H1, H2, H3, 0

/* ------------------------------------------------------------------------------------------
 * void out_convert(const u32 *pcm, u32 *out)
 * 1. Filter each channel into the scratchpad, three samples per step. V0-V2 hold three neighbouring triples and take
 *    turns, so each step loads one. Results carry +0x8888, which makes every nibble digit + 8.
 * 2. Regroup nibbles: four stereo samples (4 words) become one halfword for each of the 8 voices.
 * ------------------------------------------------------------------------------------------ */
#define IN  a0
#define OUT a1
#define DST a2
#define END a3
#define R0  t0
#define R1  t1
#define R2  t2
#define Q0  t3
#define Q1  t4
#define Q2  t5
#define X   t6
#define Y   t7
#define Z   v0
#define T   v1
.macro FIR a, b, c, i                       /* triples in V\a, V\b; the next one is loaded into V\c */
    MV_TR 0, \a
    lhu   X, 12*(\i)+12(IN)
    lh    Y, 12*(\i)+16(IN)
    lh    Z, 12*(\i)+20(IN)
    sll   Y, Y, 16
    or    X, X, Y
    mfc2  R0, MAC1
    mfc2  R1, MAC2
    mfc2  R2, MAC3
    MV    1, \b, 0
    DTC   14, 2*\c                          /* X */
    DTC   2, 2*\c+1                         /* Z */
    mfc2  Q0, MAC1
    mfc2  Q1, MAC2
    mfc2  Q2, MAC3
    MV    2, \c, 0
    addu  R0, R0, Q0
    addu  R1, R1, Q1
    addu  R2, R2, Q2
    mfc2  Q0, MAC1
    mfc2  Q1, MAC2
    mfc2  Q2, MAC3
    addu  R0, R0, Q0
    addu  R1, R1, Q1
    addu  R2, R2, Q2
    sra   R0, R0, 14
    sra   R1, R1, 14
    sra   R2, R2, 14
    or    T, R0, R1
    or    T, T, R2
    srl   T, T, 16
    bnez  T, 7f                             /* out of range: rare */
    nop
8:  sh    R0, 12*(\i)(DST)
    sh    R1, 12*(\i)+4(DST)
    sh    R2, 12*(\i)+8(DST)
    .section .text.out_clamp,"ax"
7:  CLAMP R0
    CLAMP R1
    CLAMP R2
    j     8b
    nop
    .previous
.endm
.macro CLAMP r
    srl   T, \r, 16
    beqz  T, 6f
    nop
    nor   \r, \r, zero                      /* negative -> 0, too large -> 0xffff */
    sra   \r, \r, 31
    andi  \r, \r, 0xffff
6:
.endm
.macro MV_TR m, v                           /* MVMVA with the translation vector: adds the +0x8888 */
    .word 0x4A400012 | (\m << 17) | (\v << 15)
.endm
FUNC out_convert
    la    t0, fir
    LDMAT 0, t0, 0
    LDMAT 1, t0, 20
    LDMAT 2, t0, 40
    li    t1, 0x8888 << 2                   /* the GTE shifts it by the other 12 */
    CTC   9, 5
    CTC   9, 6
    CTC   9, 7
    lui   DST, 0x1f80
    li    t9, 2                             /* channels */
1:  lhu   X, -12(IN)
    lh    Y, -8(IN)
    lh    Z, -4(IN)
    sll   Y, Y, 16
    or    X, X, Y
    mtc2  X, XY0
    mtc2  Z, Z0
    lhu   X, 0(IN)
    lh    Y, 4(IN)
    lh    Z, 8(IN)
    sll   Y, Y, 16
    or    X, X, Y
    mtc2  X, XY1
    mtc2  Z, Z1
    addiu END, DST, 252*4
2:  FIR   0, 1, 2, 0
    FIR   1, 2, 0, 1
    FIR   2, 0, 1, 2
    addiu DST, DST, 36
    bne   DST, END, 2b
    addiu IN, IN, 36
    addiu t9, t9, -1
    addiu DST, DST, 2-252*4
    bnez  t9, 1b
    addiu IN, IN, 2-252*4

    lui   DST, 0x1f80
    addiu END, DST, 252*4
    li    t8, 0x0f0f0f0f
    li    t9, 0x00ff00ff
    li    a0, 0x88888888
3:  li    v1, 7
    sh    zero, 0*576(OUT)                  /* block header: shift 0, filter 0, no loop flags */
    sh    zero, 1*576(OUT)
    sh    zero, 2*576(OUT)
    sh    zero, 3*576(OUT)
    sh    zero, 4*576(OUT)
    sh    zero, 5*576(OUT)
    sh    zero, 6*576(OUT)
    sh    zero, 7*576(OUT)
4:  lw    t0, 0(DST)                        /* samples 0-3 as r:l, nibbles r3 r2 r1 r0 l3 l2 l1 l0 */
    lw    t1, 4(DST)
    lw    t2, 8(DST)
    lw    t3, 12(DST)
.macro SWAP a, b, sh, mask                  /* a's high parts <-> b's low parts */
    srl   t4, \a, \sh
    xor   t4, t4, \b
    and   t4, t4, \mask
    xor   \b, \b, t4
    sll   t4, t4, \sh
    xor   \a, \a, t4
.endm
    SWAP  t0, t1, 4, t8
    SWAP  t2, t3, 4, t8
    SWAP  t0, t2, 8, t9                     /* t0: nibble 0 of all four samples, t2: nibble 2 */
    SWAP  t1, t3, 8, t9                     /* t1: nibble 1, t3: nibble 3 */
    xor   t0, t0, a0                        /* digit + 8 -> two's complement */
    xor   t1, t1, a0
    xor   t2, t2, a0
    xor   t3, t3, a0
    sh    t0, 0*576+2(OUT)
    sh    t1, 1*576+2(OUT)
    sh    t2, 2*576+2(OUT)
    sh    t3, 3*576+2(OUT)
    srl   t0, t0, 16
    srl   t1, t1, 16
    srl   t2, t2, 16
    srl   t3, t3, 16
    sh    t0, 4*576+2(OUT)
    sh    t1, 5*576+2(OUT)
    sh    t2, 6*576+2(OUT)
    sh    t3, 7*576+2(OUT)
    addiu v1, v1, -1
    addiu DST, DST, 16
    bnez  v1, 4b
    addiu OUT, OUT, 2
    bne   DST, END, 3b
    addiu OUT, OUT, 2                       /* next block's header */
    jr    ra
    nop
