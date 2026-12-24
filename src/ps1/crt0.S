/* Entry point for the PS-EXE: clear BSS, mask interrupts, enable the GTE, call main. */
    .set noreorder
    .section .text.start,"ax"
    .globl _start
_start:
    la    $8, __bss_start
    la    $9, _end
1:  sw    $0, 0($8)
    addiu $8, $8, 4
    sltu  $1, $8, $9
    bnez  $1, 1b
    nop
    mfc0  $8, $12
    lui   $9, 0x4000            /* CU2: GTE usable */
    or    $8, $8, $9
    ori   $8, $8, 1
    xori  $8, $8, 1             /* interrupts off: nothing may touch GTE/scratchpad mid-kernel */
    mtc0  $8, $12
    nop
    nop
    addiu $sp, $sp, -24
    sw    $ra, 20($sp)
    jal   main
    nop
    lw    $ra, 20($sp)
    addiu $sp, $sp, 24
    jr    $ra
    nop
