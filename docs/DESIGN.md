# Design decisions

Each entry gives the decision, the reason, and what would change it. Entries are added as the project goes, not rewritten afterwards.

## D1. The repo lives inside the WSL filesystem

**Decision:** develop in `~/nikasha` (ext4 inside WSL2), not on a Windows drive mounted at `/mnt/c` or `/mnt/d`.

**Why:** WSL reaches Windows drives over a network-style protocol (9P). Builds that touch many small files, such as Verilator's generated C++ and Python imports, are several times slower there. Python venvs on those drives can also break, because venvs rely on symlinks and Windows drives handle them differently. Git also sees spurious permission changes on those drives.

**Cost:** the files count against the WSL virtual disk on C:. The project's total footprint is about 1–2 GB (see [ENVIRONMENT.md](ENVIRONMENT.md)).

## D2. cocotb runs on Icarus Verilog; Verilator is used for lint and the C++ harness

**Decision:** Sakshi (cocotb) uses Icarus 12.0. Verilator 5.020 runs `--lint-only -Wall` and the `rtl` platform harness.

**Why:** cocotb 2.1's Verilator support doesn't compile against Verilator 5.020 (the error is in [ENVIRONMENT.md](ENVIRONMENT.md)). Building Verilator from source would fix that, but CI would then have to build or cache it too. Keeping the apt versions means the laptop and CI run identical tools.

**Would change if:** cocotb-on-Icarus becomes too slow for the regression size we need. Then we'd build a newer Verilator and pin it.

## D3. Phase 0 smoke test exits through the SiFive test finisher

**Decision:** before any runtime exists, a 6-instruction assembly program writes to QEMU `virt`'s SiFive test device (`0x0010_0000`). Writing `0x5555` makes QEMU exit with status 0. Writing `(code << 16) | 0x3333` makes it exit with status `code`.

**Why:** the exit code is the one channel every later result passes through. Proving it first, with both a passing and a deliberately failing build, means a broken channel is found on day one. Without the failing build, a harness that always reported success would look exactly like a working one. A hung guest is killed by `timeout` and counted as a failure (exit 124).

**Temporary:** replaced by Mula's `start.S` and Pariksha's runner in Phase 1 (commit `6c2c5c9`). The same finisher is now Mula's `mula_exit()`, and the negative control lives on as `make test-negative`.

## D4. Exact version pins, checked by script

**Decision:** `check-env.sh` requires exact versions, not minimums. Python package pins come from `requirements.txt`, so there is only one list.

**Why:** `docs/RESULTS.md` will hold numbers, and a number is only reproducible with the tools that produced it.

## D5. Don't trust cocotb runner exit codes

**Observed:** in the environment check, a failing cocotb test (`TESTS=1 PASS=0 FAIL=1`) run through `cocotb_tools.runner` still exited with status 0.

**Decision:** Sakshi's regression scripts (Phase 3) will read the results file, not the process exit code, to decide pass or fail. A negative control will prove they do.

## D6. Tests register themselves in a linker section of pointers

**Decision:** `TEST(name, caps)` defines a descriptor and puts a *pointer* to it in the `pariksha_tests` section. The runner walks the section from `__start_pariksha_tests` to `__stop_pariksha_tests`.

**Why:** adding a test never means editing a central list, and only a test that is linked in can appear in the results. Pointers rather than structs: every entry is then exactly one pointer wide, so the section is a gap-free array. Compilers may over-align larger static objects (x86-64 GCC does this for some aggregates), which would leave holes in an array of structs. The section name is a valid C identifier, so on hosted builds GNU ld generates the start/stop symbols itself. `mula/link.ld` defines them explicitly.

## D7. Capabilities: console is required, not a capability

**Decision:** the capability bits are `CAP_UART`, `CAP_UART_RX`, `CAP_TRAPS`, `CAP_TIMER_IRQ`, `CAP_PLIC`, `CAP_MMU` and `CAP_DMA`. An early draft had `CAP_CONSOLE`; it was replaced by `CAP_UART` (an NS16550A is present).

**Why:** every platform must print results, so "has a console" can never be false and makes a useless bit. What the UART register tests actually need is a 16550 specifically. The Phase 4 Ibex system, for example, has a console but no 16550.

## D8. QEMU 8.2.2 misaligned-access behaviour

**Observed** (probe before writing the tests): plain misaligned `lw`/`sw` **do not trap** on QEMU 8.2.2. They complete with correct little-endian data, which the spec permits. A misaligned `amoadd.w` **does** trap, with `mtval` = the address, but reports **cause 4** (load address misaligned). The privileged spec's cause table lists AMOs under cause 6 (store/AMO address misaligned).

**Decision:** `trap_misaligned_load_store_handled_by_platform` checks the data and that no trap occurred. `trap_misaligned_amo` checks the trap, `mepc`, `mtval`, and that memory was not modified, and accepts cause 4 or 6. The discrepancy is recorded here and not hidden.

## D9. Trap entry details

- **Direct-mode `mtvec`**, with one entry that decodes `mcause`. Interrupts are distinguished from exceptions by bit 31. Code 11 means "ecall from M" as an exception and "machine external interrupt" as an interrupt.
- **Resume address:** for exceptions, `mepc` points at the faulting instruction, so the handler advances it by the instruction's length. The length is read from the instruction's low two bits (`11` = 32-bit, otherwise compressed 16-bit). A fixed `+4` would land mid-instruction after a compressed instruction; the `insn_len_always_4` mutant proves this matters.
- **`mstatus` is written back on exit**, so the handler can change MPP. That is how an ecall from S-mode returns to M-mode.
- **S-mode round trip** (`mula_run_in_smode`): this is setjmp/longjmp across a privilege change. The M-mode callee-saved registers are saved, `mret` goes to S-mode, and S-mode ecalls back with `a7 = "MULA"`. The M handler then redirects `mepc` to a restore stub with MPP = M.
- **PMP:** one NAPOT entry covering all memory with RWX. Without any PMP entry, S-mode can access nothing.

## D10. Trap entry poisons caller-saved registers

**Found by a planted bug:** the first version of `trap_preserves_registers` passed even when the trap exit skipped restoring `t3`. The C handler simply never used `t3`, so the original value was still there.

**Decision:** after saving the frame, the entry writes junk (`0xBAD0BAD0`) into `ra`, `t0`–`t6` and `a1`–`a7` before calling C. A missing restore now always returns junk to the interrupted code. The test was widened to check `a1`–`a7` too. Cost: 15 instructions per trap.

## D11. Sv32 setup choices

- **Page faults are delegated to S-mode** (`medeleg` bits 13 and 15 only), so the S-mode handler sees `scause`, `stval` and `sepc`, as an OS kernel would. Instruction page faults and everything else still go to M-mode, where they are fatal unless a test expects them.
- **A and D bits are preset** in every leaf PTE. The spec lets hardware either set them or fault when they are clear, so presetting makes the tables portable.
- **A software page walker** (`sv32_walk`) follows the same steps as the hardware. `mmu_software_walk_matches_hardware` compares the two over a list of addresses: a small model-vs-implementation check of the same shape as Phase 2.

## D12. Runner verdict needs every signal to agree

**Decision:** a run passes only if all of these hold: there is a BEGIN line, the number of results equals the declared test count, the SUMMARY matches the per-test results, no test failed, there was no FATAL line or timeout, test names are unique, and the exit code is 0. Exit code 0 together with a failure is reported as inconsistent.

**Why:** each signal alone can lie. A crash after half the tests leaves no FAIL lines. A guest that never reaches the finisher looks like a hang. A bug in the exit path could exit 0 after a failure.

**HOST_SEND:** a test that needs console input prints `PARIKSHA HOST_SEND <text>`, and the runner writes `<text>` to QEMU's stdin. This keeps the UART RX tests deterministic: input arrives only when the test is ready for it.

## D13. `pk_printf` has no `format(printf)` attribute

`uint32_t` is `unsigned long` on riscv-elf but `unsigned int` on x86-64 Linux. A `%x` that is correct on one target warns on the other, and `-Werror` makes that a build failure. 32-bit values are passed as `%x`/`%u` (32 bits wide on every target here) and 64-bit values with `%llx`.

## D14. mtimecmp update glitch test

**Found by a planted bug:** removing the guard write from `clint_set_mtimecmp` survived the original timer tests. No test created the case where a half-updated 64-bit compare value is in the past.

**Decision:** `timer_mtimecmp_update_never_glitches` performs two updates chosen so that a naive write order exposes a past value: (H+1):0 → H:soon, then H:soon → (H+1):0x10. It requires that no interrupt fires. It kills both naive orders (`mtimecmp_no_guard`, `mtimecmp_low_then_high`). QEMU delivers the interrupt between the two MMIO stores, so the test works without special QEMU options. (I expected otherwise and checked before relying on it.)

## D15. Vahini spec clarifications

The brief fixes the register map, error codes and the main semantics. Thirteen gaps were closed in [VAHINI_SPEC.md](VAHINI_SPEC.md) section 7 **before** any RTL was written, without adding registers, bits or codes. The ones most likely to matter:

- **C3:** an accepted START clears DONE/ERR/ERR_CODE/BYTES_DONE, so back-to-back transfers need no W1C.
- **C5:** check order. Alignment comes before length, and START-time errors never set BUSY.
- **C7:** abort finishes the access in flight, including the write half of a word already read.
- **C8:** IRQ_ON_COMPLETE on a non-last descriptor sets DONE while BUSY stays 1. This keeps the brief's IRQ formula unchanged.

## D16. One register-map header for tests, model and testbench

`vahini/include/vahini_regs.h` holds offsets and bits. Tests include it, but never `pratibimba.h`: a test that shared code with the model could not catch a bug in that shared code.

## D17. RTL bug found in review: START used the stored MODE

**Symptom (by inspection):** `vahini_apb` produced `start_o` in the same cycle as the CTRL write, but the engine read `mode_q`, which only updates at the end of that write. Software writes `START | MODE` in one access, so a descriptor-chain START would have been checked and run as a single transfer.

**How it was found:** writing Pratibimba forced the question "which MODE does START use?". It was **not** found by a test, because the RTL had not run yet. The fix exports the MODE bit of the same write (`start_mode_o = pwdata[CTRL_MODE]`). Reintroducing the bug makes 5 directed tests fail (RESULTS.md, Phase 2). This is recorded here rather than in `BUGS_FOUND.md`, which is reserved for bugs the testbench found.

## D18. Model time: one step per register access

Pratibimba has no clock. On the `model` platform, every `setu_read32`/`setu_write32` first advances the engine by one step (one word or one descriptor fetch). Polling STATUS therefore shows progress, and an ABORT written right after START lands mid-transfer, as it does on the RTL. Tests never depend on exactly how far a transfer got; they check consistency, e.g. memory matches BYTES_DONE.

## D19. RTL harness design

- **APB driver:** a real two-phase transfer (setup, then access, waiting for `pready`), so register access goes through the same path software would use.
- **Memory model:** seeded `std::mt19937` drives the grant delay (back-pressure) and response latency. When `mem_rvalid` is low, `mem_rdata` carries garbage (`0xBADC0DE5`), so an engine that samples data without `rvalid` gets wrong data and fails a test.
- **Protocol checker** in the memory model: request fields must be stable from `mem_req` until `mem_gnt`, addresses word-aligned, byte enables `1111`, at most one request outstanding. A violation is a FATAL line, which the runner turns into a failed run.
- The **seed and back-pressure level** are printed at start (`PARIKSHA INFO rtl seed=...`), so any run can be reproduced.
- **Test objects are linked as objects, not an archive.** Nothing refers to a test by name, so the linker would drop archive members, and their `TEST()` registrations with them.

## D20. Sakshi structure

- **One simulation, many seeds.** Starting Icarus and Python costs seconds, so each simulation runs a list of seeds back to back, with a DUT reset, a model reset and a fresh seed-derived memory image between seeds. Every seed is independent, so `--seed N` reproduces seed N exactly: same operations, same back-pressure decisions, same cycle count. This was checked: seed 7 took 42400 cycles both in the sharded 200-seed run and alone.
- **Parallel shards.** `run_sakshi.py` builds once and splits the seeds across `--jobs` simulations. Results and coverage are merged by summing per-bin hit counts that each shard prints.
- **Verdict from content, not exit codes** (D5): each shard must produce its SUMMARY line and a clean `results.xml`, and every requested seed must report.
- **Driver/monitor/scoreboard separation.** The APB driver and memory responder *drive*; the monitor only *observes* (protocol checks and stall counting, sampled at the rising edge where the DUT samples); the scoreboard only *compares*. The monitor never trusts the responder to have behaved.
- **Responder randomness is separate from stimulus randomness.** Each operation gets its own responder seed drawn from the seed's generator, so a change in timing can't shift which operations are generated.

## D21. Scoreboard rule for aborts

An ABORT lands asynchronously, so the model can't know which word it landed on. If the RTL reports code 5, the model is stepped until its BYTES_DONE equals the RTL's and then aborted. Otherwise the model runs without the abort: the abort either came after the end, or an error or the final word beat it (spec C7). Then everything is compared: memory, STATUS, BYTES_DONE, CTRL and IRQ. This only accepts an RTL abort point that is *consistent*: the memory must hold exactly what the model wrote up to that byte count. That is how the `ABORT_NO_BYTES` mutant is caught, through memory.

## D22. Coverage is sampled from results, not intentions

Segment lengths count only if the engine actually started copying the segment (from BYTES_DONE). Back-pressure bins come from stall cycles the monitor counted, not from the configured level. Abort timing comes from the BYTES_DONE the RTL reported. A generator that *meant* to hit a bin but didn't can't close coverage.

`chain_len` is sampled only for chains that ran to completion (DONE), which is stricter than "per chain operation" in the plan's first wording.

## D23. Mutant 7 had to be made protocol-legal

The first version of `LANE_LOST_UNDER_BACKPRESSURE` derived `mem_be` from a stall flag that could change while a *read* request was waiting for its grant. The directed harness's protocol checker caught that as "request changed while waiting for grant", so it was a protocol bug, not the intended data bug. The mutant now affects only write requests, during which the flag can't change. Sakshi catches it through the data (memory differs by 3 bytes). The directed harness also rejects it, because its memory model requires `mem_be = 4'b1111`, which is stricter than the Ibex protocol.

## D24. Regression size and run time

The full regression is 200 seeds × 20 operations. On the dev machine (16 cores) it took 260 s with 12 shards when the machine was otherwise idle; under heavy concurrent load (an Ibex build), the same regression took 1189 s with 16 shards (RESULTS.md, Phase 3). That works out to roughly 3,000 cycles per second per process (9.52 M cycles / (260 s × 12)), because every cycle wakes Python several times (clock, responder, monitor). CI runs 24 seeds (`make regress-ci`) plus the mutant check, to stay well under 10 minutes on a 4-core runner. The full regression is run locally and recorded in RESULTS.md with its commit.

## D25. Ibex integration: our own small SoC, Ibex unmodified

**Decision:** lowRISC Ibex is a git submodule (`third_party/ibex`, pinned to `a99f3d29`, shallow), used **unmodified**. Nothing is copied out of it. Instead of patching Ibex's Simple System, Nikasha has its own top, [nikasha_ibex_system.sv](../harness/ibex/rtl/nikasha_ibex_system.sv), which instantiates `ibex_top` next to a 1 MiB RAM, a small bus, an APB bridge to Vahini, a console, a finisher and a DMA-reset register.

**Why:** the Simple System would have to be edited to add a second bus host (the DMA engine) and an APB device, and editing a submodule breaks the "never copy-paste, respect the licence" rule. Owning the top also keeps the platform's contract identical to QEMU's: same finisher encoding, same console role.

**FuseSoC is used only to resolve the file list.** `scripts/ibex-filelist.sh` runs `fusesoc ... --setup lowrisc:ibex:ibex_top` over the submodule and turns the generated Verilator command file into a `-f` list: 155 SystemVerilog files plus 17 lint waivers. Our Makefile does the actual Verilator build. FuseSoC 2.4.3 is the version Ibex pins.

**No new system packages.** Ibex's own Simple System harness needs `libelf` (ELF loading) and `zlib` (FST waves). Ours loads a `$readmemh` image made by `objcopy` + `scripts/elf2hex.py`, so neither is needed.

## D26. Bug found while bringing up Ibex: reset never applied in Verilator

**Symptom:** the first CSR instruction (`csrr t0, mhartid` in `start.S`) trapped as illegal. A minimal hand-written program showed that **every** CSR access was illegal.

**Diagnosis:** a temporary debug print of Ibex internals showed `priv_lvl_q = 00` (U-mode) even *while reset was asserted*. Ibex uses asynchronous resets (`always_ff @(posedge clk_i or negedge rst_ni)`) and a gated core clock. The Verilator `main` held `rst_ni` at 0 from time zero. Verilator is 2-state, so there was no X→0 transition: no falling edge, the async reset never fired, and every flop kept its initial 0. A 4-state simulator would have seen an edge at time zero and hidden the bug.

**Fix:** drive `rst_ni` high for one cycle, then low, then high (commit `a98e919`). This was a bug in **our harness**, not in Ibex. It was found during bring-up, not by a test, so it's recorded here and not in BUGS_FOUND.md.

## D27. Mula on two boards

- `mula/include/mula/board.h` chooses the console and finisher. `board_virt.c` uses the NS16550A UART; `board_ibex.c` uses the SIM console register. Startup, traps and exit are shared.
- **Vectored `mtvec` on Ibex** (`-DMULA_MTVEC_VECTORED`): Ibex implements only vectored mode, so `mula/vectors_ibex.S` holds 32 jumps to the same entry. The table must be 256-byte aligned and `_start` must sit at boot address + `0x80`. Both are `ASSERT`ed in `harness/ibex/link_ibex.ld`.
- **No `.align` in the vector table.** On RISC-V, an `.align` in code reserves worst-case nop padding for linker relaxation to trim *later*, and that pushed the table past the reset vector before trimming. The linker script provides the alignment instead.
- **No PMP setup on Ibex** (`-DMULA_NO_PMP`): this Ibex is built without PMP, so writing `pmpcfg0` would be an illegal instruction.

## D28. Ibex as a Setu platform

- **ISA:** firmware is built `-march=rv32imc_zicsr`. Ibex has no A extension, so `trap_misaligned_amo` skips at runtime (`no A extension in this build`). Everything else in `test_trap.c` runs.
- **Capabilities:** `CAP_DMA | CAP_TRAPS`. With no UART, CLINT, PLIC or S-mode on this system, those tests report SKIP with the missing capability, as the brief required for the MMU tests.
- **Register access** is a real CPU load/store → bus → APB bridge (setup + access phase) → Vahini. The "backdoor" memory access is just the CPU's own loads and stores.
- **IRQ** is sampled from `mip` bit 16 (fast interrupt 0): `mip` shows the line's level even with the interrupt disabled.
- **Bus errors:** the first address past RAM (`0x0020_0000`) is unmapped, and the bus answers both CPU and DMA accesses there with an error. That's how the three bus-error DMA tests run on Ibex.
- **DMA reset:** `setu_dma_reset()` writes the SIM block's reset register, which holds Vahini's `presetn` low for 4 cycles.

## D29. What Phase 4 does not cover

The Sakshi cocotb testbench is not run on the Ibex system (it drives Vahini directly). The bus in `nikasha_ibex_system.sv` is deliberately minimal (one outstanding request per host, fixed one-cycle RAM latency, round-robin RAM arbitration), so Vahini's back-pressure handling is exercised on `rtl` and in Sakshi, not on `ibex`.
