/* Register names, GTE access and function macros shared by the assembly kernels. */
    .set noreorder
    .set noat

#define zero $0
#define at $1
#define v0 $2
#define v1 $3
#define a0 $4
#define a1 $5
#define a2 $6
#define a3 $7
#define t0 $8
#define t1 $9
#define t2 $10
#define t3 $11
#define t4 $12
#define t5 $13
#define t6 $14
#define t7 $15
#define s0 $16
#define s1 $17
#define s2 $18
#define s3 $19
#define s4 $20
#define s5 $21
#define s6 $22
#define s7 $23
#define t8 $24
#define t9 $25
#define gp $28
#define sp $29
#define fp $30
#define ra $31

/* GTE data registers */
#define XY0 $0
#define Z0  $1
#define XY1 $2
#define Z1  $3
#define XY2 $4
#define Z2  $5
#define IR1 $9
#define IR2 $10
#define IR3 $11
#define MAC1 $25
#define MAC2 $26
#define MAC3 $27
/* MVMVA, no translation. m: 0 rotation 1 light 2 colour; v: vector 0-2 */
.macro MV m, v, sf
    .word 0x4A406012 | (\sf << 19) | (\m << 17) | (\v << 15)
.endm
.macro CTC rt, ctl                         /* ctc2 with a computed register number */
    .word 0x48C00000 | (\rt << 16) | ((\ctl) << 11)
.endm
.macro DTC rt, reg                         /* mtc2 with a computed register number */
    .word 0x48800000 | (\rt << 16) | ((\reg) << 11)
.endm
.macro LDMAT set, base, off, n=5            /* load matrix `set` from memory */
    lw    t8, \off(\base)
    lw    t9, \off+4(\base)
    CTC   24, (\set*8)
    lw    t8, \off+8(\base)
    CTC   25, (\set*8+1)
  .if \n == 5
    lw    t9, \off+12(\base)
    CTC   24, (\set*8+2)
    lw    t8, \off+16(\base)
    CTC   25, (\set*8+3)
    nop
    CTC   24, (\set*8+4)
  .else
    nop
    CTC   24, (\set*8+2)
  .endif
.endm
.macro SAVE
    addiu sp, sp, -48
    sw    s0, 0(sp)
    sw    s1, 4(sp)
    sw    s2, 8(sp)
    sw    s3, 12(sp)
    sw    s4, 16(sp)
    sw    s5, 20(sp)
    sw    s6, 24(sp)
    sw    s7, 28(sp)
    sw    gp, 32(sp)
    sw    fp, 36(sp)
    sw    ra, 40(sp)
.endm
.macro RESTORE_RET
    lw    s0, 0(sp)
    lw    s1, 4(sp)
    lw    s2, 8(sp)
    lw    s3, 12(sp)
    lw    s4, 16(sp)
    lw    s5, 20(sp)
    lw    s6, 24(sp)
    lw    s7, 28(sp)
    lw    gp, 32(sp)
    lw    fp, 36(sp)
    lw    ra, 40(sp)
    nop
    jr    ra
    addiu sp, sp, 48
.endm
.macro FUNC name
    .section .text.hot.\name,"ax"
    .balign 16
    .globl \name
\name:
.endm
.macro PACK d, lo, hi                       /* d = hi:lo halfwords; clobbers lo's upper half */
    sll   \d, \hi, 16
    andi  \lo, \lo, 0xffff
    or    \d, \d, \lo
.endm
/* Bit readers keep valid bits left-aligned in \c and count them as \n = valid - 17. Only when \n < 0: add 16 bits,
 * big-endian, from the even address \p. Clobbers \u, \t. */
.macro REFILL16 c, n, p, u, t
    lhu   \u, 0(\p)
    addiu \p, \p, 2
    sll   \t, \u, 8
    srl   \u, \u, 8
    or    \u, \u, \t
    andi  \u, \u, 0xffff
    nor   \t, \n, zero
    sllv  \u, \u, \t
    or    \c, \c, \u
    addiu \n, \n, 16
.endm
