/*
 * NS16550A UART: polled transmit, interrupt-capable receive.
 *
 * Transmit is polled because the console must work in every state,
 * including inside a trap handler with interrupts disabled, which is
 * exactly when you need to print a diagnosis.
 */
#include "mula/uart.h"
#include "mula/mmio.h"
#include "mula/platform_virt.h"

static inline uint8_t rd(uint32_t off) { return mmio_read8(VIRT_UART0_BASE + off); }
static inline void wr(uint32_t off, uint8_t v) { mmio_write8(VIRT_UART0_BASE + off, v); }

uint8_t uart_read_reg(uint32_t offset) { return rd(offset); }
void uart_write_reg(uint32_t offset, uint8_t value) { wr(offset, value); }

void uart_init(void)
{
    /* Interrupts off while reconfiguring, so nothing fires half-set-up. */
    wr(UART_IER, 0x00);
    /* DLAB=1 maps the baud divisor over THR/IER. QEMU ignores the baud
     * rate, but real silicon doesn't, so set it the way a board would
     * (divisor 1 = fastest rate for the input clock). */
    wr(UART_LCR, UART_LCR_DLAB);
    wr(UART_DLL, 0x01);
    wr(UART_DLM, 0x00);
    /* DLAB=0 again and select the 8N1 frame format. */
    wr(UART_LCR, UART_LCR_8N1);
    /* Enable and reset both FIFOs. RX trigger level bits [7:6] = 00:
     * interrupt as soon as one byte arrives. */
    wr(UART_FCR, UART_FCR_ENABLE | UART_FCR_CLR_RX | UART_FCR_CLR_TX);
}

void uart_putc(char c)
{
    /* Wait until the transmitter can take a byte; writing THR while it
     * is full silently drops the byte on real hardware. */
    while ((rd(UART_LSR) & UART_LSR_THRE) == 0)
        ;
    wr(UART_THR, (uint8_t)c);
}

void uart_puts(const char *s)
{
    while (*s)
        uart_putc(*s++);
}

bool uart_rx_ready(void)
{
    return (rd(UART_LSR) & UART_LSR_DR) != 0;
}

int uart_getc_nonblock(void)
{
    /* Reading RBR pops the byte, so only read when DR says one is there. */
    if (!uart_rx_ready())
        return -1;
    return rd(UART_RBR);
}

void uart_rx_irq_enable(bool enable)
{
    /* IER is only touched from thread context, never from an ISR, so this
     * read-modify-write cannot race (see mmio_rmw32's warning). */
    uint8_t ier = rd(UART_IER);
    ier = enable ? (uint8_t)(ier | UART_IER_ERBFI) : (uint8_t)(ier & ~UART_IER_ERBFI);
    wr(UART_IER, ier);
}

void uart_rx_drain(void)
{
    while (uart_getc_nonblock() >= 0)
        ;
}
