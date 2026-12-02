/*
 * NS16550A register-level checks. Polled transmit is exercised by every
 * line of output; receive via interrupt is covered in test_plic.c.
 */
#include "pariksha.h"
#include "mula/uart.h"

/* The scratch register has no side effects, so a write/read-back proves
 * the MMIO path (address decode, byte width, volatile access) end to end. */
TEST(uart_scratch_register_roundtrip, CAP_UART)
{
    uart_write_reg(UART_SCR, 0xA5);
    CHECK_EQ(uart_read_reg(UART_SCR), 0xA5);
    uart_write_reg(UART_SCR, 0x5A);
    CHECK_EQ(uart_read_reg(UART_SCR), 0x5A);
}

/* DLAB banks the divisor latch over THR/IER: with DLAB=1 offset 0 is DLL,
 * not the transmit register. Read the divisor back, then restore 8N1. */
TEST(uart_divisor_latch_banking, CAP_UART)
{
    uart_write_reg(UART_LCR, UART_LCR_DLAB | UART_LCR_8N1);
    uart_write_reg(UART_DLL, 0x0C);
    uart_write_reg(UART_DLM, 0x00);
    uint8_t dll = uart_read_reg(UART_DLL);
    uint8_t lcr = uart_read_reg(UART_LCR);
    uart_write_reg(UART_DLL, 0x01);          /* restore divisor 1 */
    uart_write_reg(UART_LCR, UART_LCR_8N1);  /* DLAB=0: back to THR/IER */
    CHECK_EQ(dll, 0x0C);
    CHECK_EQ(lcr, UART_LCR_DLAB | UART_LCR_8N1);
    CHECK_EQ(uart_read_reg(UART_LCR), UART_LCR_8N1);
}

/* After output drains, LSR.THRE must report the transmitter ready, or the
 * polled putc would spin forever. */
TEST(uart_lsr_reports_tx_ready, CAP_UART)
{
    unsigned spins = 0;
    while (!(uart_read_reg(UART_LSR) & UART_LSR_THRE) && spins < 1000000u)
        spins++;
    CHECK(uart_read_reg(UART_LSR) & UART_LSR_THRE);
}
