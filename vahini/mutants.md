# Vahini planted bugs (mutants)

Each mutant is a deliberate bug behind an `ifdef` in the RTL. A normal build defines none of them. The verification is only trusted if **every** mutant is caught: a testbench that passes on buggy RTL proves nothing about correct RTL.

| # | Define | Where | Planted bug |
|---|---|---|---|
| 1 | `NIKASHA_MUT_LEN_OFF_BY_ONE` | `vahini.v`, `last_word` | the final-word test compares with 0 instead of 4, so one word too many is copied |
| 2 | `NIKASHA_MUT_DONE_NO_W1C` | `vahini_apb.v`, STATUS | writing 1 to DONE doesn't clear it |
| 3 | `NIKASHA_MUT_DESC_LAST_IGNORED` | `vahini.v`, `d_last` | the LAST flag is ignored, so the chain follows `next` forever |
| 4 | `NIKASHA_MUT_IRQ_WITHOUT_EN` | `vahini_apb.v`, `irq_o` | `irq = DONE \| ERR`, ignoring IRQ_EN |
| 5 | `NIKASHA_MUT_ABORT_NO_BYTES` | `vahini.v`, datapath | an abort resets BYTES_DONE to 0 instead of reporting progress |
| 6 | `NIKASHA_MUT_NO_ERR_LEN` | `vahini.v`, length checks | error code 2 is never raised; bad lengths run (and never end) |
| 7 | `NIKASHA_MUT_LANE_LOST_UNDER_BACKPRESSURE` | `vahini.v`, `mem_be` | after a read that had to wait for its grant, the following write drops byte lane 3; protocol-legal, only the data is wrong |

## Running

```
make mutants-rtl          # all 7: Sakshi seeds 1-200 (stop at first failure) + directed rtl tests
# one mutant, Sakshi only:
.venv/bin/python sakshi/run_sakshi.py --mutant DONE_NO_W1C --seeds 1-200 --stop-on-fail
# one mutant, directed tests only:
make test PLATFORM=rtl RTL_MUTANT=DONE_NO_W1C
```

Results (which seed and check caught each mutant): [docs/RESULTS.md](../docs/RESULTS.md), Phase 3.

## Lint

The default build is clean under `verilator --lint-only -Wall`. Mutants 2 and 3 drop logic on purpose, so their builds produce `UNUSEDPARAM`/`UNUSEDSIGNAL` warnings. That is expected and does not apply to the real design.
