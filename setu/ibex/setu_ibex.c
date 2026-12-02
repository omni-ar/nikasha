/*
 * Setu backend `ibex`: the tests are firmware running on the lowRISC Ibex
 * core (RTL, in Verilator), driving the Vahini RTL through real bus
 * transactions: CPU load/store -> bus -> APB bridge -> Vahini.
 *
 * "Ticks" here are loop iterations of the polling code.
 */
#include <stddef.h>
#include "setu.h"
#include "mula/board.h"
#include "mula/csr.h"
#include "mula/mmio.h"
#include "mula/mula.h"

void *memcpy(void *restrict dst, const void *restrict src, size_t n);   /* mula/libc_min.c */

/* DMA buffers live in the upper half of RAM, away from the firmware. */
#define IBEX_MEM_WINDOW_BASE  (IBEX_RAM_BASE + 0x80000u)
#define IBEX_MEM_WINDOW_SIZE  0x20000u
/* First address past RAM: the bus answers it with an error, for DMA and CPU. */
#define IBEX_BUS_ERROR_ADDR   (IBEX_RAM_BASE + IBEX_RAM_SIZE)

void setu_init(void) { }

uint32_t setu_caps(void)
{
    /* No UART, CLINT, PLIC or MMU on this system (Ibex has no S-mode). */
    return CAP_DMA | CAP_TRAPS;
}

const char *setu_platform_name(void) { return "ibex"; }

void setu_console_putc(char c) { mula_console_putc(c); }

void setu_exit(int code) { mula_exit(code); }

uint32_t setu_read32(uint32_t addr) { return mmio_read32(addr); }
void setu_write32(uint32_t addr, uint32_t value) { mmio_write32(addr, value); }

uint32_t setu_dma_base(void) { return IBEX_DMA_BASE; }

void setu_dma_reset(void)
{
    /* The SIM block holds Vahini in reset for a few cycles; spin long
     * enough that the next register access sees it out of reset. */
    mmio_write32(IBEX_SIM_DMA_RESET, 1);
    for (volatile int i = 0; i < 8; i++)
        ;
}

bool setu_irq_pending(void)
{
    /* mip shows the line's level whether or not the interrupt is enabled. */
    return (csr_read(mip) & IBEX_DMA_IRQ_BIT) != 0;
}

bool setu_wait_irq(uint32_t timeout_ticks)
{
    for (uint32_t i = 0; i < timeout_ticks; i++)
        if (setu_irq_pending())
            return true;
    return setu_irq_pending();
}

void setu_delay(uint32_t ticks)
{
    for (volatile uint32_t i = 0; i < ticks; i++)
        ;
}

uint32_t setu_mem_base(void) { return IBEX_MEM_WINDOW_BASE; }
uint32_t setu_mem_size(void) { return IBEX_MEM_WINDOW_SIZE; }

/* "Backdoor" on a real CPU platform is just the CPU's own loads and stores. */
void setu_mem_write(uint32_t addr, const void *buf, uint32_t n) { memcpy((void *)(uintptr_t)addr, buf, n); }
void setu_mem_read(uint32_t addr, void *buf, uint32_t n) { memcpy(buf, (const void *)(uintptr_t)addr, n); }

uint32_t setu_mem_error_addr(void) { return IBEX_BUS_ERROR_ADDR; }
