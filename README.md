# Nikasha

A touchstone (Sanskrit *nikaṣa*) tests gold by the streak it leaves, and the same stone tests every piece. Nikasha runs the same C test source on several platforms: a C reference model, an RTL simulation, and bare-metal RISC-V. It fails if any of them disagree. It is a small version of the "write once, run on every pre-silicon platform" test infrastructure that SoC teams build.

> **Status: Phases 0–3 done.** The same 25 DMA tests pass on the C model and on the Verilator RTL; 27 bare-metal tests pass on QEMU; a 200-seed constrained-random regression passes with 25/25 coverage bins, and all 7 planted RTL bugs are caught. Phase 4 (the same tests as firmware on an Ibex RTL core) is a stretch goal. This README only claims what the repository actually does.

## The problem it models

An SoC team verifies one design on several platforms: a C model early, RTL simulation, emulation, FPGA, then silicon. Writing tests separately for each is slow, and the copies drift apart. Instead, tests are written once against a thin platform layer, and each platform implements that layer. A test that passes on the model but fails on RTL has found a real disagreement.

Nikasha does this at small scale with three platforms: `qemu` (bare-metal RV32), `model` (C reference model) and `rtl` (Verilator).

## Architecture

```
                 tests/  (C, written ONCE against Setu)
                          │
                  ┌───────┴────────┐
                  │  Setu (HAL)    │  setu_read32 / setu_write32 / setu_wait_irq /
                  │                │  setu_mem_* / console / exit / caps
                  └──┬─────┬─────┬─┘
        ┌────────────┘     │     └─────────────┐
   platform: model    platform: rtl       platform: qemu
   links Pratibimba   Verilator C++       bare-metal RV32 on
   (C model)          harness drives      qemu-system-riscv32 -machine virt,
                      Vahini RTL over     built on Mula
                      APB; memory model
                      with seeded random
                      latency/back-pressure
```

| Name | Meaning | What it is | State |
|---|---|---|---|
| **Mula** (*mūla*, root) | the foundation | Bare-metal RV32 runtime: startup code, linker script, traps/interrupts, drivers | done |
| **Setu** (*setu*, bridge) | the bridge | Platform abstraction layer (HAL): the only API tests are allowed to use | qemu, model, rtl backends |
| **Vahini** (*vāhinī*, that which carries) | the carrier | The DMA engine RTL (Verilog-2005, APB3 slave, request/grant master) | done |
| **Pratibimba** (*pratibimba*, reflection) | the reflection | The C reference model of Vahini (golden model) | done |
| **Sakshi** (*sākṣī*, witness) | the witness | cocotb testbench: drivers, monitors, scoreboard, coverage | done |
| **Pariksha** (*parīkṣā*, examination) | the examination | Test framework and runner: registration, assertions, result reporting | done |

## Capability matrix

Each platform declares its capabilities; each test declares what it needs. A test the platform can't run is reported as **SKIP with the reason**, never as a pass.

| Capability | qemu | model | rtl |
|---|---|---|---|
| `CAP_UART` (NS16550A) | yes | – | – |
| `CAP_UART_RX` (host-fed input) | yes | – | – |
| `CAP_TRAPS` | yes | – | – |
| `CAP_TIMER_IRQ` (CLINT) | yes | – | – |
| `CAP_PLIC` | yes | – | – |
| `CAP_MMU` (Sv32) | yes | – | – |
| `CAP_DMA` (Vahini) | – | yes | yes |
| **Result** (commit `32fce72`) | 27 pass, 25 skip (`missing CAP_DMA`) | 25 pass | 25 pass |

The bare-metal platform tests (`tests/platform/`) use RISC-V instructions directly, so they are only built for RISC-V targets. The DMA tests (`tests/dma/`) are built for every platform.

## How each layer is verified

**Bare metal (Phase 1):** 27 tests on QEMU cover traps, the CLINT timer (including the 64-bit `mtimecmp` update glitch), the PLIC with UART RX as the source, Sv32 paging in S-mode, and NS16550A registers. `make test-negative` proves a planted failure turns the run red. `make mutants-mula` applies 12 planted bugs to the runtime and all 12 are caught; two of them first survived and exposed test gaps, which were fixed.

**DMA (Phase 2):** 25 directed tests, written once, cover reset values, single transfers of 4/64/4096 bytes, both overlap directions, descriptor chains (IRQ on the last descriptor only, and mid-chain), every error code including bus errors on read, write and descriptor fetch, IRQ level and W1C, abort with progress checked against memory, START while busy, and back-to-back transfers. On `rtl` they pass across 3 back-pressure levels × 5 seeds, with a memory-protocol checker active on every cycle.

**Constrained random (Phase 3):** Sakshi (cocotb on Icarus) runs random operations: lengths by bucket, overlap, 1–8 descriptor chains, IRQ_EN, abort timing, illegal programming, bus-error injection, START while busy, and three back-pressure levels from a seeded memory responder. After every operation, the scoreboard compares the whole memory window, STATUS, BYTES_DONE, CTRL and IRQ against Pratibimba, loaded through ctypes (the same C model, not a Python copy). A monitor checks the memory protocol on every cycle. Coverage follows a plan written before the testbench. Seven planted RTL bugs (`vahini/mutants.md`) must each be caught; one first survived and exposed a testbench gap, which was fixed.

**The runner** passes a run only if the declared test count, per-test results, summary line and exit code all agree. Hangs, crashes and partial runs fail.

## Results

All numbers, with commands and commits: [docs/RESULTS.md](docs/RESULTS.md).

| | Value |
|---|---|
| Bare-metal tests on QEMU | 27 / 27 pass |
| Directed DMA tests, model | 25 / 25 pass |
| Directed DMA tests, rtl | 25 / 25 pass (15 back-pressure × seed combinations) |
| Mula planted bugs caught | 12 / 12 |
| Constrained-random regression | 200 / 200 seeds, 4000 operations, 9,524,487 cycles |
| Functional coverage | 25 / 25 bins (100%) |
| RTL planted bugs caught | 7 / 7 |
| Genuine RTL/model bugs found by the testbench | 0 (one RTL bug was found in code review; see `docs/BUGS_FOUND.md`) |
| `verilator -Wall` on Vahini | clean |

## What's not covered

- **No caches**, so no coherence testing (no flush/invalidate around DMA). [docs/INTERVIEW_NOTES.md](docs/INTERVIEW_NOTES.md) section 7 explains what would change.
- **No real silicon, FPGA or emulator.** The platforms are a C model, Verilator RTL simulation and QEMU.
- **Vahini v1 is word-aligned only**, one request outstanding, no bursts.
- **QEMU is not hardware.** Its misaligned-access behaviour, for one, differs from what the spec's cause table suggests ([docs/DESIGN.md](docs/DESIGN.md) D8).
- **The RTL is not tested as firmware on a CPU yet.** That's Phase 4 (Ibex), a stretch goal.
- **cocotb runs on Icarus**, not Verilator: cocotb 2.1 doesn't build against the pinned Verilator 5.020 (`docs/ENVIRONMENT.md`).

## Running it

Requires WSL2 or native Ubuntu 24.04. Exact versions and setup are in [docs/ENVIRONMENT.md](docs/ENVIRONMENT.md).

```bash
make venv                  # project-local Python environment in .venv
make check-env             # verify pinned tool versions
make lint                  # shell, Python, verilator -Wall
make test PLATFORM=qemu    # 27 bare-metal tests (+ 25 DMA tests reported as SKIP)
make test PLATFORM=model   # 25 DMA tests on the C reference model
make test PLATFORM=rtl     # the same 25 tests on the Vahini RTL
NIKASHA_BP=heavy NIKASHA_SEED=7 make test PLATFORM=rtl   # other back-pressure / seed
make test-negative         # a planted failure must turn the run red
make mutants-mula          # planted bugs in Mula must each be caught
make regress               # Sakshi: 200 seeds, coverage plan must close
make sakshi SEED=17        # reproduce one seed exactly
make mutants-rtl           # the 7 planted RTL bugs must each be caught
```

## Repository map

```
mula/        bare-metal runtime: start.S, link.ld, trap_entry.S, trap.c, uart, clint, plic, mmu_sv32
setu/        include/setu.h (HAL + capabilities); qemu/, model/ backends
harness/     verilator/: Setu rtl backend, APB driver, memory model with protocol checks
vahini/      rtl/vahini.v (engine FSM), rtl/vahini_apb.v (registers), include/vahini_regs.h
pratibimba/  C reference model (static library for `model`, shared library for cocotb)
sakshi/      cocotb testbench: drivers/ (APB, memory responder), monitors/, scoreboard, coverage, stimulus
pariksha/    TEST/CHECK framework; runner/ (Python host runner + unit tests)
tests/       platform/ (trap, timer, plic, mmu, uart), dma/ (directed DMA tests), pariksha/
scripts/     check-env.sh, run-regression.sh, run-mutants.sh, run_mula_mutants.py, run_rtl_mutants.py
docs/        VAHINI_SPEC, COVERAGE_PLAN, DESIGN, RESULTS, BUGS_FOUND, ENVIRONMENT, INTERVIEW_NOTES
```

## License

MIT for code in this repository. Third-party code, when added, comes in only as git submodules under its own licence.
