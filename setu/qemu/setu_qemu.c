/* Setu backend for bare-metal RV32 on QEMU virt, built on Mula. */
#include <stddef.h>
#include "setu.h"
#include "mula/clint.h"
#include "mula/mmio.h"
#include "mula/mula.h"
#include "mula/uart.h"

void *memcpy(void *restrict dst, const void *restrict src, size_t n);   /* mula/libc_min.c */

void setu_init(void)
{
    uart_init();
}

uint32_t setu_caps(void)
{
    /* No CAP_DMA: QEMU virt has no Vahini, so DMA tests report SKIP here. */
    return CAP_UART | CAP_UART_RX | CAP_TRAPS | CAP_TIMER_IRQ | CAP_PLIC | CAP_MMU;
}

const char *setu_platform_name(void)
{
    return "qemu";
}

void setu_console_putc(char c)
{
    /* CRLF so a terminal shows clean lines; the runner strips the CR. */
    if (c == '\n')
        uart_putc('\r');
    uart_putc(c);
}

void setu_exit(int code)
{
    mula_exit(code);
}

uint32_t setu_read32(uint32_t addr) { return mmio_read32(addr); }
void setu_write32(uint32_t addr, uint32_t value) { mmio_write32(addr, value); }

/* ---- no DMA engine on this platform: inert answers, never called by a
 * test that declares CAP_DMA ------------------------------------------- */
uint32_t setu_dma_base(void) { return 0; }
void setu_dma_reset(void) { }
bool setu_irq_pending(void) { return false; }
bool setu_wait_irq(uint32_t timeout_ticks) { (void)timeout_ticks; return false; }
void setu_delay(uint32_t ticks) { clint_delay_us(ticks); }
uint32_t setu_mem_base(void) { return 0; }
uint32_t setu_mem_size(void) { return 0; }
void setu_mem_write(uint32_t addr, const void *buf, uint32_t n) { memcpy((void *)(uintptr_t)addr, buf, n); }
void setu_mem_read(uint32_t addr, void *buf, uint32_t n) { memcpy(buf, (const void *)(uintptr_t)addr, n); }
uint32_t setu_mem_error_addr(void) { return 0; }
