/*
 * Directed DMA tests: registers, single transfers, overlap, back-to-back.
 * Written once against Setu; run unchanged on every platform with CAP_DMA.
 */
#include "dma_util.h"

TEST(dma_id_and_reset_values, CAP_DMA)
{
    setu_dma_reset();
    CHECK_EQ(dma_reg(VAHINI_ID), VAHINI_ID_VALUE);
    CHECK_EQ(dma_reg(VAHINI_CTRL), 0);
    CHECK_EQ(dma_reg(VAHINI_STATUS), 0);
    CHECK_EQ(dma_reg(VAHINI_SRC), 0);
    CHECK_EQ(dma_reg(VAHINI_DST), 0);
    CHECK_EQ(dma_reg(VAHINI_LEN), 0);
    CHECK_EQ(dma_reg(VAHINI_DESC_PTR), 0);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 0);
    CHECK(!setu_irq_pending());
}

/* RW registers hold what was written; START/ABORT read as 0 (self-clearing);
 * ID is read-only; unmapped offsets read 0 (spec C1). */
TEST(dma_registers_read_back, CAP_DMA)
{
    setu_dma_reset();
    dma_set(VAHINI_SRC, 0x12345678u);
    dma_set(VAHINI_DST, 0x9ABCDEF0u);
    dma_set(VAHINI_LEN, 0x00000FFCu);
    dma_set(VAHINI_DESC_PTR, 0xCAFEBAB0u);
    dma_set(VAHINI_CTRL, VAHINI_CTRL_IRQ_EN | VAHINI_CTRL_MODE);
    dma_set(VAHINI_ID, 0);
    dma_set(VAHINI_BYTES_DONE, 0xFFFFFFFFu);
    CHECK_EQ(dma_reg(VAHINI_SRC), 0x12345678u);
    CHECK_EQ(dma_reg(VAHINI_DST), 0x9ABCDEF0u);
    CHECK_EQ(dma_reg(VAHINI_LEN), 0x00000FFCu);
    CHECK_EQ(dma_reg(VAHINI_DESC_PTR), 0xCAFEBAB0u);
    CHECK_EQ(dma_reg(VAHINI_CTRL), VAHINI_CTRL_IRQ_EN | VAHINI_CTRL_MODE);
    CHECK_EQ(dma_reg(VAHINI_ID), VAHINI_ID_VALUE);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), 0);
    CHECK_EQ(dma_reg(0x20), 0);
    CHECK_EQ(dma_reg(0xFFC), 0);
    CHECK_EQ(dma_reg(VAHINI_STATUS), 0);   /* nothing was started */
    dma_set(VAHINI_CTRL, 0);
}

/* One single transfer of `len` bytes, with guard words on both sides of
 * the destination that must survive. */
static void single_transfer(uint32_t len, uint32_t seed)
{
    uint32_t src = mem_at(REGION_A), dst = mem_at(REGION_B);
    setu_dma_reset();
    mem_fill_pattern(src, len, seed);
    mem_fill_value(dst - 16, len + 32, GUARD);

    dma_start_single(src, dst, len, 0);
    CHECK(dma_wait_idle());

    uint32_t st = dma_reg(VAHINI_STATUS);
    CHECK_EQ(st, VAHINI_ST_DONE);
    CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), len);
    CHECK_EQ(mismatches_vs_pattern(dst, len, seed, 0), 0);
    CHECK_EQ(mismatches_vs_value(dst - 16, 16, GUARD), 0);
    CHECK_EQ(mismatches_vs_value(dst + len, 16, GUARD), 0);
    /* The source is only read. */
    CHECK_EQ(mismatches_vs_pattern(src, len, seed, 0), 0);
    /* SRC/DST/LEN keep their programmed values (C2). */
    CHECK_EQ(dma_reg(VAHINI_SRC), src);
    CHECK_EQ(dma_reg(VAHINI_LEN), len);
}

TEST(dma_single_4_bytes, CAP_DMA) { single_transfer(4, 0x1111); }
TEST(dma_single_64_bytes, CAP_DMA) { single_transfer(64, 0x2222); }
TEST(dma_single_4096_bytes, CAP_DMA) { single_transfer(4096, 0x3333); }

/* Reference forward copy on a local array: what the spec says an
 * overlapping transfer must produce (section 5). */
static void forward_copy_ref(uint32_t *mem, uint32_t src_w, uint32_t dst_w, uint32_t words)
{
    for (uint32_t i = 0; i < words; i++)
        mem[dst_w + i] = mem[src_w + i];
}

static void overlap_case(uint32_t src_off, uint32_t dst_off, uint32_t len)
{
    enum { WORDS = 64 };
    uint32_t ref[WORDS];
    uint32_t base = mem_at(REGION_A);
    setu_dma_reset();
    for (uint32_t i = 0; i < WORDS; i++) {
        ref[i] = pattern(0x0E0E, i);
        mem_put(base + 4 * i, ref[i]);
    }
    forward_copy_ref(ref, src_off / 4, dst_off / 4, len / 4);

    dma_start_single(base + src_off, base + dst_off, len, 0);
    CHECK(dma_wait_idle());
    CHECK_EQ(dma_reg(VAHINI_STATUS), VAHINI_ST_DONE);
    for (uint32_t i = 0; i < WORDS; i++)
        CHECK_EQ(mem_word(base + 4 * i), ref[i]);
}

/* DST above SRC, overlapping: a forward copy re-reads words it already
 * wrote, so the first 8 bytes repeat through the destination. */
TEST(dma_overlap_dst_above_src_smears, CAP_DMA) { overlap_case(0, 8, 64); }

/* DST below SRC, overlapping: a forward copy behaves like memmove. */
TEST(dma_overlap_dst_below_src, CAP_DMA) { overlap_case(8, 0, 64); }

/* START clears DONE and BYTES_DONE (C3), so transfers can follow each
 * other with no W1C in between. */
TEST(dma_back_to_back_transfers, CAP_DMA)
{
    static const uint32_t lens[3] = { 16, 256, 36 };
    setu_dma_reset();
    for (uint32_t t = 0; t < 3; t++) {
        uint32_t src = mem_at(REGION_A) + 0x400 * t;
        uint32_t dst = mem_at(REGION_B) + 0x400 * t;
        mem_fill_pattern(src, lens[t], 0x5000 + t);
        mem_fill_value(dst, lens[t] + 4, GUARD);
        dma_start_single(src, dst, lens[t], 0);
        CHECK(dma_wait_idle());
        CHECK_EQ(dma_reg(VAHINI_STATUS), VAHINI_ST_DONE);
        CHECK_EQ(dma_reg(VAHINI_BYTES_DONE), lens[t]);
        CHECK_EQ(mismatches_vs_pattern(dst, lens[t], 0x5000 + t, 0), 0);
        CHECK_EQ(mem_word(dst + lens[t]), GUARD);
    }
}
