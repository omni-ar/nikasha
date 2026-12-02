/*
 * Trap entry and exit.
 *
 * A trap can arrive between any two instructions, so the interrupted code
 * never had a chance to save anything: the entry code must preserve every
 * register it could disturb. We save all 31 so the C handler can read and
 * modify any of them (e.g. a7 for the S-mode return request).
 */
#include "mula/csr.h"
#include "mula/trap.h"

/* Save x1 and x3..x31 into the frame at sp. x2 (sp) is handled apart. */
.macro SAVE_GPRS
    .irp n, 1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    sw      x\n, \n*4(sp)
    .endr
.endm

/* Overwrite every caller-saved register (except a0, which carries the
 * frame pointer) with a recognisable junk value before calling C. If a
 * register were missing from RESTORE_GPRS, the interrupted code would then
 * always see junk, instead of the bug hiding behind a handler that
 * happens not to touch that register. trap_preserves_registers relies on it. */
.macro POISON_CALLER_SAVED
    li      ra, 0xBAD00001
    .irp r, t0,t1,t2,t3,t4,t5,t6,a1,a2,a3,a4,a5,a6,a7
    li      \r, 0xBAD0BAD0
    .endr
.endm

.macro RESTORE_GPRS
    .irp n, 1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    lw      x\n, \n*4(sp)
    .endr
.endm

    .section .text.trap, "ax"

/* ---- M-mode trap vector (mtvec, direct mode) ---------------------------- */
    /* mtvec's low 2 bits select the mode, so the entry must be 4-byte aligned. */
    .align 2
    .globl mula_trap_entry
mula_trap_entry:
    /* The hardware already: saved pc in mepc, wrote mcause/mtval, copied
     * MIE into MPIE and cleared MIE (so we can't be interrupted while the
     * frame is half-built), and recorded the old privilege in MPP. */
    addi    sp, sp, -FRAME_SIZE
    SAVE_GPRS
    addi    t0, sp, FRAME_SIZE
    sw      t0, 2*4(sp)            /* pre-trap sp, for diagnostics */
    csrr    t0, mepc
    sw      t0, FRAME_EPC(sp)
    csrr    t0, mcause
    sw      t0, FRAME_CAUSE(sp)
    csrr    t0, mtval
    sw      t0, FRAME_TVAL(sp)
    csrr    t0, mstatus
    sw      t0, FRAME_STATUS(sp)

    POISON_CALLER_SAVED
    mv      a0, sp
    call    mula_trap_handler

    /* The handler may have moved epc (to skip an instruction) or changed
     * MPP (to return to a different privilege), so write both back. */
    lw      t0, FRAME_EPC(sp)
    csrw    mepc, t0
    lw      t0, FRAME_STATUS(sp)
    csrw    mstatus, t0
    RESTORE_GPRS
    addi    sp, sp, FRAME_SIZE
    /* mret: pc <- mepc, privilege <- MPP, MIE <- MPIE. */
    mret

/* ---- S-mode trap vector (stvec), used only by the MMU tests ------------- */
    .align 2
    .globl mula_strap_entry
mula_strap_entry:
    addi    sp, sp, -FRAME_SIZE
    SAVE_GPRS
    addi    t0, sp, FRAME_SIZE
    sw      t0, 2*4(sp)
    csrr    t0, sepc
    sw      t0, FRAME_EPC(sp)
    csrr    t0, scause
    sw      t0, FRAME_CAUSE(sp)
    csrr    t0, stval
    sw      t0, FRAME_TVAL(sp)
    csrr    t0, sstatus
    sw      t0, FRAME_STATUS(sp)

    POISON_CALLER_SAVED
    mv      a0, sp
    call    mula_strap_handler

    lw      t0, FRAME_EPC(sp)
    csrw    sepc, t0
    lw      t0, FRAME_STATUS(sp)
    csrw    sstatus, t0
    RESTORE_GPRS
    addi    sp, sp, FRAME_SIZE
    sret

/* ---- Running a function in S-mode -------------------------------------- */
/*
 * uint32_t mula_run_in_smode(uint32_t (*fn)(uint32_t), uint32_t arg)
 *
 * Works like setjmp/longjmp across a privilege change: save the M-mode
 * callee-saved state, mret into S-mode, run fn, then ecall back. The M-mode
 * handler sees the ecall-from-S with a7 = MULA_ECALL_RETURN_TO_M and
 * redirects its mret to mula_smode_return (in M-mode), which restores the
 * saved state and returns fn's result as if this were an ordinary call.
 */
    .globl mula_run_in_smode
mula_run_in_smode:
    la      t0, mula_m_ctx
    sw      ra, 0(t0)
    sw      sp, 4(t0)
    sw      s0, 8(t0)
    sw      s1, 12(t0)
    sw      s2, 16(t0)
    sw      s3, 20(t0)
    sw      s4, 24(t0)
    sw      s5, 28(t0)
    sw      s6, 32(t0)
    sw      s7, 36(t0)
    sw      s8, 40(t0)
    sw      s9, 44(t0)
    sw      s10, 48(t0)
    sw      s11, 52(t0)

    /* mret "returns" to wherever mepc points, in the mode MPP names. */
    la      t0, mula_smode_trampoline
    csrw    mepc, t0
    li      t0, MSTATUS_MPP_MASK
    csrc    mstatus, t0
    li      t0, MSTATUS_MPP_S
    csrs    mstatus, t0
    mret                           /* a0 = fn, a1 = arg survive the mret */

mula_smode_trampoline:
    mv      t0, a0
    mv      a0, a1
    jalr    t0                     /* a0 = fn(arg), now in S-mode */
    li      a7, MULA_ECALL_RETURN_TO_M
    ecall                          /* trap to M-mode with the result in a0 */
1:  j       1b                     /* never reached */

    .globl mula_smode_return
mula_smode_return:                 /* back in M-mode, a0 = fn's result */
    la      t0, mula_m_ctx
    lw      ra, 0(t0)
    lw      sp, 4(t0)
    lw      s0, 8(t0)
    lw      s1, 12(t0)
    lw      s2, 16(t0)
    lw      s3, 20(t0)
    lw      s4, 24(t0)
    lw      s5, 28(t0)
    lw      s6, 32(t0)
    lw      s7, 36(t0)
    lw      s8, 40(t0)
    lw      s9, 44(t0)
    lw      s10, 48(t0)
    lw      s11, 52(t0)
    ret

    .section .bss
    .align 2
mula_m_ctx:
    .space  14*4                   /* ra, sp, s0..s11 */
