/*
 * Ending a bare-metal run: write the finisher.
 *
 * With no OS there is no exit(). Both boards have a finisher device that
 * turns one write into the simulation's exit status: QEMU virt's SiFive test
 * device, and the Ibex system's SIM block, which uses the same encoding on
 * purpose. Pass/fail reaches the host as an ordinary process exit code.
 */
#include "mula/board.h"
#include "mula/mmio.h"
#include "mula/mula.h"

#define FINISHER_PASS 0x5555u   /* exit with status 0 */
#define FINISHER_FAIL 0x3333u   /* exit with status (value >> 16) */

void mula_exit(int code)
{
    uint32_t v = (code == 0) ? FINISHER_PASS
                             : (((uint32_t)code & 0xFFFFu) << 16) | FINISHER_FAIL;
    mmio_write32(MULA_FINISHER_ADDR, v);
    /* Unreachable on these boards. Elsewhere, stop here rather than return
     * into whatever follows main. */
    for (;;)
        __asm__ volatile("wfi");
}

void mula_put_hex32(uint32_t v)
{
    static const char hex[] = "0123456789abcdef";
    mula_console_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
        mula_console_putc(hex[(v >> shift) & 0xFu]);
}
