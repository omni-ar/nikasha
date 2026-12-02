/*
 * CLINT machine-timer interrupt tests.
 *
 * A timer interrupt is taken only when all three hold:
 *   mip.MTIP (mtime >= mtimecmp), mie.MTIE, and mstatus.MIE.
 * Each test removes one condition at a time to show that layer really gates
 * delivery, then restores it and shows the interrupt arrives.
 */
#include <stdbool.h>
#include "pariksha.h"
#include "mula/clint.h"
#include "mula/csr.h"
#include "mula/trap.h"

static volatile uint32_t ticks;
static volatile uint32_t target_ticks;
static volatile uint32_t bad_isr_status;   /* ISR entries where MIE!=0 or MPIE!=1 */
static volatile uint64_t next_deadline;
static uint64_t period;

static void tick_isr(void)
{
    /* On trap entry the hardware copies MIE to MPIE and clears MIE, so a
     * second interrupt can't nest while this one is being handled. */
    uint32_t s = csr_read(mstatus);
    if ((s & MSTATUS_MIE) || !(s & MSTATUS_MPIE))
        bad_isr_status = bad_isr_status + 1;

    ticks = ticks + 1;
    if (ticks >= target_ticks) {
        clint_timer_disarm();        /* acknowledge by moving mtimecmp away */
    } else {
        /* Schedule from the previous deadline, not from "now": interrupt
         * latency then never accumulates into drift. */
        next_deadline += period;
        clint_set_mtimecmp(next_deadline);
    }
}

static void reset_state(uint32_t target)
{
    csr_clear(mstatus, MSTATUS_MIE);
    csr_write(mie, 0);
    clint_timer_disarm();
    ticks = 0;
    target_ticks = target;
    bad_isr_status = 0;
    mula_set_timer_handler(tick_isr);
}

static void all_off(void)
{
    csr_clear(mstatus, MSTATUS_MIE);
    csr_clear(mie, MIE_MTIE);
    clint_timer_disarm();
}

/* Spin until cond or timeout; returns whether cond became true. */
#define WAIT_UNTIL(cond, us) ({                                        \
        uint64_t wu_end_ = clint_mtime() + clint_us_to_ticks(us);       \
        while (!(cond) && clint_mtime() < wu_end_)                      \
            ;                                                           \
        (bool)(cond); })

TEST(timer_mtime_is_monotonic, CAP_TIMER_IRQ)
{
    uint64_t prev = clint_mtime(), first = prev;
    for (unsigned i = 0; i < 2000; i++) {
        uint64_t now = clint_mtime();
        CHECK(now >= prev);   /* the hi/lo/hi read must never go backwards */
        prev = now;
    }
    CHECK(prev > first);
}

TEST(timer_periodic_ticks, CAP_TIMER_IRQ)
{
    reset_state(10);
    period = clint_us_to_ticks(1000);            /* 1 ms at 10 MHz = 10000 ticks */
    uint64_t start = clint_mtime();
    next_deadline = start + period;
    clint_set_mtimecmp(next_deadline);
    csr_set(mie, MIE_MTIE);
    csr_set(mstatus, MSTATUS_MIE);

    bool done = WAIT_UNTIL(ticks >= 10, 2000000);
    uint64_t elapsed = clint_mtime() - start;
    uint32_t status_after = csr_read(mstatus);
    all_off();

    CHECK(done);
    CHECK_EQ(ticks, 10);
    /* Ticks may arrive late (host scheduling) but never early. */
    CHECK(elapsed >= 10 * period);
    CHECK_EQ(bad_isr_status, 0);
    /* mret restored MIE from MPIE after every tick. */
    CHECK(status_after & MSTATUS_MIE);
}

/* mstatus.MIE is the global switch: with it clear, a due timer stays
 * pending in mip but is not taken. Setting MIE delivers it at once. This
 * is the "critical section" pattern: disable, work, re-enable. */
TEST(timer_pending_held_off_by_mstatus_mie, CAP_TIMER_IRQ)
{
    reset_state(1);
    csr_set(mie, MIE_MTIE);
    clint_set_mtimecmp(clint_mtime());           /* due immediately */

    bool pending = WAIT_UNTIL(csr_read(mip) & MIP_MTIP, 100000);
    clint_delay_us(2000);                        /* give it every chance to fire */
    uint32_t ticks_masked = ticks;

    csr_set(mstatus, MSTATUS_MIE);               /* leave the critical section */
    bool taken = WAIT_UNTIL(ticks == 1, 100000);
    all_off();

    CHECK(pending);
    CHECK_EQ(ticks_masked, 0);
    CHECK(taken);
    /* The ISR moved mtimecmp away, which is what clears MTIP. */
    CHECK_EQ(csr_read(mip) & MIP_MTIP, 0);
}

/* mie.MTIE is the per-source switch: global MIE alone is not enough. */
TEST(timer_pending_held_off_by_mie_mtie, CAP_TIMER_IRQ)
{
    reset_state(1);
    csr_set(mstatus, MSTATUS_MIE);
    clint_set_mtimecmp(clint_mtime());

    bool pending = WAIT_UNTIL(csr_read(mip) & MIP_MTIP, 100000);
    clint_delay_us(2000);
    uint32_t ticks_masked = ticks;

    csr_set(mie, MIE_MTIE);
    bool taken = WAIT_UNTIL(ticks == 1, 100000);
    all_off();

    CHECK(pending);
    CHECK_EQ(ticks_masked, 0);
    CHECK(taken);
}

static volatile uint32_t glitch_ticks;

static void glitch_isr(void)
{
    glitch_ticks = glitch_ticks + 1;
    clint_timer_disarm();
}

/* mtimecmp is 64-bit but written as two 32-bit halves, so between the
 * writes it briefly holds a mix of old and new halves. If that mix is in
 * the past, the timer fires early even though both the old and new values
 * are in the future. These two updates are chosen so a naive write order
 * exposes a past value; the guarded sequence in clint_set_mtimecmp must
 * never let an interrupt through. (H = current high half of mtime.)
 *   case 1: (H+1):0  ->  H:soon      high-first exposes H:0 (past)
 *   case 2: H:soon   ->  (H+1):0x10  low-first exposes H:0x10 (past) */
TEST(timer_mtimecmp_update_never_glitches, CAP_TIMER_IRQ)
{
    reset_state(1);
    mula_set_timer_handler(glitch_isr);
    glitch_ticks = 0;

    uint64_t now = clint_mtime();
    uint32_t hi = (uint32_t)(now >> 32);
    uint64_t soon = now + clint_us_to_ticks(1000000);
    if ((uint32_t)(soon >> 32) != hi)
        SKIP("mtime within 1 s of a 32-bit wrap");
    uint64_t next_hi = (uint64_t)(hi + 1u) << 32;

    csr_set(mie, MIE_MTIE);
    csr_set(mstatus, MSTATUS_MIE);
    clint_set_mtimecmp(next_hi);
    clint_set_mtimecmp(soon);
    uint32_t case1 = glitch_ticks;
    clint_set_mtimecmp(next_hi | 0x10u);
    uint32_t case2 = glitch_ticks - case1;
    all_off();

    CHECK_EQ(case1, 0);
    CHECK_EQ(case2, 0);
}

/* wfi wakes when an interrupt is pending AND enabled in mie, even with
 * mstatus.MIE clear; it then continues without taking the trap. This is
 * how an idle loop sleeps without racing the interrupt it waits for. */
TEST(timer_wfi_wakes_with_global_mie_off, CAP_TIMER_IRQ)
{
    reset_state(1);
    csr_set(mie, MIE_MTIE);
    uint64_t deadline = clint_mtime() + clint_us_to_ticks(1000);
    clint_set_mtimecmp(deadline);

    unsigned wakes = 0;
    while (!(csr_read(mip) & MIP_MTIP) && wakes < 1000) {
        __asm__ volatile("wfi");                 /* may wake spuriously: loop */
        wakes++;
    }
    uint64_t now = clint_mtime();
    uint32_t ticks_seen = ticks;
    all_off();

    CHECK(wakes < 1000);
    CHECK(now >= deadline);
    CHECK_EQ(ticks_seen, 0);                     /* woke, but no trap taken */
}
