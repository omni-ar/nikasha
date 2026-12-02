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
