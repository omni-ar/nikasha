/*
 * M-mode trap tests: trigger each exception on purpose and check that the
 * handler saw the right mcause, mepc and mtval, then resumed correctly.
 *
 * Each trigger is inline asm with a local label on the faulting
 * instruction, so the test knows the exact address mepc must hold.
 * `.option norvc` pins an instruction to its 32-bit encoding where the
 * test depends on the length.
 */
#include "pariksha.h"
#include "mula/csr.h"
#include "mula/trap.h"

/* csrrw x0, cycle, x0: writing the read-only cycle CSR is illegal. Raw
 * encoding, so the assembler can't reject or rewrite it. */
#define ILLEGAL_32 0xc0001073u

TEST(trap_illegal_instruction_32bit, CAP_TRAPS)
{
    uint32_t addr;
    mula_trap_expect();
    __asm__ volatile(".option push\n.option norvc\n"
                     "la %0, 1f\n"
                     "1: .4byte 0xc0001073\n"
                     ".option pop" : "=&r"(addr) :: "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 1);
    CHECK_EQ(mula_last_trap.cause, EXC_ILLEGAL_INSN);
    CHECK_EQ(mula_last_trap.epc, addr);
    /* QEMU reports the offending instruction bits in mtval (the spec also
     * allows 0); a debugger relies on this to show what failed. */
    CHECK_EQ(mula_last_trap.tval, ILLEGAL_32);
    CHECK_EQ(mula_last_trap.insn_len, 4);
}

/* 0x0000 is defined as illegal in the compressed encoding space, so the
 * handler must skip 2 bytes, not 4, to resume at the next instruction. */
TEST(trap_illegal_instruction_16bit, CAP_TRAPS)
{
    uint32_t addr, after = 0;
    mula_trap_expect();
    __asm__ volatile("la %0, 1f\n"
                     "1: .2byte 0x0000\n"
                     "li %1, 0x1234" : "=&r"(addr), "=&r"(after) :: "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 1);
    CHECK_EQ(mula_last_trap.cause, EXC_ILLEGAL_INSN);
    CHECK_EQ(mula_last_trap.epc, addr);
    CHECK_EQ(mula_last_trap.insn_len, 2);
    /* The instruction right after the 2-byte one really ran. */
    CHECK_EQ(after, 0x1234);
}

TEST(trap_ecall_from_m_mode, CAP_TRAPS)
{
    uint32_t addr;
    mula_trap_expect();
    __asm__ volatile(".option push\n.option norvc\n"
                     "la %0, 1f\n"
                     "1: ecall\n"
                     ".option pop" : "=&r"(addr) :: "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 1);
    /* 11 = ecall from M-mode (an exception: mcause top bit clear). */
    CHECK_EQ(mula_last_trap.cause, EXC_ECALL_M);
    CHECK_EQ(mula_last_trap.epc, addr);
    CHECK_EQ(mula_last_trap.insn_len, 4);
}

TEST(trap_ebreak_32bit, CAP_TRAPS)
{
    uint32_t addr;
    mula_trap_expect();
    __asm__ volatile(".option push\n.option norvc\n"
                     "la %0, 1f\n"
                     "1: ebreak\n"
                     ".option pop" : "=&r"(addr) :: "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 1);
    CHECK_EQ(mula_last_trap.cause, EXC_BREAKPOINT);
    CHECK_EQ(mula_last_trap.epc, addr);
    CHECK_EQ(mula_last_trap.insn_len, 4);
}

TEST(trap_ebreak_compressed, CAP_TRAPS)
{
    uint32_t addr;
    mula_trap_expect();
    __asm__ volatile("la %0, 1f\n"
                     "1: c.ebreak" : "=&r"(addr) :: "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 1);
    CHECK_EQ(mula_last_trap.cause, EXC_BREAKPOINT);
    CHECK_EQ(mula_last_trap.epc, addr);
    CHECK_EQ(mula_last_trap.insn_len, 2);
}

static volatile uint32_t words[4] = { 0x33221100u, 0x77665544u, 0xBBAA9988u, 0xFFEEDDCCu };

/* QEMU 8.2 does NOT trap on misaligned ordinary loads/stores: it performs
 * them (the spec allows either). So the check is that the data is right,
 * in little-endian byte order, and that no trap was taken. */
TEST(trap_misaligned_load_store_handled_by_platform, CAP_TRAPS)
{
    uint32_t v;
    uintptr_t p = (uintptr_t)&words[0] + 1;
    words[0] = 0x33221100u;
    words[1] = 0x77665544u;
    mula_trap_expect();
    __asm__ volatile("lw %0, 0(%1)" : "=r"(v) : "r"(p) : "memory");
    __asm__ volatile("sw %0, 2(%1)" :: "r"(0xdeadbeefu), "r"((uintptr_t)&words[0]) : "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 0);
    CHECK_EQ(v, 0x44332211u);
    CHECK_EQ(words[0], 0xbeef1100u);
    CHECK_EQ(words[1], 0x7766deadu);
}

/* Atomics must be naturally aligned, so a misaligned AMO does trap, which
 * exercises the address-misaligned path with mtval = the bad address.
 * The privileged spec's cause table lists AMOs under cause 6
 * (store/AMO address misaligned); QEMU 8.2.2 reports cause 4 (load address
 * misaligned). Either is accepted; docs/DESIGN.md records the discrepancy. */
TEST(trap_misaligned_amo, CAP_TRAPS)
{
#if !defined(__riscv_atomic)
    /* Built without the A extension (Ibex is RV32IMC): no AMO to test. */
    SKIP("no A extension in this build");
#else
    uint32_t addr, old;
    uintptr_t p = (uintptr_t)&words[2] + 2;
    mula_trap_expect();
    __asm__ volatile("la %0, 1f\n"
                     "1: amoadd.w %1, %2, (%3)"
                     : "=&r"(addr), "=&r"(old) : "r"(1u), "r"(p) : "memory");
    mula_trap_expect_clear();
    CHECK_EQ(mula_last_trap.count, 1);
    CHECK(mula_last_trap.cause == EXC_STORE_MISALIGNED ||
          mula_last_trap.cause == EXC_LOAD_MISALIGNED);
    CHECK_EQ(mula_last_trap.epc, addr);
    CHECK_EQ(mula_last_trap.tval, p);
    /* The faulting AMO must not have modified memory. */
    CHECK_EQ(words[2], 0xBBAA9988u);
#endif
}

/* A trap is invisible to the interrupted code: every register must come
 * back unchanged. Load known values into the temporaries and argument
 * registers, trap, and read them back. trap_entry.S poisons these
 * registers before calling C, so a missing restore always shows up. */
TEST(trap_preserves_registers, CAP_TRAPS)
{
    uint32_t out[14];
    mula_trap_expect();
    __asm__ volatile(
        "li t0, 0x10101010\n li t1, 0x21212121\n li t2, 0x32323232\n"
        "li t3, 0x43434343\n li t4, 0x54545454\n li t5, 0x65656565\n"
        "li t6, 0x76767676\n"
        "li a1, 0x81818181\n li a2, 0x92929292\n li a3, 0xa3a3a3a3\n"
        "li a4, 0xb4b4b4b4\n li a5, 0xc5c5c5c5\n li a6, 0xd6d6d6d6\n"
        "li a7, 0xe7e7e7e7\n"
        "ecall\n"
        "sw t0, 0(%0)\n sw t1, 4(%0)\n sw t2, 8(%0)\n sw t3, 12(%0)\n"
        "sw t4, 16(%0)\n sw t5, 20(%0)\n sw t6, 24(%0)\n"
        "sw a1, 28(%0)\n sw a2, 32(%0)\n sw a3, 36(%0)\n sw a4, 40(%0)\n"
        "sw a5, 44(%0)\n sw a6, 48(%0)\n sw a7, 52(%0)\n"
        :: "r"(out)
        : "t0", "t1", "t2", "t3", "t4", "t5", "t6",
          "a1", "a2", "a3", "a4", "a5", "a6", "a7", "memory");
    mula_trap_expect_clear();
    static const uint32_t expect[14] = {
        0x10101010u, 0x21212121u, 0x32323232u, 0x43434343u, 0x54545454u,
        0x65656565u, 0x76767676u, 0x81818181u, 0x92929292u, 0xa3a3a3a3u,
        0xb4b4b4b4u, 0xc5c5c5c5u, 0xd6d6d6d6u, 0xe7e7e7e7u };
    CHECK_EQ(mula_last_trap.count, 1);
    for (unsigned i = 0; i < 14; i++)
        CHECK_EQ(out[i], expect[i]);
}

/* Trap entry must clear mstatus.MIE and mret must restore it from MPIE.
 * With MIE set before an ecall, it must still be set afterwards. */
TEST(trap_mret_restores_mie, CAP_TRAPS)
{
    csr_write(mie, 0);                 /* no interrupt sources enabled */
    csr_set(mstatus, MSTATUS_MIE);
    mula_trap_expect();
    __asm__ volatile("ecall" ::: "memory");
    mula_trap_expect_clear();
    uint32_t status = csr_read(mstatus);
    csr_clear(mstatus, MSTATUS_MIE);
    CHECK_EQ(mula_last_trap.count, 1);
    CHECK(status & MSTATUS_MIE);
}
