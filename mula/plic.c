/*
 * PLIC driver.
 *
 * A device interrupt reaches the hart only if all of these hold:
 *   source priority > context threshold, source enabled for the context,
 *   mie.MEIE set, and mstatus.MIE set.
 * The handler then claims (which returns the highest-priority pending
 * source and stops it re-firing), services the device, and completes.
 */
#include "mula/plic.h"
#include "mula/mmio.h"
#include "mula/platform_virt.h"
#include "mula/trap.h"

#define PLIC(off) (VIRT_PLIC_BASE + (off))
#define MAX_SOURCES 64u

static plic_handler_t handlers[MAX_SOURCES];

void plic_set_priority(uint32_t source, uint32_t priority)
{
    mmio_write32(PLIC(PLIC_PRIORITY_BASE + 4u * source), priority);
}

void plic_enable(uint32_t context, uint32_t source, bool enable)
{
    /* 32 sources share one enable word, so this is a read-modify-write.
     * It runs only from thread context while the source is being set up
     * or torn down, so no ISR can change the word in between. */
    uintptr_t reg = PLIC(PLIC_ENABLE_BASE + 0x80u * context + 4u * (source / 32u));
    uint32_t bit = 1u << (source % 32u);
    mmio_rmw32(reg, bit, enable ? bit : 0u);
}

void plic_set_threshold(uint32_t context, uint32_t threshold)
{
    mmio_write32(PLIC(PLIC_CONTEXT_BASE + 0x1000u * context + PLIC_THRESHOLD_OFF), threshold);
}

uint32_t plic_get_threshold(uint32_t context)
{
    return mmio_read32(PLIC(PLIC_CONTEXT_BASE + 0x1000u * context + PLIC_THRESHOLD_OFF));
}

bool plic_is_pending(uint32_t source)
{
    uint32_t word = mmio_read32(PLIC(PLIC_PENDING_BASE + 4u * (source / 32u)));
    return (word >> (source % 32u)) & 1u;
}

uint32_t plic_claim(uint32_t context)
{
    /* Reading claims: the PLIC returns the best pending source (0 = none)
     * and clears its pending bit until it is completed. */
    return mmio_read32(PLIC(PLIC_CONTEXT_BASE + 0x1000u * context + PLIC_CLAIM_OFF));
}

void plic_complete(uint32_t context, uint32_t source)
{
    /* Completing re-opens the gateway: if the device still holds its line
     * high, the source becomes pending again. */
    mmio_write32(PLIC(PLIC_CONTEXT_BASE + 0x1000u * context + PLIC_CLAIM_OFF), source);
}

void plic_register(uint32_t source, plic_handler_t handler)
{
    if (source < MAX_SOURCES)
        handlers[source] = handler;
    mula_set_external_handler(plic_dispatch);
}

void plic_dispatch(void)
{
    uint32_t source = plic_claim(VIRT_PLIC_CTX_M0);
    if (source == 0)
        return;   /* another context claimed it first, or a spurious wake */
    if (source < MAX_SOURCES && handlers[source])
        handlers[source](source);
    plic_complete(VIRT_PLIC_CTX_M0, source);
}
