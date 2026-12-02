/*
 * Mula reset code: everything that must happen before C can run.
 *
 * With -bios none, QEMU starts hart 0 in M-mode, jumps to 0x8000_0000 and
 * nothing else has been set up: no stack, .bss holds whatever was in RAM,
 * and no trap vector exists.
 */
#include "mula/csr.h"

    .section .text.init, "ax"
    .globl _start
_start:
    /* Only hart 0 runs the tests; park any others so they can't corrupt
     * the shared stack and data. (virt defaults to one hart anyway.) */
    csrr    t0, mhartid
    bnez    t0, park

    /* gp must be loaded without relaxation: a relaxed `la gp` would
     * itself be rewritten as a gp-relative access to a gp not yet set. */
    .option push
    .option norelax
    la      gp, __global_pointer$
    .option pop

    /* C needs a stack before the first call. */
    la      sp, __stack_top

    /* Install the trap vector before anything can trap, so a fault during
     * startup prints a diagnosis instead of jumping to address 0. */
#ifdef MULA_MTVEC_VECTORED
    /* Ibex implements only vectored mode (low bits 01): a table of jumps,
     * all to the same entry (mula/vectors_ibex.S). */
    la      t0, mula_vectors
    ori     t0, t0, 1
#else
    /* mtvec low bits 00 = direct mode: every trap enters at this address. */
    la      t0, mula_trap_entry
#endif
    csrw    mtvec, t0

    /* Interrupts stay off until a test enables them deliberately. */
    csrw    mie, zero

    /* Clear .bss: C guarantees zero-initialised statics. */
    la      t0, __bss_start
    la      t1, __bss_end
1:  bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b
2:
    /* Copy .data from its load address if it differs from its run
     * address (ROM boot). Under QEMU -kernel they are equal: skipped. */
    la      t0, __data_load
    la      t1, __data_start
    la      t2, __data_end
    beq     t0, t1, 4f
3:  bgeu    t1, t2, 4f
    lw      t3, 0(t0)
    sw      t3, 0(t1)
    addi    t0, t0, 4
    addi    t1, t1, 4
    j       3b
4:
#ifndef MULA_NO_PMP
    /* PMP: with no PMP entries, S/U-mode may access nothing, and M-mode
     * code dropping to S-mode (the MMU tests) would fault on its first
     * fetch. One NAPOT entry with all address bits set covers the whole
     * address space with read/write/execute. (Skipped on Ibex, built
     * without PMP: its PMP CSRs don't exist and writing them is illegal.) */
    li      t0, -1
    csrw    pmpaddr0, t0
    li      t0, (PMP_A_NAPOT | PMP_R | PMP_W | PMP_X)
    csrw    pmpcfg0, t0
#endif

    call    main
    /* main's return value becomes QEMU's exit status. */
    call    mula_exit

park:
    wfi
    j       park
