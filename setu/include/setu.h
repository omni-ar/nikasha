/*
 * Setu: the platform abstraction layer.
 *
 * Tests may use only this API (plus Pariksha's macros). Each platform
 * (qemu, model, rtl, ...) provides its own implementation, and the same
 * test source runs against all of them. That is the "write once, run on
 * every pre-silicon platform" contract this project is about.
 */
#ifndef SETU_H
#define SETU_H

#include <stdint.h>

/* Capabilities. A platform declares what it has; a test declares what it
 * needs; the runner skips (and says why) when they don't match.
 * Console output is not a capability: every platform must provide it,
 * because results are reported through it. */
#define CAP_UART       (1u << 0)   /* an NS16550A-compatible UART (register-level tests) */
#define CAP_UART_RX    (1u << 1)   /* the UART receives bytes sent by the host runner */
#define CAP_TRAPS      (1u << 2)   /* RISC-V M-mode traps observable by tests */
#define CAP_TIMER_IRQ  (1u << 3)   /* CLINT machine timer interrupt */
#define CAP_PLIC       (1u << 4)   /* PLIC external interrupts */
#define CAP_MMU        (1u << 5)   /* Sv32 paging in S-mode */
#define CAP_DMA        (1u << 6)   /* a Vahini DMA engine is present */

/* Names for skip reasons, indexed by bit position. */
#define SETU_CAP_NAMES { "CAP_UART", "CAP_UART_RX", "CAP_TRAPS", "CAP_TIMER_IRQ", \
                         "CAP_PLIC", "CAP_MMU", "CAP_DMA" }
#define SETU_CAP_COUNT 7

/* Bring the platform up far enough for console output. */
void setu_init(void);
uint32_t setu_caps(void);
const char *setu_platform_name(void);
void setu_console_putc(char c);
/* End the run: 0 = pass. Never returns. */
void setu_exit(int code) __attribute__((noreturn));

#endif
