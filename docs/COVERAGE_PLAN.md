# Sakshi functional coverage plan

Written before the testbench. It lists what the constrained-random regression must exercise, how each bin is measured, and the target. Coverage is sampled from **what actually happened** (results read back from the RTL, and stalls observed by the monitor), not from what the generator intended.

## Sampling points

- **Per segment:** a single transfer, or one descriptor of a chain, that the engine actually started copying.
- **Per operation:** one programmed START, from setup to the engine going idle.

## Bins

| # | Coverpoint | Sampled | Bins | Count |
|---|---|---|---|---|
| 1 | `len` | per segment | `4` · `8–64` · `65–1024` · `>1024` (bytes) | 4 |
| 2 | `chain_len` | per chain operation | `1` · `2–3` · `4–8` descriptors | 3 |
| 3 | `err_code` | per operation ending with ERR | `1` · `2` · `3` · `4` · `5` | 5 |
| 4 | `irq_en × outcome` | per operation | {IRQ_EN 0, 1} × {done, error} | 4 |
| 5 | `abort_timing` | per operation ending with code 5 | `early` (BYTES_DONE < ⅓ of total) · `middle` · `late` (≥ ⅔) | 3 |
| 6 | `backpressure` | per operation, measured by the monitor | `none` (no grant stalls) · `light` (average stall ≤ 2 cycles per request) · `heavy` (> 2) | 3 |
| 7 | `overlap` | per segment | `yes` (source and destination ranges overlap) · `no` | 2 |
| 8 | `start_while_busy` | per operation | `issued` (a second START written while BUSY was 1) | 1 |
| | | | **Total** | **25** |

Notes:
- `chain_len` (note added after implementation): it is sampled only for chain operations that ran to completion (DONE), which is stricter than "per chain operation" above. See DESIGN.md D22.
- `len` buckets are in bytes; all legal lengths are multiples of 4, so `65–1024` starts at 68 in practice. The generator caps lengths at 2048 to keep run time down.
- `err_code` 1 and 2 can come from START-time checks or from a fetched descriptor; either counts.
- `abort_timing` uses the fraction of the operation's total bytes that BYTES_DONE reports. An abort written after the operation already finished is not an abort and isn't sampled.
- `backpressure` is classified from the stall cycles the monitor counted, so a "heavy" setting that by chance never stalled is not counted as heavy.

## Target

**100% of the 25 bins, each hit at least once, in the full regression** (`make regress`, 200 seeds). The regression script fails if any bin is empty. CI runs a smaller seed set and reports coverage without the 100% requirement. Any gap is explained in [RESULTS.md](RESULTS.md), not hidden.

## Checks behind every sample

Coverage only counts operations the scoreboard checked. After every operation the scoreboard compares the RTL against Pratibimba on:
- the whole memory window (every byte, not just the destination),
- STATUS: BUSY = 0, DONE, ERR, ERR_CODE,
- BYTES_DONE,
- the IRQ level.

The monitor also checks the memory protocol on every cycle (spec C9). A failed check fails the seed, and the seed is printed so it can be rerun with `SEED=<n>`.
