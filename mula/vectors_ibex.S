/*
 * Trap vector table for Ibex.
 *
 * Ibex only implements vectored mtvec: exceptions enter at the table base,
 * interrupt N enters at base + 4*N, and the base must be 256-byte aligned.
 * Every entry jumps to the same Mula entry, which decodes mcause itself,
 * so traps behave exactly as with QEMU's direct-mode mtvec.
 *
 * The linker script places this at the start of RAM; Ibex's reset vector
 * (boot address + 0x80) follows right after the 32 entries.
 */
    .section .vectors, "ax"
    .option push
    .option norvc                  /* every entry exactly 4 bytes */
    /* No .align here: on RISC-V an .align in code reserves worst-case nop
     * padding for linker relaxation to trim later, which pushed the table
     * past the reset vector at +0x80. Instead the linker script places
     * .vectors first, at the RAM base, and ASSERTs the 256-byte alignment. */
    .option norelax
    .globl mula_vectors
mula_vectors:
    .rept 32
    j       mula_trap_entry
    .endr
    .option pop
