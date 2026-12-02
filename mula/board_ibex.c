/* Board glue for the Nikasha Ibex system: the console is a write-only
 * character register in the simulation control block. */
#include "mula/board.h"
#include "mula/mmio.h"

void mula_console_putc(char c) { mmio_write32(IBEX_SIM_CONSOLE, (uint8_t)c); }

void mula_console_puts(const char *s)
{
    while (*s)
        mula_console_putc(*s++);
}
