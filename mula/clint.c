/*
 * CLINT machine timer.
 *
 * mip.MTIP is level-sensitive: it stays set for as long as
 * mtime >= mtimecmp. The interrupt is acknowledged by moving mtimecmp
 * into the future, not by writing mip (MTIP is read-only).
 *
 * Both registers are 64-bit but RV32 can only access 32 bits at a time,
 * which is where the two subtle sequences below come from.
 */
#include "mula/clint.h"
#include "mula/mmio.h"
#include "mula/platform_virt.h"

#define REG(off) (VIRT_CLINT_BASE + (off))

uint64_t clint_mtime(void)
{
    /* mtime keeps counting between our two 32-bit reads. If the low half
     * wraps in between, hi:lo is off by 2^32. Read hi, lo, hi again and
     * retry until both hi reads agree. */
    uint32_t hi, lo;
    do {
        hi = mmio_read32(REG(CLINT_MTIME + 4));
        lo = mmio_read32(REG(CLINT_MTIME));
    } while (hi != mmio_read32(REG(CLINT_MTIME + 4)));
    return ((uint64_t)hi << 32) | lo;
}

void clint_set_mtimecmp(uint64_t when)
{
    /* Writing low then high could briefly form a value in the past (new
     * low + old high) and fire a spurious interrupt. Sequence from the
     * privileged spec: park low at all-ones (the largest possible low half),
     * write high, then write the real low. */
    mmio_write32(REG(CLINT_MTIMECMP0), 0xFFFFFFFFu);
    mmio_write32(REG(CLINT_MTIMECMP0 + 4), (uint32_t)(when >> 32));
    mmio_write32(REG(CLINT_MTIMECMP0), (uint32_t)when);
}

void clint_timer_disarm(void)
{
    clint_set_mtimecmp(UINT64_MAX);
}

uint64_t clint_us_to_ticks(uint32_t us)
{
    return (uint64_t)us * (VIRT_TIMEBASE_HZ / 1000000u);
}

void clint_delay_us(uint32_t us)
{
    uint64_t end = clint_mtime() + clint_us_to_ticks(us);
    while (clint_mtime() < end)
        ;
}
