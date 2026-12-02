# Environment

Every result in this repository was produced with the versions below.
`make check-env` (which runs `scripts/check-env.sh`) verifies them exactly, not as minimums. If a version is changed on purpose, update this file and the pins in `scripts/check-env.sh` in the same commit.

## Host

| Item | Value |
|---|---|
| Host OS | Windows 11, building inside WSL2 |
| Linux | Ubuntu 24.04.2 LTS (WSL2 kernel 6.6.87.2) |
| CI | GitHub Actions `ubuntu-24.04` |
| Repo location | `~/nikasha` inside WSL, not under `/mnt/c` or `/mnt/d` (see [DESIGN.md](DESIGN.md), D1) |

## Pinned versions

| Tool | Version | Ubuntu package | Used for |
|---|---|---|---|
| `riscv64-unknown-elf-gcc` | 13.2.0 | `gcc-riscv64-unknown-elf` 13.2.0-11ubuntu1+12 | bare-metal RV32 builds (Mula, QEMU tests) |
| `qemu-system-riscv32` | 8.2.2 | `qemu-system-misc` 1:8.2.2+ds-0ubuntu1.18 | `virt` machine, bare-metal tests |
| Verilator | 5.020 | `verilator` 5.020-1 | RTL lint, C++ simulation harness (`rtl` platform) |
| Icarus Verilog | 12.0 | `iverilog` 12.0-2build2 | simulator for the cocotb testbench (Sakshi) |
| GNU Make | 4.3 | `build-essential` | build entry point |
| g++ | 13.3.0 | `build-essential` | Verilator harness, Pratibimba host builds |
| Python | 3.12.3 (3.10+ required) | system | venv base |
| cocotb | 2.1.0 | venv (`requirements.txt`) | testbench framework |
| cocotb-coverage | 2.0 | venv | functional coverage |
| pytest | 9.2.0 | venv | Python-side tests |
| FuseSoC | 2.4.3 | venv | resolves the Ibex file list (Phase 4); the version Ibex itself pins |
| lowRISC Ibex | commit `a99f3d294090e3b975d66d7a1c4c0e9b13c754e8` | git submodule `third_party/ibex` (shallow) | RTL CPU for the `ibex` platform (Apache-2.0, unmodified) |

## RV32 target flags

`-march=rv32imac_zicsr -mabi=ilp32` (QEMU). The Ibex firmware uses `-march=rv32imc_zicsr -mabi=ilp32`: Ibex has no A extension.

The Ubuntu toolchain is a multilib build. For these flags it selects `rv32imac/ilp32`, giving `/usr/lib/gcc/riscv64-unknown-elf/13.2.0/rv32imac/ilp32/libgcc.a`. `check-env.sh` proves this by linking a 64-bit division, which on RV32 needs libgcc's `__udivdi3`.

## Setup from scratch

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends build-essential file \
  gcc-riscv64-unknown-elf qemu-system-misc verilator iverilog python3-venv python3-pip
git clone --recurse-submodules --shallow-submodules https://github.com/omni-ar/nikasha.git ~/nikasha
cd ~/nikasha
make venv        # creates .venv and installs requirements.txt
make check-env
```

`shellcheck` is optional locally; `make lint` uses it when present, and CI always installs it.

## Measured footprint (dev machine, 2026-12-02)

- apt install: 157 MB downloaded, 635 MB added on disk (from apt's own report)
- `.venv`: 49 MB before Phase 4; 105 MB with FuseSoC and its dependencies
- `third_party/ibex` (shallow submodule): 51 MB
- `build/` after building and running every platform: 146 MB (`make clean` removes it)
- Ibex builds with the pinned Verilator 5.020 with no extra system packages: Nikasha's harness doesn't use Ibex's ELF loader (needs `libelf`) or FST waves (needs `zlib`).
- Build outputs live only under `build/` (removed by `make clean`). Waveform dumps are off by default.

## Known incompatibility: cocotb 2.1 and Verilator 5.020

The cocotb testbench runs on **Icarus**, not Verilator. With the pinned versions, building a cocotb test on Verilator fails while compiling cocotb's Verilator glue:

```
cocotb/share/lib/verilator/verilator.cpp:180:31: error: 'clearEvalNeeded' is not a member of 'VerilatedVpi'
cocotb/share/lib/verilator/verilator.cpp:181:31: error: 'doInertialPuts' is not a member of 'VerilatedVpi'
```

cocotb 2.1 expects Verilator VPI functions that 5.020 doesn't have. The options were to build a newer Verilator from source or use Icarus for cocotb. Icarus was chosen (see [DESIGN.md](DESIGN.md), D2). Verilator 5.020 is still used for lint and for the `rtl` platform's C++ harness, which doesn't involve cocotb.
