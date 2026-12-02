/*
 * Trap handling: M-mode for everything, S-mode only for delegated page
 * faults during the MMU tests.
 */
#ifndef MULA_TRAP_H
#define MULA_TRAP_H

/* Trap frame layout, shared with trap_entry.S. Word i (i = 1..31) holds
 * register x_i at the moment of the trap (slot 2 holds the pre-trap sp),
 * followed by the trap CSRs. 144 bytes keeps sp 16-byte aligned. */
#define FRAME_EPC     128
#define FRAME_CAUSE   132
#define FRAME_TVAL    136
#define FRAME_STATUS  140
#define FRAME_SIZE    144

/* a7 value that tells the M-mode handler "S-mode is done, resume M". */
#define MULA_ECALL_RETURN_TO_M 0x4D554C41   /* "MULA" */

#ifndef __ASSEMBLER__
#include <stdint.h>

typedef struct {
    uint32_t x[32];      /* x[0] unused, x[2] = sp before the trap */
    uint32_t epc;        /* where the trap happened; written back on return */
    uint32_t cause;
    uint32_t tval;       /* faulting address or instruction bits */
    uint32_t status;     /* mstatus/sstatus; written back on return */
} mula_trap_frame_t;

_Static_assert(sizeof(mula_trap_frame_t) == FRAME_SIZE, "frame layout must match trap_entry.S");

/* What the last expected exception looked like. */
typedef struct {
    uint32_t count;      /* exceptions recorded since mula_trap_expect() */
    uint32_t cause;
    uint32_t epc;
    uint32_t tval;
    uint32_t insn_len;   /* bytes skipped to resume (2 = compressed) */
} mula_trap_record_t;

extern volatile mula_trap_record_t mula_last_trap;   /* M-mode exceptions */
extern volatile mula_trap_record_t mula_last_strap;  /* S-mode exceptions */

/* Arm: from now on, synchronous exceptions in M-mode are recorded and the
 * faulting instruction is skipped instead of being fatal. Resets the record. */
void mula_trap_expect(void);
/* Disarm: exceptions are fatal again. */
void mula_trap_expect_clear(void);
/* Reset the S-mode record (S-mode exceptions are always recorded). */
void mula_strap_reset(void);

typedef void (*mula_irq_handler_t)(void);
void mula_set_timer_handler(mula_irq_handler_t handler);
void mula_set_external_handler(mula_irq_handler_t handler);

/* Run fn(arg) in S-mode and return its result in M-mode. Paging is whatever
 * satp says; page faults must be delegated (medeleg) to reach S-mode. */
uint32_t mula_run_in_smode(uint32_t (*fn)(uint32_t), uint32_t arg);

/* Entry points referenced from C (defined in trap_entry.S). */
void mula_trap_entry(void);
void mula_strap_entry(void);
void mula_smode_return(void);

#endif /* !__ASSEMBLER__ */
#endif
