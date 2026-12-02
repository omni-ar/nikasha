/* Sv32 page tables: two levels, 4 KiB pages, 4 MiB megapages. */
#ifndef MULA_MMU_H
#define MULA_MMU_H

#include <stdint.h>

#define SV32_PAGE_SIZE   4096u
#define SV32_MEGA_SIZE   (4u * 1024u * 1024u)
#define SV32_ENTRIES     1024u

/* PTE flag bits. */
#define PTE_V  (1u << 0)   /* valid */
#define PTE_R  (1u << 1)   /* readable  (R, W, X all 0 = pointer to next level) */
#define PTE_W  (1u << 2)   /* writable */
#define PTE_X  (1u << 3)   /* executable */
#define PTE_U  (1u << 4)   /* user-accessible (0 = supervisor page) */
#define PTE_G  (1u << 5)   /* global mapping */
#define PTE_A  (1u << 6)   /* accessed */
#define PTE_D  (1u << 7)   /* dirty */

#define SV32_VPN1(va)  (((va) >> 22) & 0x3FFu)
#define SV32_VPN0(va)  (((va) >> 12) & 0x3FFu)

typedef uint32_t sv32_pte_t;

/* Map a 4 MiB megapage directly in the root table (both addresses 4 MiB aligned). */
void sv32_map_mega(sv32_pte_t *root, uint32_t va, uint32_t pa, uint32_t flags);
/* Point a root entry at a second-level table. */
void sv32_link_table(sv32_pte_t *root, uint32_t va, sv32_pte_t *l0);
/* Map one 4 KiB page in a second-level table. */
void sv32_map_page(sv32_pte_t *l0, uint32_t va, uint32_t pa, uint32_t flags);

/* satp value for a root table (ASID 0). */
uint32_t sv32_satp(const sv32_pte_t *root);
/* Write satp and flush stale translations. */
void sv32_enable(const sv32_pte_t *root);
void sv32_disable(void);

/* Software page walk, following the same steps as the hardware walker.
 * The MMU tests compare its answer with what the hardware actually does. */
typedef struct {
    int ok;            /* 1 = translated */
    int fault_level;   /* when !ok: 1 = root entry invalid, 0 = leaf entry invalid */
    uint32_t pa;
    uint32_t flags;    /* leaf PTE flags when ok */
} sv32_walk_t;

sv32_walk_t sv32_walk(const sv32_pte_t *root, uint32_t va);

#endif
