# Interview notes

Written so each topic can be explained out loud in a minute or two, with a pointer to the exact code in this repo that shows it. Sections are added as each phase lands.

---

## 1. `volatile`, MMIO, and read-modify-write hazards

**MMIO** means a device's registers appear at physical addresses, so a load or store to that address talks to the device, not to RAM. On QEMU `virt` the UART is at `0x1000_0000`, the CLINT at `0x0200_0000` and the PLIC at `0x0C00_0000` ([platform_virt.h](../mula/include/mula/platform_virt.h)).

**Why `volatile`:** the compiler assumes memory only changes when the program writes it. For a device register that's false, and side effects matter:
- polling `LSR` in a loop: without `volatile` the compiler can read it once and spin forever;
- reading `RBR` pops a byte from the FIFO, so it must happen exactly as many times as written;
- two writes to the same register (like the three `mtimecmp` writes) must not be merged into one.

`volatile` forces every access to happen, in program order, at the declared width. All device access in this repo goes through [mmio.h](../mula/include/mula/mmio.h).

**What `volatile` does NOT do:** it doesn't make an access atomic, and it doesn't order accesses against other cores or DMA. That needs fences (`fence` on RISC-V).

**Read-modify-write hazard:** `reg = (reg & ~mask) | bits` is three steps: read, modify, write. If an interrupt handler writes the same register between the read and the write, its update is overwritten and lost. Fixes: disable interrupts around the RMW, use hardware set/clear registers (`csrs`/`csrc` do this atomically for CSRs), or make sure only one context ever touches the register. In this repo, `plic_enable` and `uart_rx_irq_enable` are RMWs that only run from thread context, and the comments say so.

## 2. The trap flow: `mtvec`, `mcause`, `mepc`, `mret`

What the **hardware** does when a trap happens in M-mode:
1. `mepc` ← pc of the trapping instruction (exception) or the next instruction to run (interrupt)
2. `mcause` ← the reason; bit 31 = 1 means interrupt
3. `mtval` ← extra information: faulting address, or the instruction bits for an illegal instruction
4. `mstatus.MPIE` ← `MIE`, then `MIE` ← 0 (so the handler isn't interrupted); `MPP` ← previous privilege
5. pc ← `mtvec` (direct mode: always the same address)

What the **software** does ([trap_entry.S](../mula/trap_entry.S), [trap.c](../mula/trap.c)):
1. save all registers into a frame on the stack (the interrupted code never had a chance to save anything)
2. call C with the frame; decode `mcause`
3. for an **exception**, advance `mepc` past the faulting instruction by its length (2 or 4: low bits `11` = 32-bit), or it faults again forever; for an **interrupt**, leave `mepc` alone
4. restore the registers, write `mepc`/`mstatus` back, then `mret`: pc ← `mepc`, privilege ← `MPP`, `MIE` ← `MPIE`

**Story worth telling:** the register-preservation test first passed even with a missing restore, because the handler happened not to use that register. The fix was to poison caller-saved registers in the entry path. A mutation check found it (DESIGN.md D10).

## 3. Interrupt enable layers

For a **timer** interrupt to be taken, all three must be true:
- `mip.MTIP`: pending (CLINT: `mtime >= mtimecmp`)
- `mie.MTIE`: this interrupt type enabled
- `mstatus.MIE`: interrupts globally enabled (in M-mode)

For an **external** (device) interrupt there's a PLIC in front:
- device asserts its line → PLIC **gateway** turns it into a pending request
- source **priority** must be > the context's **threshold**, and the source must be **enabled** for that context
- PLIC asserts `mip.MEIP` → needs `mie.MEIE` → needs `mstatus.MIE`
- handler **claims** (read: returns the source ID and blocks it from re-pending), services the device (drain the UART), **completes** (write the ID back to re-open the gateway)

The tests remove one layer at a time ([test_timer.c](../tests/platform/test_timer.c), [test_plic.c](../tests/platform/test_plic.c)).

**`wfi` subtlety:** `wfi` wakes when an interrupt is pending *and enabled in `mie`*, even if `mstatus.MIE` is 0. It then continues without taking the trap. That's how an idle loop sleeps without racing the interrupt it's waiting for (`timer_wfi_wakes_with_global_mie_off`).

## 4. CLINT vs PLIC

| | CLINT | PLIC |
|---|---|---|
| What | core-local: timer and software interrupts | platform-level: device interrupts |
| Per hart? | yes, each hart has its own `mtimecmp` and `msip` | shared; routes sources to hart *contexts* |
| Shows up as | `mip.MTIP`, `mip.MSIP` | `mip.MEIP` (`SEIP` for S-mode contexts) |
| Priority/threshold | none | yes |
| Acknowledge | move `mtimecmp` forward (MTIP is level, read-only) | claim/complete |

**The 64-bit-on-RV32 traps:**
- reading `mtime` needs hi/lo/hi with a retry, or a low-half wrap gives an answer off by 2^32;
- writing `mtimecmp` as two halves passes through a mixed value. If that value is in the past, a spurious interrupt fires. The safe sequence is low = all-ones, then high, then low. `timer_mtimecmp_update_never_glitches` builds exactly the bad case, and it was added because a mutant survived without it (DESIGN.md D14).

## 5. Sv32 page walk and page faults

Virtual address = `VPN[1]` (10 bits) | `VPN[0]` (10 bits) | offset (12 bits).
1. `satp.PPN` × 4096 = root table address; read PTE = root[`VPN[1]`]
2. `V` = 0 → **page fault**
3. `R` or `X` set → leaf: a 4 MiB **megapage** (its `PPN[0]` must be 0, or it's a misaligned-superpage fault)
4. otherwise it points to a level-0 table: read PTE = table[`VPN[0]`]; `V` = 0 or not a leaf → **page fault**
5. check permissions: `R`/`W`/`X`, `U` vs current mode, `A`/`D`; any failure → **page fault**
6. physical address = `PPN` × 4096 + offset

The fault type follows the access: instruction fetch 12, load 13, store/AMO 15. `stval` (or `mtval`) = the faulting **virtual** address, and `sepc` = the instruction. The tests check all three ([test_mmu.c](../tests/platform/test_mmu.c)). After writing `satp`, `sfence.vma` flushes stale TLB entries.

**M-mode is never translated**, which is why the MMU tests drop to S-mode via `mula_run_in_smode`.

## 6. What happens before `main`

[link.ld](../mula/link.ld) decides *where* everything lives; [start.S](../mula/start.S) makes it valid:
1. park every hart except hart 0
2. `gp` ← `__global_pointer$` (with relaxation **off**, or the `la` itself would be rewritten to use the not-yet-set `gp`)
3. `sp` ← `__stack_top` (16-byte aligned, as the ABI requires)
4. `mtvec` ← trap entry (before anything can fault)
5. `mie` ← 0
6. zero `.bss` (C promises zero-initialised statics)
7. copy `.data` from its load address if that differs from its run address (ROM boot; under QEMU `-kernel` they're equal, so it's skipped)
8. PMP: one NAPOT entry for all memory, or S-mode can't access anything
9. `call main`; its return value goes to the finisher, which becomes QEMU's exit code

Linker script sections: `.text` (with `.text.init` first so `_start` sits exactly at `0x8000_0000`), `.rodata`, `pariksha_tests` (the test registry, `KEEP` so the linker can't discard it), `.data` (+ `.sdata` near `gp`), `.bss` (NOLOAD, zeroed by start.S), `.stack`.

---

## Quizzes

### Phase 0

1. Why does the smoke test include a deliberately failing build? What could go wrong without anyone noticing if it didn't?
2. If the compiler picked an rv64 libgcc for our rv32 build, what would break, and how does `check-env.sh` catch it?
3. With `-bios none`, where does our code have to be placed, and in which privilege mode does it start?
4. What 32-bit value do you write to `0x0010_0000` to make QEMU exit with code 3? Why is QEMU wrapped in `timeout`?
5. Why pin exact versions instead of minimums? And why does cocotb run on Icarus here, not Verilator?

<details><summary>Answers</summary>

1. To prove the failure path works. A harness that always reports success (a broken exit path, a runner that ignores exit codes) looks exactly like a working one when every test passes. Only a planted failure tells them apart.
2. The link would fail with an ABI/ISA mismatch, or with undefined references like `__udivdi3` resolving to the wrong object. `check-env.sh` links a 64-bit division for rv32 (which needs libgcc's `__udivdi3`) and checks the selected multilib directory is `rv32imac/ilp32`.
3. At `0x8000_0000`, the start of DRAM where QEMU jumps after reset, in M-mode, the highest privilege. No firmware runs first.
4. `(3 << 16) | 0x3333 = 0x00033333`. `timeout` turns a guest that never reaches the finisher (a hang) into a failure, not a stuck CI job.
5. A result is only reproducible with the tools that produced it. Minimums allow silent drift. cocotb 2.1's Verilator glue doesn't compile against Verilator 5.020 (missing VPI functions), so cocotb uses Icarus. Verilator 5.020 still does lint and the C++ harness.
</details>

### Phase 1

1. A trap handler returns with `mepc` unchanged after an `ecall`. What happens, and what about a timer interrupt?
2. A timer is due (`mtime >= mtimecmp`), `mie.MTIE = 1`, `mstatus.MIE = 0`. Is the interrupt taken? What does `wfi` do in this state?
3. Why does the PLIC handler drain *all* bytes from the UART before completing?
4. An S-mode load from `0x4000_1000` faults. Which cause code, what's in `stval`, and why did it reach the S-mode handler and not M-mode?
5. Why must `la gp, __global_pointer$` in `start.S` be assembled with relaxation off?

<details><summary>Answers</summary>

1. After an `ecall`, `mepc` points at the `ecall` itself, so returning unchanged re-executes it: an infinite trap loop. For an interrupt, `mepc` already points at the instruction that hadn't run yet, so leaving it alone is correct.
2. Not taken: MTIP stays pending in `mip`. `wfi` wakes anyway, because wake-up only needs pending and enabled in `mie`, and execution continues after `wfi` without trapping.
3. The UART holds its interrupt line high while data is waiting. If a byte is left behind, the source becomes pending again right after complete, causing an extra interrupt. Leaving data in the FIFO can also lose bytes.
4. Cause 13 (load page fault). `stval` = `0x4000_1000`, the faulting virtual address. It reached S-mode because `medeleg` bit 13 delegates load page faults to S-mode. Without delegation every trap goes to M-mode.
5. Relaxation can rewrite an address computation into a single `gp`-relative instruction. For the instruction that *sets* `gp`, that would use `gp` before it has a value.
</details>
