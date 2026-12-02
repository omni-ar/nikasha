/* Setu backend for bare-metal RV32 on QEMU virt, built on Mula. */
#include "setu.h"
#include "mula/mula.h"
#include "mula/uart.h"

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
