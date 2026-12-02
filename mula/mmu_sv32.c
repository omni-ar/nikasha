/*
 * Sv32 page tables.
 *
 * A virtual address splits as VPN[1] (10 bits) | VPN[0] (10 bits) | offset
 * (12 bits). satp points at a 4 KiB root table of 1024 PTEs indexed by
 * VPN[1]. A root PTE is either a leaf (a 4 MiB megapage) or points at a
 * second-level table indexed by VPN[0], whose leaf maps a 4 KiB page.
 * PTE layout: PPN (22 bits, physical address >> 12) << 10 | flags.
 */
#include "mula/mmu.h"
#include "mula/csr.h"

static inline sv32_pte_t make_pte(uint32_t pa, uint32_t flags)
{
    return ((pa >> 12) << 10) | flags;
}

static inline uint32_t pte_pa(sv32_pte_t pte)
{
    return (pte >> 10) << 12;
}

void sv32_map_mega(sv32_pte_t *root, uint32_t va, uint32_t pa, uint32_t flags)
{
    /* A and D are set up front. Hardware is allowed to fault on a clear A/D
     * bit instead of setting it (the Svade behaviour), so presetting them
     * makes the tables work on either kind of implementation. */
    root[SV32_VPN1(va)] = make_pte(pa, flags | PTE_V | PTE_A | PTE_D);
}

void sv32_link_table(sv32_pte_t *root, uint32_t va, sv32_pte_t *l0)
{
    /* R=W=X=0 marks a pointer to the next level. A/D/U must be 0 here. */
    root[SV32_VPN1(va)] = make_pte((uint32_t)(uintptr_t)l0, PTE_V);
}

void sv32_map_page(sv32_pte_t *l0, uint32_t va, uint32_t pa, uint32_t flags)
{
    l0[SV32_VPN0(va)] = make_pte(pa, flags | PTE_V | PTE_A | PTE_D);
}

uint32_t sv32_satp(const sv32_pte_t *root)
{
    return SATP_MODE_SV32 | ((uint32_t)(uintptr_t)root >> 12);
}

void sv32_enable(const sv32_pte_t *root)
{
    csr_write(satp, sv32_satp(root));
    /* The TLB may hold translations from before the write (or from the
     * last time paging was on); sfence.vma discards them. */
    __asm__ volatile("sfence.vma zero, zero" ::: "memory");
}

void sv32_disable(void)
{
    csr_write(satp, 0);
    __asm__ volatile("sfence.vma zero, zero" ::: "memory");
}

sv32_walk_t sv32_walk(const sv32_pte_t *root, uint32_t va)
{
    sv32_walk_t r = { 0, 1, 0, 0 };
    sv32_pte_t pte = root[SV32_VPN1(va)];

    if (!(pte & PTE_V))
        return r;                         /* fault at level 1 */

    if (pte & (PTE_R | PTE_X)) {
        /* Megapage leaf: PPN[0] must be zero, else misaligned superpage. */
        if (((pte >> 10) & 0x3FFu) != 0)
            return r;
        r.ok = 1;
        r.pa = (pte_pa(pte) & ~(SV32_MEGA_SIZE - 1u)) | (va & (SV32_MEGA_SIZE - 1u));
        r.flags = pte & 0xFFu;
        return r;
    }

    const sv32_pte_t *l0 = (const sv32_pte_t *)(uintptr_t)pte_pa(pte);
    pte = l0[SV32_VPN0(va)];
    if (!(pte & PTE_V) || !(pte & (PTE_R | PTE_X))) {
        r.fault_level = 0;                /* fault at level 0 */
        return r;
    }
    r.ok = 1;
    r.pa = pte_pa(pte) | (va & (SV32_PAGE_SIZE - 1u));
    r.flags = pte & 0xFFu;
    return r;
}
