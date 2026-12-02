/*
 * Trap dispatch in C. trap_entry.S has already saved every register into
 * the frame; whatever we leave in frame->epc and frame->status is where
 * and how execution resumes.
 */
#include <stdbool.h>
#include "mula/csr.h"
#include "mula/mula.h"
#include "mula/trap.h"
#include "mula/board.h"

volatile mula_trap_record_t mula_last_trap;
volatile mula_trap_record_t mula_last_strap;

static volatile bool m_expect_armed;
static mula_irq_handler_t timer_handler;
static mula_irq_handler_t external_handler;

void mula_trap_handler(mula_trap_frame_t *f);
void mula_strap_handler(mula_trap_frame_t *f);

void mula_trap_expect(void)
{
    mula_last_trap.count = 0;
    mula_last_trap.cause = 0;
    mula_last_trap.epc = 0;
    mula_last_trap.tval = 0;
    mula_last_trap.insn_len = 0;
    m_expect_armed = true;
}

void mula_trap_expect_clear(void)
{
    m_expect_armed = false;
}

void mula_strap_reset(void)
{
    mula_last_strap.count = 0;
    mula_last_strap.cause = 0;
    mula_last_strap.epc = 0;
    mula_last_strap.tval = 0;
    mula_last_strap.insn_len = 0;
}

void mula_set_timer_handler(mula_irq_handler_t handler) { timer_handler = handler; }
void mula_set_external_handler(mula_irq_handler_t handler) { external_handler = handler; }

/* RISC-V instruction length from its first halfword: low two bits 11 mean
 * a 32-bit instruction, anything else a 16-bit compressed one. Needed to
 * resume after the faulting instruction, since with the C extension
 * "epc + 4" can land in the middle of the next instruction. */
static uint32_t insn_length(uint32_t epc)
{
    uint16_t first = *(volatile uint16_t *)(uintptr_t)epc;
    return ((first & 0x3u) == 0x3u) ? 4u : 2u;
}

static void record(volatile mula_trap_record_t *r, const mula_trap_frame_t *f, uint32_t len)
{
    r->cause = f->cause;
    r->epc = f->epc;
    r->tval = f->tval;
    r->insn_len = len;
    r->count = r->count + 1;
}

static void __attribute__((noreturn)) fatal(const char *what, const mula_trap_frame_t *f)
{
    /* Polled console only: this must work with interrupts off and the heap,
     * printf and everything else possibly broken. */
    mula_console_puts("\r\nMULA FATAL ");
    mula_console_puts(what);
    mula_console_puts(" cause=");
    mula_put_hex32(f->cause);
    mula_console_puts(" epc=");
    mula_put_hex32(f->epc);
    mula_console_puts(" tval=");
    mula_put_hex32(f->tval);
    mula_console_puts("\r\n");
    mula_exit(3);
}

void mula_trap_handler(mula_trap_frame_t *f)
{
    uint32_t cause = f->cause;

    if (cause & MCAUSE_INTERRUPT) {
        /* Interrupts: epc is the instruction that had not run yet, so
         * resume there unchanged. */
        uint32_t code = cause & ~MCAUSE_INTERRUPT;
        if (code == IRQ_M_TIMER && timer_handler) {
            timer_handler();
            return;
        }
        if (code == IRQ_M_EXT && external_handler) {
            external_handler();
            return;
        }
        fatal("unhandled interrupt", f);
    }

    /* S-mode asking to come back (see mula_run_in_smode): resume in
     * M-mode at mula_smode_return instead of after the ecall. */
    if (cause == EXC_ECALL_S && f->x[17] == (uint32_t)MULA_ECALL_RETURN_TO_M) {
        f->epc = (uint32_t)(uintptr_t)&mula_smode_return;
        f->status = (f->status & ~MSTATUS_MPP_MASK) | MSTATUS_MPP_M;
        return;
    }

    /* Exceptions: epc is the faulting instruction itself. Returning to it
     * unchanged would fault again forever, so skip it. */
    if (m_expect_armed) {
        uint32_t len = insn_length(f->epc);
        record(&mula_last_trap, f, len);
        f->epc += len;
        return;
    }

    fatal("unexpected exception", f);
}

void mula_strap_handler(mula_trap_frame_t *f)
{
    /* Only delegated load/store page faults arrive here; the faulting
     * instruction is readable (code is identity-mapped), so skip it. */
    uint32_t len = insn_length(f->epc);
    record(&mula_last_strap, f, len);
    f->epc += len;
}
