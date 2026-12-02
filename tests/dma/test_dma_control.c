/* Directed DMA tests: interrupt level, abort, START while busy. */
#include "dma_util.h"

/* IRQ = IRQ_EN & (DONE | ERR), as a level (spec section 5, C11). */
TEST(dma_irq_level_follows_enable_and_w1c, CAP_DMA)
{
    uint32_t a = mem_at(REGION_A), b = mem_at(REGION_B);
    setu_dma_reset();
    mem_fill_pattern(a, 64, 0x1E1E);

    dma_start_single(a, b, 64, VAHINI_CTRL_IRQ_EN);
    CHECK(setu_wait_irq(IRQ_TICKS));
    CHECK_EQ(dma_reg(VAHINI_STATUS), VAHINI_ST_DONE);
    dma_set(VAHINI_STATUS, VAHINI_ST_DONE);    /* W1C: deasserts */
    CHECK(!setu_irq_pending());

    dma_start_single(a, b, 64, 0);             /* IRQ_EN = 0 */
    CHECK(dma_wait_idle());
    CHECK_EQ(dma_reg(VAHINI_STATUS), VAHINI_ST_DONE);
    CHECK(!setu_irq_pending());                /* DONE, but not enabled */
    dma_set(VAHINI_CTRL, VAHINI_CTRL_IRQ_EN);  /* enable with DONE pending: asserts */
    CHECK(setu_irq_pending());
    dma_set(VAHINI_CTRL, 0);                   /* disable again: deasserts */
    CHECK(!setu_irq_pending());
    dma_set(VAHINI_STATUS, VAHINI_ST_DONE);
}

/* ABORT mid-transfer: stops at a word boundary with code 5; BYTES_DONE
 * says exactly how far it got, and memory agrees: the first BYTES_DONE
 * bytes are copied, the rest of the destination is untouched (C7). */
TEST(dma_abort_mid_transfer_reports_progress, CAP_DMA)
{
    uint32_t a = mem_at(REGION_A), b = mem_at(REGION_B);
    const uint32_t len = 4096;
    setu_dma_reset();
    mem_fill_pattern(a, len, 0xAB07);
    mem_fill_value(b, len, GUARD);

    dma_start_single(a, b, len, VAHINI_CTRL_IRQ_EN);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_ABORT | VAHINI_CTRL_IRQ_EN);
    CHECK(dma_wait_idle());

    uint32_t st = dma_reg(VAHINI_STATUS);
    uint32_t done = dma_reg(VAHINI_BYTES_DONE);
    CHECK(st & VAHINI_ST_ERR);
    CHECK_EQ(VAHINI_ST_CODE(st), VAHINI_ERR_ABORT);
    CHECK_EQ(st & VAHINI_ST_DONE, 0);
    CHECK(done < len);                         /* it really stopped early */
    CHECK_EQ(done % 4, 0);                     /* at a word boundary */
    CHECK_EQ(mismatches_vs_pattern(b, done, 0xAB07, 0), 0);
    CHECK_EQ(mismatches_vs_value(b + done, len - done, GUARD), 0);
    CHECK(setu_irq_pending());
    dma_set(VAHINI_CTRL, 0);
}

/* ABORT while idle is ignored (C7): no ERR appears. */
TEST(dma_abort_while_idle_is_ignored, CAP_DMA)
{
    setu_dma_reset();
    dma_set(VAHINI_CTRL, VAHINI_CTRL_ABORT);
    CHECK_EQ(dma_reg(VAHINI_STATUS), 0);
    /* START together with ABORT is ignored entirely (C4). */
    dma_set(VAHINI_LEN, 16);
    dma_set(VAHINI_SRC, mem_at(REGION_A));
    dma_set(VAHINI_DST, mem_at(REGION_B));
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_ABORT);
    setu_delay(100);
    CHECK_EQ(dma_reg(VAHINI_STATUS), 0);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 0);
}

/* START while BUSY is ignored and corrupts nothing: the running transfer
 * finishes with its original parameters, and the new SRC/DST (which are
 * writable while busy, C2) are never used. */
TEST(dma_start_while_busy_is_ignored, CAP_DMA)
{
    uint32_t a = mem_at(REGION_A), b = mem_at(REGION_B), c = mem_at(REGION_C);
    const uint32_t len = 4096;
    setu_dma_reset();
    mem_fill_pattern(a, len, 0x5B5B);
    mem_fill_value(b, len, GUARD);
    mem_fill_value(c, 64, GUARD);

    dma_start_single(a, b, len, 0);
    CHECK(dma_reg(VAHINI_STATUS) & VAHINI_ST_BUSY);
    dma_set(VAHINI_SRC, a + 0x100);
    dma_set(VAHINI_DST, c);
    dma_set(VAHINI_LEN, 64);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START);   /* must be ignored */
    CHECK(dma_wait_idle());

    CHECK_EQ(dma_reg(VAHINI_STATUS), VAHINI_ST_DONE);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), len);
    CHECK_EQ(mismatches_vs_pattern(b, len, 0x5B5B, 0), 0);
    CHECK_EQ(mismatches_vs_value(c, 64, GUARD), 0);
    CHECK_EQ(dma_reg(VAHINI_DST), c);          /* the register did take the write */
}
