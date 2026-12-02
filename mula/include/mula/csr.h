/*
 * RISC-V control and status registers (privileged spec v1.12) used by Mula.
 * The bit definitions are shared with assembly (start.S, trap_entry.S).
 */
#ifndef MULA_CSR_H
#define MULA_CSR_H

/* ---- mstatus / sstatus ---------------------------------------------------- */
#define MSTATUS_SIE        (1u << 1)    /* S-mode global interrupt enable */
#define MSTATUS_MIE        (1u << 3)    /* M-mode global interrupt enable */
#define MSTATUS_SPIE       (1u << 5)    /* SIE before the last trap into S */
#define MSTATUS_MPIE       (1u << 7)    /* MIE before the last trap into M */
#define MSTATUS_SPP        (1u << 8)    /* privilege before the last trap into S */
#define MSTATUS_MPP_SHIFT  11
#define MSTATUS_MPP_MASK   (3u << MSTATUS_MPP_SHIFT)  /* privilege before trap into M */
#define MSTATUS_MPP_U      (0u << MSTATUS_MPP_SHIFT)
#define MSTATUS_MPP_S      (1u << MSTATUS_MPP_SHIFT)
#define MSTATUS_MPP_M      (3u << MSTATUS_MPP_SHIFT)

/* ---- mie / mip (same bit positions) ---------------------------------------- */
#define MIE_MSIE           (1u << 3)    /* machine software interrupt */
#define MIE_MTIE           (1u << 7)    /* machine timer interrupt */
#define MIE_MEIE           (1u << 11)   /* machine external interrupt (PLIC) */
#define MIP_MTIP           MIE_MTIE
#define MIP_MEIP           MIE_MEIE

/* ---- mcause ---------------------------------------------------------------- */
/* The top bit separates interrupts from exceptions: code 11 means
 * "ecall from M-mode" as an exception but "machine external" as an interrupt. */
#define MCAUSE_INTERRUPT   (1u << 31)
#define IRQ_M_SOFT         3u
#define IRQ_M_TIMER        7u
#define IRQ_M_EXT          11u

#define EXC_INSN_MISALIGNED   0u
#define EXC_INSN_ACCESS       1u
#define EXC_ILLEGAL_INSN      2u
#define EXC_BREAKPOINT        3u
#define EXC_LOAD_MISALIGNED   4u
#define EXC_LOAD_ACCESS       5u
#define EXC_STORE_MISALIGNED  6u    /* also AMO */
#define EXC_STORE_ACCESS      7u
#define EXC_ECALL_U           8u
#define EXC_ECALL_S           9u
#define EXC_ECALL_M           11u
#define EXC_INSN_PAGE_FAULT   12u
#define EXC_LOAD_PAGE_FAULT   13u
#define EXC_STORE_PAGE_FAULT  15u   /* also AMO */

/* ---- satp (Sv32) ----------------------------------------------------------- */
#define SATP_MODE_SV32     (1u << 31)

/* ---- PMP ------------------------------------------------------------------- */
#define PMP_R              0x01u
#define PMP_W              0x02u
#define PMP_X              0x04u
#define PMP_A_NAPOT        0x18u

#ifndef __ASSEMBLER__
#include <stdint.h>

/* The CSR name must be a literal token, hence macros rather than functions.
 * "memory" clobbers stop the compiler moving memory accesses across a CSR
 * access, which matters when the CSR changes what memory accesses mean
 * (satp) or whether an interrupt can fire between them (mstatus). */
#define csr_read(csr) ({                                              \
        uint32_t csr_v_;                                              \
        __asm__ volatile("csrr %0, " #csr : "=r"(csr_v_) :: "memory"); \
        csr_v_; })
#define csr_write(csr, val) \
        __asm__ volatile("csrw " #csr ", %0" :: "rK"((uint32_t)(val)) : "memory")
#define csr_set(csr, bits) \
        __asm__ volatile("csrs " #csr ", %0" :: "rK"((uint32_t)(bits)) : "memory")
#define csr_clear(csr, bits) \
        __asm__ volatile("csrc " #csr ", %0" :: "rK"((uint32_t)(bits)) : "memory")

#endif /* !__ASSEMBLER__ */
#endif
