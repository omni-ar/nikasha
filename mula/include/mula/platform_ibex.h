/*
 * Memory map of the Nikasha Ibex system (harness/ibex/rtl/nikasha_ibex_system.sv).
 */
#ifndef MULA_PLATFORM_IBEX_H
#define MULA_PLATFORM_IBEX_H

/* RAM: 1 MiB. Ibex resets to boot_addr + 0x80. */
#define IBEX_RAM_BASE        0x00100000u
#define IBEX_RAM_SIZE        0x00100000u
/* Simulation control block. */
#define IBEX_SIM_CONSOLE     0x00020000u   /* write: one character out */
#define IBEX_SIM_DMA_RESET   0x00020004u   /* write: pulse Vahini's reset */
#define IBEX_SIM_FINISH      0x00020008u   /* write: end the run (QEMU finisher encoding) */
/* Vahini register window (APB bridge). */
#define IBEX_DMA_BASE        0x00030000u
/* Vahini's interrupt is Ibex fast interrupt 0: mip/mie bit 16. */
#define IBEX_DMA_IRQ_BIT     (1u << 16)

#endif
