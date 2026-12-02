/* PLIC (platform-level interrupt controller) for QEMU virt. */
#ifndef MULA_PLIC_H
#define MULA_PLIC_H

#include <stdbool.h>
#include <stdint.h>

#define PLIC_PRIORITY_BASE   0x000000u  /* +4*source: priority, 0 = never */
#define PLIC_PENDING_BASE    0x001000u  /* bit per source */
#define PLIC_ENABLE_BASE     0x002000u  /* +0x80*context: bit per source */
#define PLIC_CONTEXT_BASE    0x200000u  /* +0x1000*context */
#define PLIC_THRESHOLD_OFF   0x0u       /* deliver only priority > threshold */
#define PLIC_CLAIM_OFF       0x4u       /* read = claim, write = complete */

void plic_set_priority(uint32_t source, uint32_t priority);
void plic_enable(uint32_t context, uint32_t source, bool enable);
void plic_set_threshold(uint32_t context, uint32_t threshold);
uint32_t plic_get_threshold(uint32_t context);
bool plic_is_pending(uint32_t source);
uint32_t plic_claim(uint32_t context);
void plic_complete(uint32_t context, uint32_t source);

/* Per-source handlers for M-mode context 0, dispatched by plic_dispatch(),
 * which Mula's trap handler calls on a machine external interrupt. */
typedef void (*plic_handler_t)(uint32_t source);
void plic_register(uint32_t source, plic_handler_t handler);
void plic_dispatch(void);

#endif
