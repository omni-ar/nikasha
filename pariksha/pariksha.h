/*
 * Pariksha: test registration, assertions and result reporting.
 *
 *   TEST(dma_single_4_bytes, CAP_DMA) {
 *       CHECK_EQ(setu_read32(ID), 0x56484E31);
 *   }
 *
 * TEST() puts a pointer to a descriptor into the `pariksha_tests` linker
 * section. The runner walks that section, so adding a test never means
 * editing a central list, and a test that isn't linked can't be "run".
 *
 * Output is one machine-parseable line per test:
 *   PARIKSHA RESULT <name> PASS|FAIL|SKIP <detail>
 */
#ifndef PARIKSHA_H
#define PARIKSHA_H

#include <stdint.h>
#include "setu.h"

typedef struct {
    const char *name;
    uint32_t caps;           /* capabilities the test needs */
    void (*fn)(void);
    const char *file;
    int line;
} pariksha_test_t;

/* A pointer (not the struct) goes into the section: every entry is then
 * exactly one pointer wide, so the section is a gap-free array on any ABI. */
#define TEST(name_, caps_)                                                       \
    static void pariksha_body_##name_(void);                                     \
    static const pariksha_test_t pariksha_desc_##name_ = {                       \
        #name_, (caps_), pariksha_body_##name_, __FILE__, __LINE__ };            \
    static const pariksha_test_t *const pariksha_ptr_##name_                     \
        __attribute__((used, section("pariksha_tests"), aligned(sizeof(void *)))) \
        = &pariksha_desc_##name_;                                                \
    static void pariksha_body_##name_(void)

/* Failure ends the test immediately (`return`): later steps usually depend
 * on earlier ones, and running on after a failure just adds noise. */
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            pariksha_fail(__FILE__, __LINE__, "CHECK(" #cond ")");               \
            return;                                                              \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        uint64_t pk_a_ = (uint64_t)(a), pk_b_ = (uint64_t)(b);                   \
        if (pk_a_ != pk_b_) {                                                    \
            pariksha_fail_eq(__FILE__, __LINE__, #a, #b, pk_a_, pk_b_);          \
            return;                                                              \
        }                                                                        \
    } while (0)

/* Runtime skip, for conditions a capability bit can't express. */
#define SKIP(reason)                                                             \
    do {                                                                         \
        pariksha_skip(reason);                                                   \
        return;                                                                  \
    } while (0)

void pariksha_fail(const char *file, int line, const char *expr);
void pariksha_fail_eq(const char *file, int line, const char *ea, const char *eb,
                      uint64_t a, uint64_t b);
void pariksha_skip(const char *reason);

/* Ask the host runner to type `text` into the console (needs CAP_UART_RX). */
void pariksha_host_send(const char *text);

/* Minimal printf to the Setu console: %s %c %d %u %x %p, width/zero-pad
 * (e.g. %08x), and the l / ll length modifiers.
 * No format(printf) attribute: uint32_t is `unsigned long` on riscv-elf
 * but `unsigned int` on x86-64 Linux, so a %x that is right on one target
 * warns on the other. Pass 32-bit values as plain %x / %u (both are
 * 32 bits wide on every target here) and 64-bit values with %llx. */
void pk_printf(const char *fmt, ...);

/* Run every registered test; returns 0 if none failed. */
int pariksha_run_all(void);

#endif
