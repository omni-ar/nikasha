/*
 * Ending a bare-metal run: the SiFive test finisher.
 *
 * With no OS there is no exit(). QEMU virt's test device turns a single
 * write into a VM exit with a status, so pass/fail reaches the host as an
 * ordinary process exit code.
 */
#include "mula/mula.h"
#include "mula/mmio.h"
#include "mula/platform_virt.h"
#include "mula/uart.h"

#define FINISHER_PASS 0x5555u   /* QEMU exits with status 0 */
#define FINISHER_FAIL 0x3333u   /* QEMU exits with status (value >> 16) */

void mula_exit(int code)
{
    uint32_t v = (code == 0) ? FINISHER_PASS
                             : (((uint32_t)code & 0xFFFFu) << 16) | FINISHER_FAIL;
    mmio_write32(VIRT_TEST_BASE, v);
    /* Unreachable on QEMU. On a platform without a finisher, stop here
     * rather than return into whatever follows main. */
    for (;;)
        __asm__ volatile("wfi");
}

void mula_put_hex32(uint32_t v)
{
    static const char hex[] = "0123456789abcdef";
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
        uart_putc(hex[(v >> shift) & 0xFu]);
}
