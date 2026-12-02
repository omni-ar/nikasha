/*
 * Sv32 MMU tests.
 *
 * M-mode is never translated, so every access under test runs in S-mode
 * through mula_run_in_smode(). Load/store page faults are delegated to
 * S-mode (medeleg), so S-mode's own trap handler sees them and records
 * scause/stval/sepc, which is what an OS kernel would see.
 *
 * Address space built for the tests:
 *   0x8000_0000..+128 MiB  identity megapages, RWX (code, data, stack)
 *   0x1000_0000            identity megapage, RW (UART, for diagnostics)
 *   0x0000_0000            identity megapage, RW (test finisher, for fatal exits)
 *   0x4000_0000  VA_RW     4 KiB page -> page_rw (RW)        via level-0 table
 *   0x4000_1000  VA_HOLE   level-0 entry invalid             -> page fault
 *   0x4000_2000  VA_RO     4 KiB page -> page_ro (read-only)
 *   0x5000_0000  VA_NO_ROOT root entry invalid               -> page fault
 */
#include <stdbool.h>
#include "pariksha.h"
#include "mula/csr.h"
#include "mula/mmu.h"
#include "mula/platform_virt.h"
#include "mula/trap.h"

#define VA_RW       0x40000000u
#define VA_HOLE     0x40001000u
#define VA_RO       0x40002000u
#define VA_NO_ROOT  0x50000000u

static sv32_pte_t root[SV32_ENTRIES] __attribute__((aligned(4096)));
static sv32_pte_t l0[SV32_ENTRIES] __attribute__((aligned(4096)));
static volatile uint32_t page_rw[1024] __attribute__((aligned(4096)));
static volatile uint32_t page_ro[1024] __attribute__((aligned(4096)));

/* Written from S-mode: address of the instruction that accessed memory,
 * so the test can check sepc points exactly at it. */
static volatile uint32_t s_insn_addr;

static void build_tables(void)
{
    for (unsigned i = 0; i < SV32_ENTRIES; i++) {
        root[i] = 0;
        l0[i] = 0;
    }
    for (uint32_t pa = VIRT_DRAM_BASE; pa < VIRT_DRAM_BASE + VIRT_DRAM_SIZE; pa += SV32_MEGA_SIZE)
        sv32_map_mega(root, pa, pa, PTE_R | PTE_W | PTE_X);
    sv32_map_mega(root, VIRT_UART0_BASE, VIRT_UART0_BASE, PTE_R | PTE_W);
    sv32_map_mega(root, 0, 0, PTE_R | PTE_W);
    sv32_link_table(root, VA_RW, l0);
    sv32_map_page(l0, VA_RW, (uint32_t)(uintptr_t)page_rw, PTE_R | PTE_W);
    sv32_map_page(l0, VA_RO, (uint32_t)(uintptr_t)page_ro, PTE_R);
    /* l0[SV32_VPN0(VA_HOLE)] stays 0: invalid. */
}

static void mmu_on(void)
{
    build_tables();
    mula_strap_reset();
    csr_write(stvec, (uint32_t)(uintptr_t)mula_strap_entry);
    /* Only load/store page faults go to S-mode. Everything else (an
     * instruction page fault, an illegal instruction) still reaches M-mode,
     * where it is fatal unless a test expects it. */
    csr_write(medeleg, (1u << EXC_LOAD_PAGE_FAULT) | (1u << EXC_STORE_PAGE_FAULT));
    sv32_enable(root);
}

static void mmu_off(void)
{
    sv32_disable();
    csr_write(medeleg, 0);
}

/* ---- functions that run in S-mode ---------------------------------------- */

static uint32_t s_load(uint32_t va)
{
    uint32_t v = 0xFFFFFFFFu, addr;
    __asm__ volatile("la %0, 1f\n"
                     "1: lw %1, 0(%2)"
                     : "=&r"(addr), "+&r"(v) : "r"(va) : "memory");
    s_insn_addr = addr;
    return v;
}

static uint32_t s_store(uint32_t va)
{
    uint32_t addr;
    __asm__ volatile("la %0, 1f\n"
                     "1: sw %1, 0(%2)"
                     : "=&r"(addr) : "r"(0x5A5A0000u | (va & 0xFFFFu)), "r"(va) : "memory");
    s_insn_addr = addr;
    return 0;
}

static uint32_t s_read_mhartid(uint32_t unused)
{
    (void)unused;
    return csr_read(mhartid);   /* M-mode CSR: illegal from S-mode */
}

/* ---- tests ---------------------------------------------------------------- */

TEST(mmu_identity_and_remapped_page_translate, CAP_MMU)
{
    page_rw[0] = 0xCAFEF00Du;   /* written through its physical address, in M-mode */
    page_rw[1] = 0;
    mmu_on();
    uint32_t via_remap = mula_run_in_smode(s_load, VA_RW);
    uint32_t via_identity = mula_run_in_smode(s_load, (uint32_t)(uintptr_t)&page_rw[0]);
    mula_run_in_smode(s_store, VA_RW + 4);
    mmu_off();

    CHECK_EQ(mula_last_strap.count, 0);
    CHECK_EQ(via_remap, 0xCAFEF00Du);      /* VA 0x4000_0000 reached page_rw */
    CHECK_EQ(via_identity, 0xCAFEF00Du);   /* and so did its identity address */
    CHECK_EQ(page_rw[1], 0x5A5A0004u);     /* a store through the VA landed there too */
}

/* Root entry valid (points at l0) but the level-0 entry is invalid: the
 * walk fails at level 0. stval must be the full faulting virtual address
 * and sepc the load itself. */
TEST(mmu_invalid_leaf_load_page_faults, CAP_MMU)
{
    mmu_on();
    mula_run_in_smode(s_load, VA_HOLE + 0x10);
    mmu_off();

    CHECK_EQ(mula_last_strap.count, 1);
    CHECK_EQ(mula_last_strap.cause, EXC_LOAD_PAGE_FAULT);
    CHECK_EQ(mula_last_strap.tval, VA_HOLE + 0x10);
    CHECK_EQ(mula_last_strap.epc, s_insn_addr);
}

/* Root entry itself invalid: the walk fails at level 1. A store reports
 * the store/AMO page fault code (15), not the load one (13). */
TEST(mmu_invalid_root_store_page_faults, CAP_MMU)
{
    mmu_on();
    mula_run_in_smode(s_store, VA_NO_ROOT + 0x24);
    mmu_off();

    CHECK_EQ(mula_last_strap.count, 1);
    CHECK_EQ(mula_last_strap.cause, EXC_STORE_PAGE_FAULT);
    CHECK_EQ(mula_last_strap.tval, VA_NO_ROOT + 0x24);
    CHECK_EQ(mula_last_strap.epc, s_insn_addr);
}

/* A valid mapping without W: reads work, writes fault, memory unchanged. */
TEST(mmu_readonly_page_rejects_store, CAP_MMU)
{
    page_ro[0] = 0x0BADF00Du;
    page_ro[2] = 0x22222222u;
    mmu_on();
    uint32_t v = mula_run_in_smode(s_load, VA_RO);
    uint32_t faults_after_load = mula_last_strap.count;
    mula_run_in_smode(s_store, VA_RO + 8);
    mmu_off();

    CHECK_EQ(v, 0x0BADF00Du);
    CHECK_EQ(faults_after_load, 0);
    CHECK_EQ(mula_last_strap.count, 1);
    CHECK_EQ(mula_last_strap.cause, EXC_STORE_PAGE_FAULT);
    CHECK_EQ(mula_last_strap.tval, VA_RO + 8);
    CHECK_EQ(page_ro[2], 0x22222222u);
}

/* The software walker (sv32_walk) and the hardware must agree on every
 * address: translated to the same data, or both faulting. A small
 * reference-model-vs-implementation check of the same kind as Phase 2's. */
TEST(mmu_software_walk_matches_hardware, CAP_MMU)
{
    static const uint32_t vas[] = {
        VA_RW, VA_RW + 0xFFC, VA_HOLE, VA_RO + 0x40, VA_NO_ROOT,
        VIRT_DRAM_BASE + 0x1000, 0x60000000u,
    };
    page_rw[0] = 0x11111111u;
    page_rw[1023] = 0x22222222u;
    page_ro[16] = 0x33333333u;
    mmu_on();
    for (unsigned i = 0; i < sizeof(vas) / sizeof(vas[0]); i++) {
        sv32_walk_t w = sv32_walk(root, vas[i]);
        mula_strap_reset();
        uint32_t v = mula_run_in_smode(s_load, vas[i]);
        uint32_t hw_faulted = mula_last_strap.count;
        if (w.ok) {
            if (hw_faulted != 0 || v != *(volatile uint32_t *)(uintptr_t)w.pa) {
                mmu_off();
                CHECK_EQ(vas[i], 0);   /* report which VA disagreed */
            }
        } else if (hw_faulted != 1) {
            mmu_off();
            CHECK_EQ(vas[i], 0);
        }
    }
    sv32_walk_t hole = sv32_walk(root, VA_HOLE), nroot = sv32_walk(root, VA_NO_ROOT);
    sv32_walk_t rw = sv32_walk(root, VA_RW + 0x123);
    mmu_off();

    CHECK(!hole.ok);
    CHECK_EQ(hole.fault_level, 0);
    CHECK(!nroot.ok);
    CHECK_EQ(nroot.fault_level, 1);
    CHECK(rw.ok);
    CHECK_EQ(rw.pa, (uint32_t)(uintptr_t)page_rw + 0x123);
}

/* Proof that mula_run_in_smode really drops privilege: reading an M-mode
 * CSR from S-mode is an illegal instruction, which (not delegated) traps
 * to M-mode with cause 2, and execution then returns to S-mode. */
TEST(mmu_smode_cannot_read_machine_csrs, CAP_MMU)
{
    mula_trap_expect();
    mula_run_in_smode(s_read_mhartid, 0);
    mula_trap_expect_clear();

    CHECK_EQ(mula_last_trap.count, 1);
    CHECK_EQ(mula_last_trap.cause, EXC_ILLEGAL_INSN);
}
