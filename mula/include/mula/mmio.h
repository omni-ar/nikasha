/*
 * MMIO access layer.
 *
 * Device registers are not memory: a read can pop a FIFO, a write can start
 * an operation. `volatile` forces the compiler to perform every access, in
 * program order, at exactly the width written. Without it the compiler may
 * cache a status register in a CPU register and spin forever, merge two
 * writes into one, or drop a write whose value is "never read".
 *
 * All device access in Mula goes through these helpers, so the one place
 * that defines how hardware is touched is this file.
 */
#ifndef MULA_MMIO_H
#define MULA_MMIO_H

#include <stdint.h>

static inline uint8_t mmio_read8(uintptr_t addr)
{
    return *(volatile uint8_t *)addr;
}

static inline void mmio_write8(uintptr_t addr, uint8_t value)
{
    *(volatile uint8_t *)addr = value;
}

static inline uint32_t mmio_read32(uintptr_t addr)
{
    return *(volatile uint32_t *)addr;
}

static inline void mmio_write32(uintptr_t addr, uint32_t value)
{
    *(volatile uint32_t *)addr = value;
}

/*
 * Read-modify-write. NOT atomic: if an interrupt handler writes the same
 * register between our read and our write, its update is lost. Callers that
 * share a register with an ISR must disable interrupts around this, or use
 * a register with separate set/clear addresses when the hardware has one.
 */
static inline void mmio_rmw32(uintptr_t addr, uint32_t clear_mask, uint32_t set_mask)
{
    uint32_t v = mmio_read32(addr);
    v = (v & ~clear_mask) | set_mask;
    mmio_write32(addr, v);
}

#endif
