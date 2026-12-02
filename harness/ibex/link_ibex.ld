/*
 * Mula linker script for the Nikasha Ibex system.
 *
 * Firmware lives in the first 512 KiB of RAM. The upper half is left for
 * DMA buffers (Setu's memory window starts at 0x0018_0000) and the end of
 * RAM (0x0020_0000) is where the bus-error address sits.
 */

OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x00100000, LENGTH = 512K
}

STACK_SIZE = 16K;

SECTIONS
{
    /* Vector table at the RAM base (mtvec needs 256-byte alignment), then
     * _start exactly at boot address + 0x80, where Ibex begins executing. */
    .text : {
        KEEP(*(.vectors))
        . = ORIGIN(RAM) + 0x80;
        KEEP(*(.text.init))
        *(.text.trap)
        *(.text .text.*)
    } > RAM

    .rodata : ALIGN(4) {
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
    } > RAM

    /* Pariksha's test registry (see mula/link.ld). */
    pariksha_tests : ALIGN(4) {
        __start_pariksha_tests = .;
        KEEP(*(pariksha_tests))
        __stop_pariksha_tests = .;
    } > RAM

    .data : ALIGN(4) {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(8);
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.*)
        . = ALIGN(4);
        __data_end = .;
    } > RAM
    __data_load = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM

    .stack (NOLOAD) : ALIGN(16) {
        . += STACK_SIZE;
        __stack_top = .;
    } > RAM

    /DISCARD/ : {
        *(.eh_frame .eh_frame_hdr)
        *(.comment)
        *(.note .note.*)
    }
}

/* Vectored mtvec ignores the low 8 bits of the table address. */
ASSERT((mula_vectors & 0xFF) == 0, "mula_vectors must be 256-byte aligned")
ASSERT(_start == ORIGIN(RAM) + 0x80, "_start must sit at the Ibex reset vector")
