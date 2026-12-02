/*
 * Memory map of QEMU's `virt` RISC-V machine (QEMU 8.2, hw/riscv/virt.c).
 * Every address Mula touches comes from here, so porting to another
 * board means changing this file, not hunting through drivers.
 */
#ifndef MULA_PLATFORM_VIRT_H
#define MULA_PLATFORM_VIRT_H

/* SiFive test finisher: a write ends the VM with a chosen exit status. */
#define VIRT_TEST_BASE      0x00100000u
/* CLINT: per-hart software interrupts and the machine timer. */
#define VIRT_CLINT_BASE     0x02000000u
/* PLIC: routes device interrupt lines to hart contexts. */
#define VIRT_PLIC_BASE      0x0C000000u
/* First NS16550A UART: the console. */
#define VIRT_UART0_BASE     0x10000000u
/* DRAM starts here; QEMU loads our ELF here and resets into it with -bios none. */
#define VIRT_DRAM_BASE      0x80000000u
#define VIRT_DRAM_SIZE      (128u * 1024u * 1024u)   /* QEMU default -m 128M */

/* PLIC source number wired to UART0 on virt. */
#define VIRT_UART0_IRQ      10u
/* PLIC context 0 is hart 0 in M-mode (context 1 is hart 0 in S-mode). */
#define VIRT_PLIC_CTX_M0    0u
/* mtime ticks at the device-tree "timebase-frequency": 10 MHz on virt. */
#define VIRT_TIMEBASE_HZ    10000000u

#endif
