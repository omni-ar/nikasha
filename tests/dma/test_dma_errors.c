/* Directed DMA tests: every error code (spec section 4, C5, C6). */
#include "dma_util.h"

/* Start a single transfer expected to fail its START checks: ERR with the
 * code, never busy, nothing written. */
static void start_error(uint32_t src, uint32_t dst, uint32_t len, uint32_t code)
{
    uint32_t b = mem_at(REGION_B);
    setu_dma_reset();
    mem_fill_value(b, 64, GUARD);
    dma_start_single(src, dst, len, VAHINI_CTRL_IRQ_EN);
    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK_EQ(st & VAHINI_ST_BUSY, 0);
    CHECK(st & VAHINI_ST_ERR);
    CHECK_EQ(st & VAHINI_ST_DONE, 0);
    CHECK_EQ(VAHINI_ST_CODE(st), code);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 0);
    CHECK_EQ(mismatches_vs_value(b, 64, GUARD), 0);
    CHECK(setu_irq_pending());                 /* ERR raises the interrupt */
    dma_set(VAHINI_CTRL, 0);
}

TEST(dma_error_1_misaligned_src, CAP_DMA)
{
    start_error(mem_at(REGION_A) + 2, mem_at(REGION_B), 16, VAHINI_ERR_ALIGN);
}

TEST(dma_error_1_misaligned_dst, CAP_DMA)
{
    start_error(mem_at(REGION_A), mem_at(REGION_B) + 1, 16, VAHINI_ERR_ALIGN);
}

TEST(dma_error_2_zero_length, CAP_DMA)
{
    start_error(mem_at(REGION_A), mem_at(REGION_B), 0, VAHINI_ERR_LEN);
}

TEST(dma_error_2_length_not_multiple_of_4, CAP_DMA)
{
    start_error(mem_at(REGION_A), mem_at(REGION_B), 6, VAHINI_ERR_LEN);
}

/* Both wrong: alignment is checked first (C5). */
TEST(dma_error_check_order_alignment_before_length, CAP_DMA)
{
    start_error(mem_at(REGION_A) + 2, mem_at(REGION_B), 6, VAHINI_ERR_ALIGN);
}

TEST(dma_error_4_misaligned_descriptor_pointer, CAP_DMA)
{
    uint32_t b = mem_at(REGION_B);
    setu_dma_reset();
    mem_fill_value(b, 64, GUARD);
    dma_set(VAHINI_DESC_PTR, mem_at(REGION_D) + 4);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_MODE);
    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK_EQ(st & VAHINI_ST_BUSY, 0);
    CHECK(st & VAHINI_ST_ERR);
    CHECK_EQ(VAHINI_ST_CODE(st), VAHINI_ERR_DESC);
    CHECK_EQ(mismatches_vs_value(b, 64, GUARD), 0);
}

/* A descriptor's own fields are checked after it is fetched (C5): the
 * engine goes busy, fetches, then reports code 1 or 2. */
TEST(dma_error_bad_descriptor_fields, CAP_DMA)
{
    uint32_t a = mem_at(REGION_A), b = mem_at(REGION_B), d = mem_at(REGION_D);
    setu_dma_reset();
    desc_write(d, a + 2, b, 16, VAHINI_DESC_LAST);
    dma_set(VAHINI_DESC_PTR, d);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_MODE);
    CHECK(dma_wait_idle());
    CHECK_EQ(VAHINI_ST_CODE(dma_reg(VAHINI_STATUS)), VAHINI_ERR_ALIGN);

    desc_write(d, a, b, 0, VAHINI_DESC_LAST);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_MODE);
    CHECK(dma_wait_idle());
    CHECK_EQ(VAHINI_ST_CODE(dma_reg(VAHINI_STATUS)), VAHINI_ERR_LEN);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 0);
}

/* Bus error on a read: nothing is written for the failed word (C6). */
TEST(dma_error_3_bus_error_on_read, CAP_DMA)
{
    uint32_t bad = setu_mem_error_addr();
    if (!bad)
        SKIP("platform cannot inject bus errors");
    uint32_t b = mem_at(REGION_B);
    setu_dma_reset();
    mem_fill_value(b, 32, GUARD);
    mem_put(bad - 8, 0x11111111u);
    mem_put(bad - 4, 0x22222222u);
    /* Words at bad-8 and bad-4 copy fine; the third read fails. */
    dma_start_single(bad - 8, b, 16, 0);
    CHECK(dma_wait_idle());
    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK(st & VAHINI_ST_ERR);
    CHECK_EQ(VAHINI_ST_CODE(st), VAHINI_ERR_BUS);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 8);
    CHECK_EQ(mem_word(b + 0), 0x11111111u);
    CHECK_EQ(mem_word(b + 4), 0x22222222u);
    CHECK_EQ(mem_word(b + 8), GUARD);          /* failed word never written */
}

/* Bus error on a write: the failed word is not counted (C6). */
TEST(dma_error_3_bus_error_on_write, CAP_DMA)
{
    uint32_t bad = setu_mem_error_addr();
    if (!bad)
        SKIP("platform cannot inject bus errors");
    uint32_t a = mem_at(REGION_A);
    setu_dma_reset();
    mem_fill_pattern(a, 16, 0xB0B0);
    dma_start_single(a, bad - 8, 16, 0);
    CHECK(dma_wait_idle());
    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK_EQ(VAHINI_ST_CODE(st), VAHINI_ERR_BUS);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 8);
    CHECK_EQ(mismatches_vs_pattern(bad - 8, 8, 0xB0B0, 0), 0);
}

/* Bus error while fetching a descriptor. */
TEST(dma_error_3_bus_error_on_descriptor_fetch, CAP_DMA)
{
    uint32_t bad = setu_mem_error_addr();
    if (!bad)
        SKIP("platform cannot inject bus errors");
    setu_dma_reset();
    dma_set(VAHINI_DESC_PTR, bad);             /* error address is 16-byte aligned */
    dma_set(VAHINI_CTRL, VAHINI_CTRL_START | VAHINI_CTRL_MODE);
    CHECK(dma_wait_idle());
    CHECK_EQ(VAHINI_ST_CODE(dma_reg(VAHINI_STATUS)), VAHINI_ERR_BUS);
}

/* ERR and ERR_CODE clear together on W1C; DONE is unaffected by an ERR W1C. */
TEST(dma_error_w1c_clears_err_and_code, CAP_DMA)
{
    setu_dma_reset();
    dma_start_single(mem_at(REGION_A), mem_at(REGION_B), 0, VAHINI_CTRL_IRQ_EN);
    CHECK_EQ(VAHINI_ST_CODE(dma_reg(VAHINI_STATUS)), VAHINI_ERR_LEN);
    CHECK(setu_irq_pending());
    dma_set(VAHINI_STATUS, VAHINI_ST_DONE);    /* wrong bit: ERR stays */
    CHECK(dma_reg(VAHINI_STATUS) & VAHINI_ST_ERR);
    dma_set(VAHINI_STATUS, VAHINI_ST_ERR);
    CHECK_EQ(dma_reg(VAHINI_STATUS), 0);
    CHECK(!setu_irq_pending());
    dma_set(VAHINI_CTRL, 0);
}
