/* NS16550A UART driver (QEMU virt UART0). */
#ifndef MULA_UART_H
#define MULA_UART_H

#include <stdbool.h>
#include <stdint.h>

/* Register offsets. On virt the registers are 1 byte apart (reg-shift 0). */
#define UART_RBR  0u   /* read:  receive buffer (DLAB=0) */
#define UART_THR  0u   /* write: transmit holding (DLAB=0) */
#define UART_DLL  0u   /* divisor latch low (DLAB=1) */
#define UART_IER  1u   /* interrupt enable (DLAB=0) */
#define UART_DLM  1u   /* divisor latch high (DLAB=1) */
#define UART_IIR  2u   /* read:  interrupt identification */
#define UART_FCR  2u   /* write: FIFO control */
#define UART_LCR  3u   /* line control: frame format, DLAB */
#define UART_MCR  4u   /* modem control */
#define UART_LSR  5u   /* line status */
#define UART_SCR  7u   /* scratch: plain read/write byte, no side effects */

#define UART_IER_ERBFI  0x01u  /* interrupt when received data is available */
#define UART_LCR_8N1    0x03u  /* 8 data bits, no parity, 1 stop bit */
#define UART_LCR_DLAB   0x80u  /* expose the divisor latch at offsets 0/1 */
#define UART_FCR_ENABLE 0x01u
#define UART_FCR_CLR_RX 0x02u
#define UART_FCR_CLR_TX 0x04u
#define UART_LSR_DR     0x01u  /* data ready: RBR holds a byte */
#define UART_LSR_THRE   0x20u  /* THR empty: safe to write the next byte */

void uart_init(void);
void uart_putc(char c);
void uart_puts(const char *s);
/* Returns the next received byte, or -1 if none is waiting. */
int  uart_getc_nonblock(void);
bool uart_rx_ready(void);
/* Enable/disable the "received data available" interrupt. */
void uart_rx_irq_enable(bool enable);
/* Throw away any received bytes. */
void uart_rx_drain(void);
uint8_t uart_read_reg(uint32_t offset);
void uart_write_reg(uint32_t offset, uint8_t value);

#endif
