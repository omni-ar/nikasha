/* Directed DMA tests: descriptor chains (spec section 3, C8). */
#include "dma_util.h"

/* Three descriptors; only the last asks for an interrupt. The interrupt
 * must arrive exactly once, at the end: when it does, the engine is idle
 * and every byte of all three segments has been copied. */
TEST(dma_chain_3_descriptors_irq_only_on_last, CAP_DMA)
{
    uint32_t a = mem_at(REGION_A), b = mem_at(REGION_B), c = mem_at(REGION_C);
    uint32_t d = mem_at(REGION_D);
    setu_dma_reset();
    mem_fill_pattern(a, 512, 0xC4A1);
    mem_fill_value(b, 0x400, GUARD);
    mem_fill_value(c, 0x100, GUARD);
    /* seg0: a[0..64)    -> b[0..64)
     * seg1: a[64..192)  -> b[0x100..0x180)
     * seg2: a[192..224) -> c[0..32)          LAST | IRQ_ON_COMPLETE */
    desc_write(d + 0x00, a, b, 64, d + 0x10);
    desc_write(d + 0x10, a + 64, b + 0x100, 128, d + 0x20);
    desc_write(d + 0x20, a + 192, c, 32, VAHINI_DESC_LAST | VAHINI_DESC_IRQ);

    dma_set(VAHINI_DESC_PTR, d);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_MODE | VAHINI_CTRL_IRQ_EN);
    CHECK(setu_wait_irq(IRQ_TICKS));

    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK_EQ(st & VAHINI_ST_BUSY, 0);          /* the IRQ did not fire early */
    CHECK_EQ(st, VAHINI_ST_DONE);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 64 + 128 + 32);   /* cumulative (C8) */
    CHECK_EQ(mismatches_vs_pattern(b, 64, 0xC4A1, 0), 0);
    CHECK_EQ(mismatches_vs_pattern(b + 0x100, 128, 0xC4A1, 16), 0);
    CHECK_EQ(mismatches_vs_pattern(c, 32, 0xC4A1, 48), 0);
    CHECK_EQ(mismatches_vs_value(b + 64, 0x100 - 64, GUARD), 0);   /* gap untouched */
    CHECK_EQ(mem_word(c + 32), GUARD);

    /* W1C DONE drops the level interrupt. */
    dma_set(VAHINI_STATUS, VAHINI_ST_DONE);
    CHECK(!setu_irq_pending());
    dma_set(VAHINI_CTRL, 0);
}

/* IRQ_ON_COMPLETE on a non-last descriptor: DONE is set mid-chain while
 * BUSY stays 1 (C8). Software acknowledges it and the chain finishes. */
TEST(dma_chain_irq_on_intermediate_descriptor, CAP_DMA)
{
    uint32_t a = mem_at(REGION_A), b = mem_at(REGION_B), d = mem_at(REGION_D);
    setu_dma_reset();
    mem_fill_pattern(a, 2048, 0x1D1D);
    mem_fill_value(b, 2048, GUARD);
    desc_write(d + 0x00, a, b, 1024, (d + 0x10) | VAHINI_DESC_IRQ);
    desc_write(d + 0x10, a + 1024, b + 1024, 1024, VAHINI_DESC_LAST);

    dma_set(VAHINI_DESC_PTR, d);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_MODE | VAHINI_CTRL_IRQ_EN);
    CHECK(setu_wait_irq(IRQ_TICKS));

    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK(st & VAHINI_ST_BUSY);                /* chain still running */
    CHECK(st & VAHINI_ST_DONE);                /* first descriptor flagged */
    CHECK(dma_reg(VAHINI_BYTES_DONE) >= 1024);

    dma_set(VAHINI_STATUS, VAHINI_ST_DONE);    /* acknowledge */
    CHECK(dma_wait_idle());
    CHECK_EQ(dma_reg(VAHINI_STATUS), VAHINI_ST_DONE);   /* set again at chain end */
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 2048);
    CHECK_EQ(mismatches_vs_pattern(b, 2048, 0x1D1D, 0), 0);
    dma_set(VAHINI_STATUS, VAHINI_ST_DONE);
    dma_set(VAHINI_CTRL, 0);
}
