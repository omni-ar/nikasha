# Results

Raw numbers from real runs, each with the command and the commit it ran at. Nothing here is estimated. If a number isn't here, it hasn't been measured.

Environment: [ENVIRONMENT.md](ENVIRONMENT.md) (WSL2 Ubuntu 24.04, riscv64-unknown-elf-gcc 13.2.0, QEMU 8.2.2).

## Phase 1: bare metal on QEMU

Commit `d14fed5`, clean working tree, 2026-12-02.

### Platform tests

```
make clean && make test PLATFORM=qemu
```

| Metric | Value |
|---|---|
| Tests declared | 27 |
| Pass / fail / skip | 27 / 0 / 0 |
| QEMU exit code | 0 |
| Build + run wall time | 2.84 s |
| Image size (`riscv64-unknown-elf-size`) | text 18868 B, data 20 B, bss 36896 B |

All tests are in `tests/platform/`:

| Area | Tests | File |
|---|---|---|
| Traps (illegal 32/16-bit, ecall, ebreak 32/16-bit, misaligned ld/st, misaligned AMO, register preservation, mret/MIE) | 9 | `test_trap.c` |
| CLINT timer (monotonic mtime, periodic ticks, MIE gating, MTIE gating, mtimecmp glitch, wfi wake) | 6 | `test_timer.c` |
| PLIC (UART RX interrupt, polled claim/complete, threshold masking) | 3 | `test_plic.c` |
| Sv32 MMU (translate + remap, leaf fault, root fault, read-only page, software walk vs hardware, S-mode privilege) | 6 | `test_mmu.c` |
| NS16550A UART (scratch register, divisor latch banking, LSR.THRE) | 3 | `test_uart.c` |
| **Total** | **27** | |

### Negative control

```
make test-negative
```

The image built with `NEGATIVE_CONTROL=1` adds one test that fails on purpose. Result: `pass=27 fail=1 skip=0`, QEMU exit code 1, and the runner verdict passes only because `negative_control` was the sole failure. `make test PLATFORM=qemu NEGATIVE_CONTROL=1` (without `--expect-fail`) exits non-zero.

### Host runner unit tests

```
make test-runner
```

13 passed. They cover a clean run, CRLF line endings, a failure, exit code 0 despite a failure, a non-zero exit alone, a crash part-way through, a timeout, a summary mismatch, duplicate names, no output, and three negative-control cases.

### Planted bugs in Mula (mutation check)

```
make mutants-mula
```

Each mutant is one deliberate bug, applied to a temporary copy of the tree. A mutant is killed when `make test PLATFORM=qemu` fails.

| Mutant | Planted bug | Result | Caught by |
|---|---|---|---|
| `insn_len_always_4` | trap handler always skips 4 bytes (ignores compressed) | killed | fatal: unexpected exception (resumed mid-instruction); run incomplete |
| `restore_skips_t3` | trap exit does not restore x28 (t3) | killed | trap_preserves_registers |
| `restore_skips_a5` | trap exit does not restore x15 (a5) | killed | timer_periodic_ticks, trap_preserves_registers |
| `mret_mstatus_not_restored` | trap exit does not write mstatus back | killed | fatal: unexpected exception; run incomplete |
| `plic_no_complete` | PLIC dispatch never completes the claimed source | killed | plic_claim_complete_polled, plic_uart_rx_interrupt |
| `plic_threshold_ignored` | PLIC threshold write always writes 0 | killed | plic_threshold_masks_equal_priority |
| `timer_disarm_noop` | clint_timer_disarm does nothing (interrupt storm) | killed | timed out; incomplete: 10 results for 27 declared tests |
| `mtimecmp_no_guard` | mtimecmp: high then low, without parking low at all-ones | killed | timer_mtimecmp_update_never_glitches |
| `mtimecmp_low_then_high` | mtimecmp: low then high, no guard | killed | timer_mtimecmp_update_never_glitches |
| `pte_always_writable` | Sv32 4 KiB mappings always grant W | killed | mmu_readonly_page_rejects_store |
| `satp_mode_missing` | satp written without MODE=Sv32 (paging stays off) | killed | 5 of the 6 MMU tests |
| `uart_rx_drops_data_ready` | uart_getc_nonblock ignores LSR.DR | killed | timed out; incomplete: 6 results for 27 declared tests |

**12/12 killed.**

Two of these exposed real gaps in the tests before they were fixed (see [DESIGN.md](DESIGN.md), D10 and D14):

1. `restore_skips_t3` first **survived**. The C handler never happened to use t3, so the stale value went unnoticed. Fix: the trap entry now poisons caller-saved registers before calling C (commit `2789c37`).
2. `mtimecmp_low_first` (later split into `mtimecmp_no_guard` and `mtimecmp_low_then_high`) first **survived**. No test created the condition where a half-written mtimecmp is in the past. Fix: `timer_mtimecmp_update_never_glitches` (commit `9520167`).

### CI

GitHub Actions, `ubuntu-24.04`: check-env, lint, runner unit tests, `make test PLATFORM=qemu` and `make test-negative`. The latest run is on the repository's Actions page.

## Phase 2: same DMA tests on model and RTL

Commit `32fce72`, clean working tree, 2026-12-02.

### One test source, three platforms

```
make clean
make test PLATFORM=qemu
make test PLATFORM=model
make test PLATFORM=rtl
```

The 25 directed DMA tests in `tests/dma/` (4 source files) are compiled unchanged into all three images.

| Platform | What runs the DMA tests | Pass | Fail | Skip | Build + run |
|---|---|---|---|---|---|
| `qemu` | (no DMA engine) | 27 platform tests | 0 | 25 DMA tests, reason `missing CAP_DMA` | 3.77 s |
| `model` | Pratibimba (C reference model) | 25 | 0 | 0 | 2.48 s |
| `rtl` | Vahini RTL in Verilator, APB BFM, random-latency memory | 25 | 0 | 0 | 11.54 s (incl. Verilator build) |

### RTL across back-pressure levels and seeds

```
NIKASHA_BP=<none|light|heavy> NIKASHA_SEED=<n> make test PLATFORM=rtl
```

Back-pressure levels: none = grant immediately, response after 1 cycle; light = 0–2 cycle grant delay, 1–3 cycle latency; heavy = 0–8 and 1–8.

| Back-pressure | Seeds | Result (each seed) | Total cycles per run |
|---|---|---|---|
| none | 1–5 | 25/25 pass | 11819 (identical: no randomness used) |
| light | 1–5 | 25/25 pass | 22823 – 23100 |
| heavy | 1–5 | 25/25 pass | 53542 – 54281 |

The harness also checks the memory protocol on every cycle (request stable until grant, word-aligned, one outstanding request). No violation was reported in any run.

### Lint

```
make lint
```

`verilator --lint-only -Wall --top-module vahini vahini/rtl/*.v`: no warnings.

### A bug found in review, and the tests that catch it

While writing Pratibimba, I found that the RTL checked START's parameters against the stored MODE bit, not the MODE bit in the same CTRL write ([DESIGN.md](DESIGN.md) D17). It was fixed before the first RTL run. Reintroducing it on purpose makes 5 directed tests fail on `rtl`: both chain tests, `dma_error_4_misaligned_descriptor_pointer`, `dma_error_bad_descriptor_fields` and `dma_error_3_bus_error_on_descriptor_fetch`.

## Phase 3: Sakshi constrained-random regression, coverage, RTL mutants

Commit `2e0ab44`, clean working tree, 2026-12-02. Simulator: Icarus Verilog 12.0 with cocotb 2.1.0 and cocotb-coverage 2.0. Scoreboard: Pratibimba via ctypes.

### Full regression

```
make regress        # 200 seeds x 20 operations, coverage plan must close
```

| Metric | Value |
|---|---|
| Seeds | 200 (1–200) |
| Operations | 4000 (20 per seed) |
| Seeds passing | 200 / 200 |
| Scoreboard mismatches / protocol violations | 0 / 0 |
| Simulated cycles | 9,524,487 |
| Wall time | 1188.8 s with 16 shards, while the machine was also building Ibex (Phase 4 probing). An earlier run of the same RTL and testbench without that load took 260.2 s with 12 shards and produced the identical cycle count, 9,524,487. |

The identical cycle count across the two runs (different shard counts) shows the regression is deterministic. Single-seed reproduction was also checked: seed 7 = 42,400 cycles in the sharded run and alone (`make sakshi SEED=7`).

### Functional coverage ([COVERAGE_PLAN.md](COVERAGE_PLAN.md))

**25 / 25 bins (100%).** Hits per bin:

| Coverpoint | Bins hit | Hits per bin |
|---|---|---|
| `len` (per started segment) | 4/4 | 4: 1683 · 8–64: 1775 · 65–1024: 1820 · >1024: 1853 |
| `chain_len` (completed chains) | 3/3 | 1: 519 · 2–3: 488 · 4–8: 453 |
| `err_code` | 5/5 | 1: 188 · 2: 184 · 3: 396 · 4: 96 · 5: 410 |
| `irq_en × outcome` | 4/4 | (0, done): 1418 · (0, error): 638 · (1, done): 1308 · (1, error): 636 |
| `abort_timing` | 3/3 | early: 160 · middle: 125 · late: 125 |
| `backpressure` (measured) | 3/3 | none: 1246 · light: 1268 · heavy: 1175 |
| `overlap` (per started segment) | 2/2 | yes: 799 · no: 6332 |
| `start_while_busy` | 1/1 | issued: 73 |

### RTL mutants ([vahini/mutants.md](../vahini/mutants.md))

```
make mutants-rtl    # Sakshi seeds 1-200 stopping at the first failure, plus the 25 directed rtl tests
```

| # | Mutant | Planted bug | Sakshi: first failing seed | Failed check | Directed rtl tests that fail |
|---|---|---|---|---|---|
| 1 | `LEN_OFF_BY_ONE` | copies one word too many | seed 1, op 2 | BYTES_DONE rtl=8 model=4 | 9/25 |
| 2 | `DONE_NO_W1C` | DONE not cleared on W1C | seed 1, op 19 | after W1C 0x2: STATUS rtl=0x2 model=0x0 | 2/25: `dma_chain_3_descriptors_irq_only_on_last`, `dma_irq_level_follows_enable_and_w1c` |
| 3 | `DESC_LAST_IGNORED` | LAST bit ignored | seed 1, op 8 | STATUS rtl=0x16 model=0x2 | 2/25: both chain tests |
| 4 | `IRQ_WITHOUT_EN` | IRQ ignores IRQ_EN | seed 1, op 0 | IRQ rtl=1 model=0 | 1/25: `dma_irq_level_follows_enable_and_w1c` |
| 5 | `ABORT_NO_BYTES` | abort zeroes BYTES_DONE | seed 1, op 0 | memory differs in 12 bytes (model stopped at the RTL's claimed 0 bytes) | 1/25: `dma_abort_mid_transfer_reports_progress` |
| 6 | `NO_ERR_LEN` | error code 2 never raised | seed 1, op 12 | timeout: still BUSY after 20870 cycles | 3/25 |
| 7 | `LANE_LOST_UNDER_BACKPRESSURE` | byte lane 3 dropped after a stalled read | seed 1, op 0 | memory differs in 3 bytes | run stopped: harness protocol check (`mem_be` must be `1111`) |

**7 / 7 caught by Sakshi.** Wall time 205.7 s.

**Mutant 2 first survived.** Before commit `ae983c6`, `DONE_NO_W1C` survived all 200 seeds: START clears DONE on its own (spec C3), so the random regression never needed to W1C-clear it. The testbench was fixed (random STATUS W1C checks); the mutant list was not touched. See [BUGS_FOUND.md](BUGS_FOUND.md).

### CI

On every push: the same flow plus `make regress-ci` (24 seeds) and `make mutants-rtl`. On GitHub's `ubuntu-24.04` runner (4 cores) these took 27 s and 44 s; the whole job took about 2.5 minutes (run for commit `2e0ab44`). The full 200-seed regression runs nightly and on demand (`.github/workflows/regress.yml`).

## Phase 4: the same tests as firmware on the Ibex RTL core

Commit `7bdfb73`, clean working tree, 2026-12-02. Ibex: `third_party/ibex` at `a99f3d294090e3b975d66d7a1c4c0e9b13c754e8`, simulated with Verilator 5.020 together with the Vahini RTL.

```
make clean
make test PLATFORM=ibex
make test-ibex-negative
```

| Metric | Value |
|---|---|
| Tests in the image | 52 (the 27 platform tests + the 25 DMA tests, same sources as on QEMU/model/rtl) |
| Pass / fail / skip | **33 / 0 / 19** |
| Passing | all 25 DMA tests, 8 of 9 trap tests |
| Simulated cycles | 926,442 |
| Wall time (clean: Ibex file list, Verilator build, firmware, run) | 20.4 s |
| Firmware size | text 33456 B, data 16 B, bss 36896 B |
| Negative control (`make test-ibex-negative`) | pass=33 fail=1 skip=19; exit code 1; the runner accepts only because `negative_control` is the sole failure |

Skip reasons, as printed by the run:

| Count | Reason |
|---|---|
| 6 | `missing CAP_MMU` (Ibex has no S-mode or MMU) |
| 6 | `missing CAP_TIMER_IRQ` (no CLINT in this system) |
| 3 | `missing CAP_UART` |
| 3 | `missing CAP_UART,CAP_UART_RX,CAP_PLIC` |
| 1 | `no A extension in this build` (misaligned AMO test; Ibex is RV32IMC) |

## All platforms at the final commit

Commit `7bdfb73`, clean build of each platform. Vahini, Pratibimba, Sakshi, the Verilator harness and `tests/dma/` are unchanged since commit `2e0ab44` (`git diff 2e0ab44 7bdfb73` on those paths is empty), so the Phase 3 regression and RTL mutant results above apply to the final code.

| Command | Pass | Fail | Skip | Wall | Cycles |
|---|---|---|---|---|---|
| `make test PLATFORM=qemu` | 27 | 0 | 25 | 4.4 s | |
| `make test-negative` | 27 | 1 (planted) | 25 | 4.3 s | |
| `make test PLATFORM=model` | 25 | 0 | 0 | 2.8 s | |
| `make test PLATFORM=rtl` | 25 | 0 | 0 | 13.4 s | 23,100 |
| `make test PLATFORM=ibex` | 33 | 0 | 19 | 20.4 s | 926,442 |
| `make test-ibex-negative` | 33 | 1 (planted) | 19 | 6.4 s | 930,786 |
| `make mutants-mula` | 12/12 mutants killed | | | 137 s | |

## Bugs

Genuine RTL or model bugs found by the testbench: **0**. One RTL bug (START checked against the stored MODE bit) was found by **code review** before the RTL was first simulated. Three planted bugs first survived and exposed gaps in the tests, all fixed. Details: [BUGS_FOUND.md](BUGS_FOUND.md).
