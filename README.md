# Nikasha

A touchstone (Sanskrit *nikaṣa*) tests gold by the streak it leaves, and the same stone tests every piece. Nikasha runs the same C test source on several platforms: a C reference model, an RTL simulation, and bare-metal RISC-V. It fails if any of them disagree. It is a small version of the "write once, run on every pre-silicon platform" test infrastructure that SoC teams build.

> **Status: Phase 0 (skeleton).** The toolchain, environment check, lint and a QEMU smoke test work. None of the components below exist yet. This README only claims what the repository actually does, and the status table is updated as each phase lands.

## Components

| Name | Meaning | What it is |
|---|---|---|
| **Mula** (*mūla*, root) | the foundation | Bare-metal RV32 runtime: startup code, linker script, traps/interrupts, drivers |
| **Setu** (*setu*, bridge) | the bridge | Platform abstraction layer (HAL): the only API tests are allowed to use |
| **Vahini** (*vāhinī*, that which carries) | the carrier | The DMA engine RTL (Verilog) |
| **Pratibimba** (*pratibimba*, reflection) | the reflection | The C reference model of Vahini (golden model) |
| **Sakshi** (*sākṣī*, witness) | the witness | cocotb testbench: drivers, monitors, scoreboard, coverage |
| **Pariksha** (*parīkṣā*, examination) | the examination | Test framework and runner: registration, assertions, result reporting |

## Status

| Phase | Scope | State |
|---|---|---|
| 0 | Skeleton: environment check, lint, QEMU smoke test, CI | in progress |
| 1 | Mula + Pariksha on QEMU (bare metal: traps, timer, PLIC, Sv32 MMU) | not started |
| 2 | Vahini RTL + Pratibimba model + Setu; same DMA tests on `model` and `rtl` | not started |
| 3 | Sakshi: constrained random, functional coverage, mutation checks | not started |
| 4 | Stretch: same tests as firmware on the Ibex RTL core | not started |

## Running it

Requires WSL2 or native Ubuntu 24.04. Exact versions and setup are in [docs/ENVIRONMENT.md](docs/ENVIRONMENT.md).

```bash
make venv                 # project-local Python environment in .venv
make check-env            # verify pinned tool versions
make lint
make test PLATFORM=qemu   # Phase 0: toolchain smoke test + negative control
```

## License

MIT for code in this repository. Third-party code, when added, comes in only as git submodules under its own licence.
