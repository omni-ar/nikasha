/*
 * Setu: the platform abstraction layer.
 *
 * Tests may use only this API (plus Pariksha's macros). Each platform
 * (qemu, model, rtl, ...) provides its own implementation, and the same
 * test source runs against all of them. That is the "write once, run on
 * every pre-silicon platform" contract this project is about.
 *
 * Time: on host platforms (model, rtl) simulated time advances only inside
 * Setu calls. "ticks" are platform units: model steps on `model`, clock
 * cycles on `rtl`. Tests pass generous tick budgets and never depend on
 * exact timing.
 */
#ifndef SETU_H
#define SETU_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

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

/* ---- platform ------------------------------------------------------------ */
/* Bring the platform up far enough for console output. */
void setu_init(void);
uint32_t setu_caps(void);
const char *setu_platform_name(void);
void setu_console_putc(char c);
/* End the run: 0 = pass. Never returns. */
void setu_exit(int code) __attribute__((noreturn));

/* ---- register access (front door: real bus transactions) ------------------ */
uint32_t setu_read32(uint32_t addr);
void setu_write32(uint32_t addr, uint32_t value);

/* ---- DMA engine (CAP_DMA) ------------------------------------------------- */
/* Base address of Vahini's register window. */
uint32_t setu_dma_base(void);
/* Put the engine back into its reset state (memory is not touched). */
void setu_dma_reset(void);
/* Current level of the engine's interrupt line. */
bool setu_irq_pending(void);
/* Wait until the interrupt line is high; false on timeout (ticks). */
bool setu_wait_irq(uint32_t timeout_ticks);
/* Let platform time pass. */
void setu_delay(uint32_t ticks);

/* ---- memory the DMA engine can reach -------------------------------------- */
/* A window tests may use for buffers and descriptors. */
uint32_t setu_mem_base(void);
uint32_t setu_mem_size(void);
/* Backdoor access: no bus transaction, no timing, used to set up inputs
 * and check results without disturbing what is being tested. */
void setu_mem_write(uint32_t addr, const void *buf, uint32_t n);
void setu_mem_read(uint32_t addr, void *buf, uint32_t n);
/* A word address whose bus accesses return an error, or 0 if this
 * platform cannot inject bus errors. */
uint32_t setu_mem_error_addr(void);

#ifdef __cplusplus
}
#endif

#endif
