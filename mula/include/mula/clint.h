/* CLINT: the machine timer (mtime / mtimecmp) for hart 0. */
#ifndef MULA_CLINT_H
#define MULA_CLINT_H

#include <stdint.h>

#define CLINT_MTIMECMP0  0x4000u   /* hart 0 compare register (64-bit) */
#define CLINT_MTIME      0xBFF8u   /* free-running counter (64-bit) */

uint64_t clint_mtime(void);
void clint_set_mtimecmp(uint64_t when);
/* Push the compare value as far out as possible: no timer interrupt. */
void clint_timer_disarm(void);
/* Busy-wait. Uses mtime, so it works with interrupts off. */
void clint_delay_us(uint32_t us);
uint64_t clint_us_to_ticks(uint32_t us);

#endif
