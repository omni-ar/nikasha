/*
 * Phase 0 toolchain smoke test.
 *
 * Proves three things before any real code exists: the cross compiler
 * produces an RV32 ELF, QEMU boots it at 0x8000_0000, and the SiFive test
 * finisher turns a pass/fail into QEMU's process exit code. That exit-code
 * path is what every later test result travels through.
 *
 * Temporary: removed once Mula's real start.S exists (Phase 1).
 *
 * Built twice: normally (must exit 0) and with -DSMOKE_FAIL (must exit 1).
 * The failing build is the negative control: if it ever "passes", the
 * harness cannot detect failure and every green result is meaningless.
 */

/* QEMU virt maps the SiFive test device here; a 32-bit write ends the VM. */
#define SIFIVE_TEST_BASE  0x00100000
/* 0x5555 = pass: QEMU exits with status 0. */
#define FINISHER_PASS     0x5555
/* (code << 16) | 0x3333 = fail: QEMU exits with status `code`. */
#define FINISHER_FAIL     0x3333

    .section .text.init, "ax"
    .globl _start
_start:
    li   t0, SIFIVE_TEST_BASE
#ifdef SMOKE_FAIL
    li   t1, (1 << 16) | FINISHER_FAIL
#else
    li   t1, FINISHER_PASS
#endif
    sw   t1, 0(t0)
    /* Unreachable if the finisher works; spinning lets the host timeout
     * catch a broken finisher instead of falling into random memory. */
1:  j    1b
