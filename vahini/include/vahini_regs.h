/*
 * Vahini v1 register map (docs/VAHINI_SPEC.md, sections 2-4).
 * Shared by the tests, the Pratibimba model and the testbench, so all of
 * them use the same offsets and bit positions.
 */
#ifndef VAHINI_REGS_H
#define VAHINI_REGS_H

#define VAHINI_ID          0x00u
#define VAHINI_CTRL        0x04u
#define VAHINI_STATUS      0x08u
#define VAHINI_SRC         0x0Cu
#define VAHINI_DST         0x10u
#define VAHINI_LEN         0x14u
#define VAHINI_DESC_PTR    0x18u
#define VAHINI_BYTES_DONE  0x1Cu

#define VAHINI_ID_VALUE    0x56484E31u     /* "VHN1" */

#define VAHINI_CTRL_START  (1u << 0)
#define VAHINI_CTRL_IRQ_EN (1u << 1)
#define VAHINI_CTRL_MODE   (1u << 2)
#define VAHINI_CTRL_ABORT  (1u << 3)

#define VAHINI_ST_BUSY     (1u << 0)
#define VAHINI_ST_DONE     (1u << 1)
#define VAHINI_ST_ERR      (1u << 2)
#define VAHINI_ST_CODE(s)  (((s) >> 4) & 0xFu)

#define VAHINI_ERR_ALIGN   1u
#define VAHINI_ERR_LEN     2u
#define VAHINI_ERR_BUS     3u
#define VAHINI_ERR_DESC    4u
#define VAHINI_ERR_ABORT   5u

/* Descriptor word 3 flags. */
#define VAHINI_DESC_LAST   (1u << 0)
#define VAHINI_DESC_IRQ    (1u << 1)

#endif
