/*
 * Helpers for the directed DMA tests. Only Setu and the register map are
 * used, so the same tests build for every platform. No libc: these also
 * compile into the bare-metal image (where CAP_DMA is missing and the
 * tests report SKIP).
 */
#ifndef DMA_UTIL_H
#define DMA_UTIL_H

#include <stdbool.h>
#include <stdint.h>
#include "pariksha.h"
#include "setu.h"
#include "vahini_regs.h"

/* Memory layout, as offsets into the platform's DMA memory window. */
#define REGION_A    0x00000u   /* source data */
#define REGION_B    0x04000u   /* destination */
#define REGION_C    0x08000u   /* second destination */
#define REGION_D    0x0C000u   /* descriptors (16-byte aligned) */

#define GUARD       0xDEADBEEFu       /* fills memory a transfer must not touch */
#define POLL_LIMIT  2000000u          /* STATUS polls before declaring a hang */
#define IRQ_TICKS   10000000u         /* platform ticks to wait for an interrupt */

static inline uint32_t mem_at(uint32_t offset) { return setu_mem_base() + offset; }
static inline uint32_t dma_reg(uint32_t off) { return setu_read32(setu_dma_base() + off); }
static inline void dma_set(uint32_t off, uint32_t v) { setu_write32(setu_dma_base() + off, v); }

/* Deterministic, non-repeating data so a misplaced word can't look right. */
static inline uint32_t pattern(uint32_t seed, uint32_t i)
{
    uint32_t x = seed ^ (i * 0x9E3779B9u);
    x ^= x >> 13;
    x *= 0x5BD1E995u;
    x ^= x >> 15;
    return x;
}

static inline uint32_t mem_word(uint32_t addr)
{
    uint32_t w;
    setu_mem_read(addr, &w, 4);
    return w;
}

static inline void mem_put(uint32_t addr, uint32_t w) { setu_mem_write(addr, &w, 4); }

static inline void mem_fill_pattern(uint32_t addr, uint32_t nbytes, uint32_t seed)
{
    for (uint32_t i = 0; i < nbytes / 4; i++)
        mem_put(addr + 4 * i, pattern(seed, i));
}

static inline void mem_fill_value(uint32_t addr, uint32_t nbytes, uint32_t value)
{
    for (uint32_t i = 0; i < nbytes / 4; i++)
        mem_put(addr + 4 * i, value);
}

/* Words in [addr, addr+nbytes) that differ from pattern(seed, first..). */
static inline uint32_t mismatches_vs_pattern(uint32_t addr, uint32_t nbytes,
                                             uint32_t seed, uint32_t first)
{
    uint32_t bad = 0;
    for (uint32_t i = 0; i < nbytes / 4; i++)
        bad += mem_word(addr + 4 * i) != pattern(seed, first + i);
    return bad;
}

static inline uint32_t mismatches_vs_value(uint32_t addr, uint32_t nbytes, uint32_t value)
{
    uint32_t bad = 0;
    for (uint32_t i = 0; i < nbytes / 4; i++)
        bad += mem_word(addr + 4 * i) != value;
    return bad;
}

static inline bool dma_wait_idle(void)
{
    for (uint32_t i = 0; i < POLL_LIMIT; i++)
        if (!(dma_reg(VAHINI_STATUS) & VAHINI_ST_BUSY))
            return true;
    return false;
}

static inline void dma_start_single(uint32_t src, uint32_t dst, uint32_t len, uint32_t ctrl)
{
    dma_set(VAHINI_SRC, src);
    dma_set(VAHINI_DST, dst);
    dma_set(VAHINI_LEN, len);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | ctrl);
}

static inline void desc_write(uint32_t addr, uint32_t src, uint32_t dst, uint32_t len,
                              uint32_t next_and_flags)
{
    mem_put(addr + 0, src);
    mem_put(addr + 4, dst);
    mem_put(addr + 8, len);
    mem_put(addr + 12, next_and_flags);
}

#endif
