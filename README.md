# Nikasha

A touchstone (Sanskrit *nikaṣa*) tests gold by the streak it leaves, and the same stone tests every piece. Nikasha runs the same C test source on several platforms: a C reference model, an RTL simulation, and bare-metal RISC-V. It fails if any of them disagree. It is a small version of the "write once, run on every pre-silicon platform" test infrastructure that SoC teams build.

> **Status: Phase 1 done** (bare-metal runtime and test framework on QEMU). The DMA engine, its reference model and the `model`/`rtl` platforms come in Phase 2. This README only claims what the repository actually does.

## Components

| Name | Meaning | What it is | State |
|---|---|---|---|
| **Mula** (*mūla*, root) | the foundation | Bare-metal RV32 runtime: startup code, linker script, traps/interrupts, drivers | done |
| **Setu** (*setu*, bridge) | the bridge | Platform abstraction layer (HAL): the only API tests are allowed to use | qemu backend |
| **Vahini** (*vāhinī*, that which carries) | the carrier | The DMA engine RTL (Verilog) | Phase 2 |
| **Pratibimba** (*pratibimba*, reflection) | the reflection | The C reference model of Vahini (golden model) | Phase 2 |
| **Sakshi** (*sākṣī*, witness) | the witness | cocotb testbench: drivers, monitors, scoreboard, coverage | Phase 3 |
| **Pariksha** (*parīkṣā*, examination) | the examination | Test framework and runner: registration, assertions, result reporting | done |

## Status

| Phase | Scope | State |
|---|---|---|
| 0 | Skeleton: environment check, lint, CI | done |
| 1 | Mula + Pariksha on QEMU: traps, CLINT timer, PLIC, Sv32 MMU, UART | done |
| 2 | Vahini RTL + Pratibimba model + Setu; same DMA tests on `model` and `rtl` | not started |
| 3 | Sakshi: constrained random, functional coverage, RTL mutation checks | not started |
| 4 | Stretch: same tests as firmware on the Ibex RTL core | not started |

## How Phase 1 is verified

- **27 bare-metal tests** on `qemu-system-riscv32 -machine virt -bios none`: traps (illegal 32/16-bit, ecall, ebreak, misaligned access, register preservation), CLINT timer (periodic ticks, each enable layer, a 64-bit `mtimecmp` update glitch, `wfi`), PLIC (UART RX as an external interrupt, claim/complete, threshold), Sv32 (S-mode translation, page faults with `stval`/`sepc`, read-only pages, software walk vs hardware), and NS16550A registers.
- **Every signal must agree:** the host runner passes a run only if the declared test count, the per-test results, the summary line and QEMU's exit code are all consistent. Hangs, crashes and partial runs fail.
- **Negative control:** `make test-negative` builds an image with a test that fails on purpose and requires that exactly that test fails.
- **Planted bugs:** `make mutants-mula` applies 12 deliberate bugs to Mula, one at a time; all 12 make the tests fail. Two of them first survived, which exposed real gaps in the tests, and both were fixed ([docs/RESULTS.md](docs/RESULTS.md)).

Numbers, commands and commits: [docs/RESULTS.md](docs/RESULTS.md). Design decisions: [docs/DESIGN.md](docs/DESIGN.md).

## Running it

Requires WSL2 or native Ubuntu 24.04. Exact versions and setup are in [docs/ENVIRONMENT.md](docs/ENVIRONMENT.md).

```bash
make venv                 # project-local Python environment in .venv
make check-env            # verify pinned tool versions
make lint
make test PLATFORM=qemu   # 27 bare-metal tests on QEMU
make test-negative        # a planted failure must turn the run red
make test-runner          # host runner unit tests
make mutants-mula         # planted bugs in Mula must each be caught
```

## Repository map (so far)

```
mula/        start.S, link.ld, trap_entry.S, trap.c, uart_ns16550.c, clint.c, plic.c, mmu_sv32.c
setu/        include/setu.h (HAL + capabilities), qemu/ backend
pariksha/    pariksha.h (TEST, CHECK_EQ), pariksha.c, runner/ (Python host runner + tests)
tests/       platform/ (trap, timer, plic, mmu, uart), pariksha/negative_control.c
scripts/     check-env.sh, run_mula_mutants.py
docs/        ENVIRONMENT, DESIGN, RESULTS, INTERVIEW_NOTES
```

## License

MIT for code in this repository. Third-party code, when added, comes in only as git submodules under its own licence.
