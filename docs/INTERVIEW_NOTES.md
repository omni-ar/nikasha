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

## 7. DMA basics, and what changes once caches exist

A **DMA engine** copies memory without the CPU touching each word. Software programs source, destination and length (or a chain of descriptors), starts it, and gets an interrupt or polls a status bit when it's done. The CPU is free while the copy runs.

Vahini ([vahini.v](../vahini/rtl/vahini.v)) is deliberately simple: one request outstanding at a time, word-aligned only, read one word, then write it. A real engine would pipeline several requests, use bursts, and handle byte alignment.

**Descriptor chains** let software queue several transfers in memory, as a linked list: `src, dst, len, next|flags`. That's how network cards and storage controllers work, using ring buffers of descriptors.

**Once caches exist** (Vahini has none, see README "what's not covered"):
- **CPU writes source data, then starts DMA:** the data may still be sitting in the CPU's cache, not in memory. Software must **clean (flush)** those lines first, or the engine reads stale memory.
- **DMA writes the destination, then the CPU reads it:** the CPU may hit old cached copies. Software must **invalidate** those lines (before the transfer, and often after) or it reads stale data.
- **Coherent interconnects** (snooping, ACE/CHI) make the hardware do this instead, at a cost in complexity.
- **Partial cache lines:** if a buffer shares a cache line with unrelated data, invalidating it can destroy that data. That's why DMA buffers are cache-line aligned.

## 8. APB timing

APB is a simple, non-pipelined register bus. One transfer takes at least two cycles:
1. **Setup phase:** `PSEL = 1`, `PENABLE = 0`, address, direction and write data are valid.
2. **Access phase:** `PENABLE = 1`. The transfer completes at the rising edge where `PREADY = 1`. A slave can insert wait states by holding `PREADY` low.

Read data must be valid during the access phase, when `PREADY` is high. `PSLVERR` reports an error at the same time. Vahini has zero wait states and never errors (spec C1); the harness's APB driver still waits on `PREADY` ([setu_rtl.cpp](../harness/verilator/setu_rtl.cpp)).

APB3 added `PREADY` and `PSLVERR` to the original APB. APB4 adds `PSTRB` (byte strobes) and `PPROT`.

**Request/grant (Vahini's memory side, Ibex style)** is different: `req` stays high until `gnt`; address and data must be stable meanwhile (back-pressure); each granted request later gets exactly one `rvalid` (latency). The harness checks this rule on every cycle.

## 9. Why the reference model is shared, not duplicated

Pratibimba is one C model used two ways: linked into the `model` platform, and loaded through `ctypes` by the cocotb scoreboard (Phase 3).

If the scoreboard had its own Python model, there would be three implementations of the spec (RTL, C model, Python model). The two models could drift, and a test could pass against one and fail against the other with nobody sure which is right. One model means one interpretation of the spec to keep in sync with [VAHINI_SPEC.md](VAHINI_SPEC.md).

The **model is transaction-level**: no clock, it advances one step (one word or one descriptor fetch) at a time. It defines *what* the result must be, not *when*. That's why the comparison is on final state (memory image, STATUS, ERR_CODE, BYTES_DONE), not on cycle-by-cycle signals.

**Writing the second implementation finds spec bugs.** Writing the model made me ask "which MODE does START use?", and the answer exposed a real RTL bug before the RTL ever ran (DESIGN.md D17).

## 10. Driver, monitor, scoreboard

In [sakshi/](../sakshi/):
- **Driver** turns intent into pin activity. [apb_driver.py](../sakshi/drivers/apb_driver.py) turns "write 0x5 to CTRL" into an APB setup and access phase. [mem_responder.py](../sakshi/drivers/mem_responder.py) is the driver on the memory side: it answers requests with seeded back-pressure, latency and error injection.
- **Monitor** only watches. [mem_monitor.py](../sakshi/monitors/mem_monitor.py) samples the memory port at each rising edge, checks the protocol (request stable until grant, one outstanding, aligned) and counts stalls. A monitor never drives anything, so it can't hide a bug by "helping".
- **Scoreboard** decides right or wrong. [scoreboard.py](../sakshi/scoreboard.py) replays each operation on Pratibimba and compares the whole memory window, STATUS, BYTES_DONE, CTRL and IRQ.

Keeping them separate means each can be reused and trusted on its own. The monitor would catch a broken responder, and the scoreboard doesn't care how stimulus was produced.

## 11. Constrained random vs directed

- **Directed** tests ([tests/dma/](../tests/dma/)) each check one specific, named behaviour: "abort mid-transfer reports progress". They are readable and good for corner cases you thought of.
- **Constrained random** ([stimulus.py](../sakshi/stimulus.py)) generates legal-but-random operations: random lengths per bucket, overlap, chain length, IRQ_EN, abort timing, bus errors, illegal programming, back-pressure. It finds combinations nobody thought to write, like an abort landing on the last word of a non-last descriptor whose IRQ flag is set.
- **Constraints** keep the randomness useful: addresses aligned and in range, descriptors kept apart from data, lengths drawn bucket-first so a 4-byte transfer isn't a 1-in-500 event.
- **Seeds** make random reproducible: every run prints its seed, and `--seed N` replays it exactly (checked: same cycle count).

Both are needed: directed tests prove the cases you know about, random finds the ones you don't, and coverage tells you whether random actually got there.

## 12. Coverage closure

Code coverage says which lines ran. **Functional coverage** says which *situations* happened: lengths in each bucket, each error code, IRQ_EN × outcome, abort early/middle/late, back-pressure none/light/heavy. The bins come from the spec and the plan ([COVERAGE_PLAN.md](COVERAGE_PLAN.md)), written before the testbench.

**Closure** means every bin is hit (here: 25/25, each at least once, in the 200-seed regression). When a bin stays empty, you either fix the constraints so the generator can reach it, write a directed test, or argue it's unreachable and document why.

Coverage here is sampled from *results* (what BYTES_DONE and the monitor say happened), not from what the generator *intended*, so it can't be closed by wishful stimulus.

## 13. Why mutation testing proves a testbench isn't vacuous

A testbench that passes might be checking nothing. Mutation testing plants a known bug and requires the testbench to fail. If it still passes, the testbench has a blind spot.

In this project:
- 7 RTL mutants ([vahini/mutants.md](../vahini/mutants.md)): all caught by Sakshi. `DONE_NO_W1C` first **survived** 200 seeds, because START clears DONE on its own and nothing ever W1C-cleared it. The fix was adding random W1C checks to the testbench, not deleting the mutant.
- 12 Mula mutants: all caught. Two first survived and exposed real test gaps: the register-restore gap (fixed by poisoning registers) and the `mtimecmp` glitch (fixed by a test that builds the bad case).

This is the same idea as Alaka's fault-injection checks: prove the checker can fail.

## 14. How this maps to NVIDIA's "test re-use across RTL, models, emulation and silicon"

| SoC test infrastructure | Nikasha |
|---|---|
| tests written once against a HAL | `tests/dma/*.c` against [setu.h](../setu/include/setu.h) |
| platforms: C model, RTL sim, emulation, FPGA, silicon | `model` (Pratibimba), `rtl` (Verilator), `qemu` (bare-metal RISC-V); emulation/FPGA/silicon not available |
| platform capabilities; skip with a reason, not silently | `CAP_*` bits; QEMU reports 25 DMA tests as `SKIP missing CAP_DMA` |
| register / memory / DMA access tools | `setu_read32/write32`, backdoor `setu_mem_*`, error injection |
| bare-metal tests, boot, interrupts | Mula: start.S, linker script, traps, CLINT, PLIC, Sv32 |
| golden model shared by tests and testbench | Pratibimba: static lib for `model`, shared lib for the cocotb scoreboard |
| results that machines can check | `PARIKSHA RESULT` lines, JUnit XML, every signal must agree |

The honest gaps: no emulator, FPGA or silicon; no caches; one small IP block, not an SoC.

## 15. Running the same tests as firmware on an RTL CPU (Ibex)

The `ibex` platform is the step from "the model and RTL agree" to "software on a real CPU drives the hardware". The same `tests/dma/*.c` compile to RV32IMC firmware. It runs on the lowRISC Ibex core (RTL, in Verilator), which talks to Vahini through a bus and an APB bridge ([nikasha_ibex_system.sv](../harness/ibex/rtl/nikasha_ibex_system.sv)).

What had to change, and what didn't:
- **Tests and Pariksha: nothing.** That's the point of Setu.
- **Setu:** a new backend ([setu_ibex.c](../setu/ibex/setu_ibex.c)). Register access becomes CPU loads/stores, IRQ sensing reads `mip`, bus errors come from an unmapped address.
- **Mula:** a board layer for the console and finisher, vectored `mtvec` (Ibex has no direct mode), and no PMP setup.
- **Capabilities:** Ibex has no S-mode, so the 6 MMU tests report `SKIP missing CAP_MMU`. They're not silently dropped.

**The bring-up bug worth telling** (DESIGN.md D26): every CSR access trapped as illegal. A debug print of Ibex internals showed the privilege level was U-mode *even during reset*. Ibex uses async resets plus a gated clock, and the harness held reset low from time zero. Verilator is 2-state, so there was no X→0 edge, the reset never fired, and every flop stayed 0, which here meant U-mode. The fix is to give reset a real falling edge. A 4-state simulator would have hidden this. The general lesson: **2-state simulators don't model "unknown at power-up", so reset sequences must create real edges.**

---

## Reading order (to explain the project end to end)

1. [README.md](../README.md): the idea, the platforms, the numbers
2. [docs/VAHINI_SPEC.md](VAHINI_SPEC.md): what the DMA engine must do, including the clarifications
3. [setu/include/setu.h](../setu/include/setu.h): the HAL contract and the capability bits
4. [pariksha/pariksha.h](../pariksha/pariksha.h) and [pariksha/pariksha.c](../pariksha/pariksha.c): how tests register, check and report
5. [tests/dma/test_dma_control.c](../tests/dma/test_dma_control.c): a test written once for every platform
6. [mula/link.ld](../mula/link.ld), [mula/start.S](../mula/start.S): what runs before `main`
7. [mula/trap_entry.S](../mula/trap_entry.S), [mula/trap.c](../mula/trap.c): the trap path
8. [mula/clint.c](../mula/clint.c), [mula/plic.c](../mula/plic.c), [mula/mmu_sv32.c](../mula/mmu_sv32.c): the drivers
9. [vahini/rtl/vahini.v](../vahini/rtl/vahini.v), [vahini/rtl/vahini_apb.v](../vahini/rtl/vahini_apb.v): the RTL and its FSM
10. [pratibimba/pratibimba.c](../pratibimba/pratibimba.c): the reference model
11. [harness/verilator/setu_rtl.cpp](../harness/verilator/setu_rtl.cpp), [mem_model.h](../harness/verilator/mem_model.h): the rtl platform
12. [sakshi/test_vahini.py](../sakshi/test_vahini.py), then [scoreboard.py](../sakshi/scoreboard.py), [stimulus.py](../sakshi/stimulus.py), [coverage.py](../sakshi/coverage.py)
13. [vahini/mutants.md](../vahini/mutants.md), [docs/BUGS_FOUND.md](BUGS_FOUND.md): how the tests were proven not vacuous
14. [harness/ibex/rtl/nikasha_ibex_system.sv](../harness/ibex/rtl/nikasha_ibex_system.sv), [setu/ibex/setu_ibex.c](../setu/ibex/setu_ibex.c): Phase 4
15. [docs/DESIGN.md](DESIGN.md) and [docs/RESULTS.md](RESULTS.md): every decision and every number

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

### Phase 2

1. Software writes `CTRL = START | MODE` in one APB write. Why did the first RTL version get this wrong, and why did writing the C model expose it?
2. A transfer has SRC = 0x100, DST = 0x108, LEN = 32, overlapping. What ends up in DST, and why is that "correct"?
3. Why does the harness drive `mem_rdata = 0xBADC0DE5` when `mem_rvalid` is low?
4. A test writes ABORT right after START. Why can't the test assert an exact BYTES_DONE value, and what does it check instead?
5. Why are the test objects passed to the linker as `.o` files and not as a `.a` archive?

<details><summary>Answers</summary>

1. The register block produced the START pulse during the write, but the stored `mode_q` only updates at the end of that write, so the engine saw the old MODE. The model forced the question "which MODE does START use?" and the answer was "the one in this write". Fix: `start_mode_o = pwdata[CTRL_MODE]`.
2. A forward word copy re-reads words it has already written: the first 8 bytes of the source repeat through the destination ("smearing"). The spec defines overlap as a forward copy (section 5), and the test compares against a reference forward copy, not memmove.
3. So an engine that samples read data without waiting for `rvalid` gets obviously wrong data and fails, instead of passing by luck because the right value happened to be there.
4. Where the abort lands depends on timing, which differs between model and RTL and between seeds. The test checks consistency: ERR with code 5, BYTES_DONE < LEN and a multiple of 4, memory copied for exactly BYTES_DONE bytes and untouched after.
5. The linker only pulls archive members that resolve a referenced symbol. Nothing references a test by name (they register through the `pariksha_tests` section), so archive members would be dropped silently, and the run would report fewer tests.
</details>

### Phase 3

1. The RTL reports ERR code 5 with BYTES_DONE = 1024. How does the scoreboard make the model produce a comparable result, and why can't it simply run the model with an abort "at the same time"?
2. Why does the monitor sample at the rising edge, and why must it never drive a signal?
3. `DONE_NO_W1C` survived 200 seeds at first. Why, and why was deleting it from the mutant list the wrong fix?
4. Coverage bin `backpressure: heavy` is computed from measured stall cycles, not from the configured level. What could go wrong with the configured level?
5. A 200-seed regression passes. How do you reproduce exactly what seed 137 did, and how do you know the reproduction is exact?

<details><summary>Answers</summary>

1. The model has no clock, so "the same time" doesn't exist for it. The scoreboard steps the model until its BYTES_DONE equals 1024, then writes ABORT and runs it to idle. Then it compares everything. If the RTL's 1024 didn't match what it actually wrote to memory, the memory comparison fails. That is how `ABORT_NO_BYTES` is caught.
2. The rising edge is where the DUT samples, so the monitor sees exactly what the DUT saw. A monitor that drove signals could mask the bug it's meant to detect, and it could no longer be trusted as an independent observer.
3. START clears DONE by itself (spec C3), so the random regression never had to W1C-clear DONE, and the bug was invisible to it. The mutant revealed a gap in the testbench; deleting it would hide the gap. The fix was random W1C checks.
4. A "heavy" setting can, by chance, grant immediately for a short operation. Counting configured levels would claim heavy back-pressure was tested when it never stalled.
5. `make sakshi SEED=137` (or `run_sakshi.py --seed 137`). Each seed derives all its randomness (stimulus and responder timing) from the seed alone and starts from a reset DUT and model. The run prints the seed's cycle count, which must match the regression's line for that seed (checked for seed 7: 42400 both times).
</details>

### Phase 4

1. On Ibex, what does a test's `setu_write32(setu_dma_base() + VAHINI_CTRL, ...)` turn into, all the way down to Vahini's pins?
2. Why does Mula use a vector table on Ibex but direct-mode `mtvec` on QEMU? Why does the table have no `.align` directive?
3. Every CSR access was illegal at first. What was the root cause, and why wouldn't a 4-state simulator have shown it?
4. Why are the MMU tests reported as SKIP on Ibex and not just left out of the Ibex image?
5. How does a bus-error DMA test work on Ibex, where there is no error-injection knob?

<details><summary>Answers</summary>

1. A RISC-V `sw` on Ibex's data port → our bus decodes `0x0003_0xxx` → the APB bridge grants it, runs a setup phase (PSEL=1, PENABLE=0) and an access phase (PENABLE=1, until PREADY) → Vahini's register block sees `psel & penable & pwrite` and updates CTRL → the bridge returns `rvalid` to the core.
2. Ibex implements only vectored mode, so the table holds 32 jumps to the same entry; QEMU's interrupts would go to `base + 4*cause` in vectored mode, so QEMU uses direct mode. On RISC-V, `.align` in code reserves worst-case padding for linker relaxation, which pushed the table past the reset vector at +0x80. The linker script places and asserts the alignment instead.
3. Ibex uses asynchronous resets and a gated clock; the harness held `rst_ni` low from time zero. In 2-state Verilator, a signal that starts at 0 has no falling edge, so the async reset never ran, and the privilege register stayed 0 (U-mode). A 4-state simulator starts signals at X, and X→0 counts as a negedge, so the reset would have happened by accident.
4. A skipped test with a reason is evidence: the matrix shows each test on each platform and why it didn't run. A test left out of the build silently shrinks the "same test everywhere" claim without anyone noticing.
5. The first address past RAM (`0x0020_0000`) is unmapped; the bus answers any access there, from the CPU or from Vahini, with an error. `setu_mem_error_addr()` returns that address, so the same three bus-error tests run unchanged.
</details>
