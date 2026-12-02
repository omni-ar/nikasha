/*
 * Board selection. Mula's core code (startup, traps, exit) is the same on
 * every RISC-V platform; only where the console and the finisher live
 * changes. Build with -DMULA_BOARD_IBEX for the Ibex system, otherwise
 * QEMU virt.
 */
#ifndef MULA_BOARD_H
#define MULA_BOARD_H

#if defined(MULA_BOARD_IBEX)
#include "mula/platform_ibex.h"
#define MULA_FINISHER_ADDR  IBEX_SIM_FINISH
#else
#include "mula/platform_virt.h"
#define MULA_FINISHER_ADDR  VIRT_TEST_BASE
#endif

/* Polled, always-works character output (fatal paths use it). Each board
 * provides it: board_virt.c (NS16550A) or board_ibex.c (sim console). */
void mula_console_putc(char c);
void mula_console_puts(const char *s);

#endif
