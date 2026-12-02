/* Board glue for QEMU virt: the console is the NS16550A UART. */
#include "mula/board.h"
#include "mula/uart.h"

void mula_console_putc(char c) { uart_putc(c); }
void mula_console_puts(const char *s) { uart_puts(s); }
