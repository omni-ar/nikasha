# Nikasha

A touchstone (Sanskrit *nikaṣa*) tests gold by the streak it leaves, and the same stone tests every piece. Nikasha runs the same C test source on several platforms: a C reference model, an RTL simulation, bare-metal RISC-V on QEMU, and firmware on an RTL RISC-V core. It fails if any of them disagree. It is a small version of the "write once, run on every pre-silicon platform" test infrastructure that SoC teams build.

> **Status: Phases 0–4 done.** Every number below comes from a run recorded in [docs/RESULTS.md](docs/RESULTS.md), with its command and commit.

## The problem it models

An SoC is verified on several platforms long before silicon exists: a C model first, then RTL simulation, emulation and FPGA. Writing tests separately for each is slow, and the copies drift apart. Instead, tests are written once against a thin platform layer, and each platform implements that layer. A test that passes on the model but fails on the RTL has found a real disagreement.

Nikasha does this with four platforms:
- `qemu`: bare-metal RV32 on `qemu-system-riscv32 -machine virt`
- `model`: a C reference model of the DMA engine
- `rtl`: the DMA engine's RTL in Verilator
- `ibex`: firmware on the lowRISC Ibex RTL core, driving the same DMA RTL

## Architecture

```
                 tests/  (C, written ONCE against Setu)
                          │
                  ┌───────┴────────┐
                  │  Setu (HAL)    │  setu_read32 / setu_write32 / setu_wait_irq /
                  │                │  setu_mem_* / console / exit / caps
                  └─┬─────┬─────┬──┴──────────┐
   ┌────────────────┘     │     └───────┐      └──────────────────────┐
platform: model      platform: rtl     platform: qemu             platform: ibex
links Pratibimba     Verilator C++     bare-metal RV32 on         RV32IMC firmware (Mula)
(C model)            harness drives    qemu-system-riscv32        on the Ibex RTL core;
                     Vahini RTL over   -machine virt,             CPU → bus → APB bridge
                     APB; memory with  built on Mula              → Vahini RTL, all in
                     seeded random                                Verilator
                     latency/back-pressure

         Sakshi (cocotb, Icarus): constrained-random stimulus → Vahini RTL,
         scoreboard = Pratibimba via ctypes (the same C model, not a copy)
```

| Name | Meaning | What it is |
|---|---|---|
| **Mula** (*mūla*, root) | the foundation | Bare-metal RV32 runtime: startup code, linker scripts, traps/interrupts, NS16550A, CLINT, PLIC and Sv32 drivers; boards: QEMU virt and the Ibex system |
| **Setu** (*setu*, bridge) | the bridge | Platform abstraction layer (HAL): the only API tests are allowed to use. Backends: qemu, model, rtl, ibex |
| **Vahini** (*vāhinī*, that which carries) | the carrier | The DMA engine RTL: Verilog-2005, APB3 slave, request/grant memory master, descriptor chains |
| **Pratibimba** (*pratibimba*, reflection) | the reflection | Transaction-level C reference model of Vahini (golden model), built as a static and a shared library |
| **Sakshi** (*sākṣī*, witness) | the witness | cocotb testbench: APB driver, memory responder, monitor, scoreboard, functional coverage |
| **Pariksha** (*parīkṣā*, examination) | the examination | Test framework and runner: registration, assertions, capability skips, result parsing, JUnit |

## Capability matrix

Each platform declares its capabilities; each test declares what it needs. A test the platform can't run is reported as **SKIP with the reason**, never as a pass and never silently left out.

| Capability | qemu | model | rtl | ibex |
|---|---|---|---|---|
| `CAP_UART` (NS16550A) | yes | – | – | – |
| `CAP_UART_RX` (host-fed input) | yes | – | – | – |
| `CAP_TRAPS` | yes | – | – | yes |
| `CAP_TIMER_IRQ` (CLINT) | yes | – | – | – |
| `CAP_PLIC` | yes | – | – | – |
| `CAP_MMU` (Sv32, S-mode) | yes | – | – | – (Ibex has no S-mode) |
| `CAP_DMA` (Vahini) | – | yes | yes | yes |
| **Result** (commit `7bdfb73`) | **27 pass, 25 skip** | **25 pass** | **25 pass** | **33 pass, 19 skip** |

On `ibex`, the 33 passes are all 25 DMA tests plus 8 trap tests. The 19 skips: 6 MMU, 6 timer, 3 UART, 3 PLIC, and 1 misaligned-AMO test (`no A extension in this build`; Ibex is RV32IMC). The platform tests (`tests/platform/`) use RISC-V instructions, so they are built for the two RISC-V platforms; the DMA tests (`tests/dma/`) are built for all four.

## How each layer is verified

**Bare metal (Mula on QEMU, 27 tests):** traps (illegal 32- and 16-bit instructions, ecall, ebreak, misaligned access, misaligned AMO, register preservation, `mret`/MIE); the CLINT timer (periodic ticks, each interrupt-enable layer, a 64-bit `mtimecmp` update glitch, `wfi`); the PLIC with UART RX as the source (interrupt, polled claim/complete, threshold); Sv32 in S-mode (translation, page faults with `stval`/`sepc`, read-only pages, a software page walk compared with the hardware); NS16550A registers.

**DMA, directed (25 tests, written once):** reset values, single transfers of 4/64/4096 bytes, both overlap directions, a 3-descriptor chain with IRQ only on the last descriptor, a mid-chain IRQ, every error code (including bus errors on read, write and descriptor fetch), IRQ level and W1C, abort with progress checked against memory, START while busy, back-to-back transfers. On `rtl` they also pass across 3 back-pressure levels × 5 seeds, with a memory-protocol checker active on every cycle.

**DMA, constrained random (Sakshi):** random lengths by bucket, overlap, 1–8 descriptor chains, IRQ_EN, abort timing, illegal programming, bus-error injection, START while busy, random STATUS W1C, and back-pressure from a seeded memory responder. After every operation the scoreboard compares the whole memory window, STATUS, BYTES_DONE, CTRL and IRQ against Pratibimba. Functional coverage follows [docs/COVERAGE_PLAN.md](docs/COVERAGE_PLAN.md), written before the testbench. Every seed reproduces exactly (`make sakshi SEED=n`).

**Proving the tests can fail:**
- Negative controls on QEMU and on Ibex: a planted failing test must turn the run red, and must be the only failure.
- 12 planted bugs in Mula: all caught.
- 7 planted bugs in Vahini ([vahini/mutants.md](vahini/mutants.md)): all caught by Sakshi.
- Three planted bugs first **survived**, each exposing a real gap in the *tests*: a missed register restore, the `mtimecmp` glitch, and DONE not cleared on W1C. All three were fixed in the tests, never by deleting the mutant ([docs/BUGS_FOUND.md](docs/BUGS_FOUND.md)).

**The runner** passes a run only if the declared test count, the per-test results, the summary line and the exit code all agree. Hangs, crashes and partial runs fail.

## Results

Commands, commits and raw numbers: [docs/RESULTS.md](docs/RESULTS.md).

| | Value |
|---|---|
| Bare-metal tests on QEMU | 27 / 27 pass |
| Directed DMA tests: model / rtl / ibex | 25 / 25 on each |
| Same tests as firmware on the Ibex RTL core | 33 pass, 0 fail, 19 skipped with reasons |
| Constrained-random regression | 200 / 200 seeds, 4000 operations, 9,524,487 cycles |
| Functional coverage | 25 / 25 bins (100%) |
| Planted RTL bugs (Vahini) caught | 7 / 7 |
| Planted runtime bugs (Mula) caught | 12 / 12 |
| Genuine RTL/model bugs found by the testbench | 0 (one RTL bug was found in code review before simulation; see [docs/BUGS_FOUND.md](docs/BUGS_FOUND.md)) |
| `verilator --lint-only -Wall` on Vahini | clean |
| CI (`ubuntu-24.04`) | every push: all platforms, both negative controls, 24-seed regression, RTL mutants; nightly: the 200-seed regression |

## What's not covered

- **No caches**, so no coherence testing (no flush/invalidate around DMA). [docs/INTERVIEW_NOTES.md](docs/INTERVIEW_NOTES.md) section 7 explains what would change.
- **No real silicon, FPGA or emulator.** The platforms are a C model, Verilator and Icarus RTL simulation, and QEMU.
- **Vahini v1 is word-aligned only**, with one request outstanding and no bursts. Thirteen behaviours the brief left open were decided in the spec's clarifications ([docs/VAHINI_SPEC.md](docs/VAHINI_SPEC.md) section 7).
- **The Ibex system's bus is minimal**: fixed one-cycle RAM, round-robin arbitration. Vahini's back-pressure handling is exercised on `rtl` and in Sakshi, not on `ibex`. Sakshi doesn't run on the Ibex system.
- **QEMU is not hardware.** It doesn't trap on misaligned loads/stores, and it reports a misaligned AMO as cause 4 where the spec's cause table lists AMOs under cause 6 ([docs/DESIGN.md](docs/DESIGN.md) D8).
- **cocotb runs on Icarus**, not Verilator: cocotb 2.1 doesn't build against the pinned Verilator 5.020 ([docs/ENVIRONMENT.md](docs/ENVIRONMENT.md)).
- **The full 200-seed regression** runs locally and nightly in CI; every push runs 24 seeds.

## Running it

Requires WSL2 or native Ubuntu 24.04. Exact versions and setup are in [docs/ENVIRONMENT.md](docs/ENVIRONMENT.md).

```bash
git clone --recurse-submodules --shallow-submodules https://github.com/omni-ar/nikasha.git
cd nikasha
make venv                  # project-local Python environment in .venv
make check-env             # verify pinned tool versions
make lint                  # shell, Python, verilator -Wall

make test PLATFORM=qemu    # 27 bare-metal tests (+ 25 DMA tests reported as SKIP)
make test PLATFORM=model   # 25 DMA tests on the C reference model
make test PLATFORM=rtl     # the same 25 tests on the Vahini RTL
make test PLATFORM=ibex    # the same tests as firmware on the Ibex RTL core
NIKASHA_BP=heavy NIKASHA_SEED=7 make test PLATFORM=rtl   # other back-pressure / seed

make test-negative         # a planted failure must turn the QEMU run red
make test-ibex-negative    # ... and the Ibex run
make regress               # Sakshi: 200 seeds, coverage plan must close
make sakshi SEED=17        # reproduce one seed exactly
make mutants-rtl           # the 7 planted RTL bugs must each be caught
make mutants-mula          # the 12 planted runtime bugs must each be caught
```

## Repository map

```
mula/          bare-metal runtime: start.S, link.ld, trap_entry.S, trap.c, board layer,
               uart_ns16550.c, clint.c, plic.c, mmu_sv32.c, vectors_ibex.S
setu/          include/setu.h (HAL + capabilities); qemu/, model/, ibex/ backends
pariksha/      TEST/CHECK framework; runner/ (Python host runner + unit tests)
vahini/        rtl/vahini.v (engine FSM), rtl/vahini_apb.v (registers),
               include/vahini_regs.h, mutants.md
pratibimba/    C reference model (static library for `model`, shared library for Sakshi)
sakshi/        cocotb testbench: drivers/ (APB, memory responder), monitors/, scoreboard,
               coverage, stimulus, run_sakshi.py
harness/       verilator/ (Setu rtl backend, APB driver, memory model with protocol checks)
               ibex/ (SoC top with Ibex + Vahini, Verilator main, linker script)
tests/         platform/ (trap, timer, plic, mmu, uart), dma/ (directed DMA tests),
               pariksha/negative_control.c
scripts/       check-env.sh, run-regression.sh, run-mutants.sh, run_mula_mutants.py,
               run_rtl_mutants.py, ibex-filelist.sh, elf2hex.py
third_party/   ibex (lowRISC, git submodule, Apache-2.0, unmodified)
docs/          VAHINI_SPEC, COVERAGE_PLAN, DESIGN, RESULTS, BUGS_FOUND, ENVIRONMENT,
               INTERVIEW_NOTES
```

## License

MIT for code in this repository ([LICENSE](LICENSE)). lowRISC Ibex is included only as a git submodule under its own Apache-2.0 licence.
