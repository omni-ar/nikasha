/* Mula: miscellaneous runtime entry points. */
#ifndef MULA_H
#define MULA_H

#include <stdint.h>

/* End the simulation: 0 = pass, anything else = fail with that status.
 * On QEMU this writes the SiFive test finisher and never returns. */
void mula_exit(int code) __attribute__((noreturn));

/* Diagnostic output that needs no formatting library (used on fatal paths). */
void mula_put_hex32(uint32_t v);

#endif
