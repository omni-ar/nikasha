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

**Temporary:** replaced by Mula's `start.S` and Pariksha's runner in Phase 1.

## D4. Exact version pins, checked by script

**Decision:** `check-env.sh` requires exact versions, not minimums. Python package pins come from `requirements.txt`, so there is only one list.

**Why:** `docs/RESULTS.md` will hold numbers, and a number is only reproducible with the tools that produced it.

## D5. Don't trust cocotb runner exit codes

**Observed:** in the environment check, a failing cocotb test (`TESTS=1 PASS=0 FAIL=1`) run through `cocotb_tools.runner` still exited with status 0.

**Decision:** Sakshi's regression scripts (Phase 3) will read the results file, not the process exit code, to decide pass or fail. A negative control will prove they do.
