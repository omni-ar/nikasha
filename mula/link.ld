/*
 * Mula linker script for QEMU virt (RV32, bare metal).
 *
 * QEMU's -kernel loads every loadable ELF segment straight into RAM at its
 * link address, so here the load address (LMA) and run address (VMA) of
 * .data are the same and start.S's copy loop is skipped. The loop stays for
 * targets that boot from ROM, where .data must be copied into RAM.
 */

OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
    /* QEMU virt DRAM: starts at 0x8000_0000, 128 MiB by default. */
    RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 128M
}

/* One hart, one stack. Big enough for printf plus a nested trap frame. */
STACK_SIZE = 16K;

SECTIONS
{
    /* Code. .text.init (start.S) goes first so _start is exactly at the
     * reset address 0x8000_0000, where QEMU jumps with -bios none. */
    .text : {
        KEEP(*(.text.init))
        *(.text.trap)
        *(.text .text.*)
    } > RAM

    /* Read-only data: string literals, const tables. */
    .rodata : ALIGN(4) {
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
    } > RAM

    /* Pariksha's test registry: TEST() places one pointer per test here.
     * KEEP stops the linker discarding entries nothing references by name;
     * the start/stop symbols let the runner walk the list as an array. */
    pariksha_tests : ALIGN(4) {
        __start_pariksha_tests = .;
        KEEP(*(pariksha_tests))
        __stop_pariksha_tests = .;
    } > RAM

    /* Initialised data. __global_pointer$ sits 2 KiB into the small-data
     * area so gp-relative loads/stores (12-bit signed offset) reach
     * +/- 2 KiB around it; the linker relaxes accesses in range to one
     * instruction. */
    .data : ALIGN(4) {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(8);
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.*)
        . = ALIGN(4);
        __data_end = .;
    } > RAM
    /* Where .data's initial values are stored in the image (same as
     * __data_start here; different on a ROM target). */
    __data_load = LOADADDR(.data);

    /* Zero-initialised data. NOLOAD: takes no space in the ELF; start.S
     * clears it, because C promises statics start at zero. Page tables and
     * other aligned buffers land here too. */
    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM

    /* Stack grows down from __stack_top. 16-byte aligned: the RISC-V
     * calling convention requires sp to be 16-byte aligned at calls. */
    .stack (NOLOAD) : ALIGN(16) {
        . += STACK_SIZE;
        __stack_top = .;
    } > RAM

    /* Unwind tables and compiler notes are useless without an OS. */
    /DISCARD/ : {
        *(.eh_frame .eh_frame_hdr)
        *(.comment)
        *(.note .note.*)
    }
}
