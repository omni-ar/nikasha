# Bugs found

This log is for **genuine** bugs in the RTL (Vahini) or the reference model (Pratibimba) that the **testbench** found during development: symptom, seed, root cause, fix, commit. Nothing here is invented, and planted mutants don't count.

## Found by the testbench

**None.**

- The directed DMA tests passed on `model` and on `rtl` on their first run (commit `484c214`).
- The Sakshi constrained-random regression found no RTL/model disagreement on its first run (3 seeds), nor in any later run, including the full 200-seed regression ([RESULTS.md](RESULTS.md), Phase 3).

A clean first run is not proof of correct RTL. It's why the mutation checks exist: they show the same tests *do* fail when the RTL is wrong. See the mutant tables in RESULTS.md.

## Found another way (recorded for honesty, not counted above)

| What | How it was found | Fix |
|---|---|---|
| RTL: START checked its parameters against the *stored* MODE bit, not the MODE bit written together with START, so a chain START would run as a single transfer | **Code review**, while writing Pratibimba, before the RTL had ever been simulated | commit `46b2b1b` (in the first RTL commit). Reintroducing it makes 5 directed tests fail (DESIGN.md D17) |

## Testbench gaps found by planted bugs

These are weaknesses in the *tests*, exposed because a planted bug survived. Each was fixed in the testbench, never by removing the mutant.

| Planted bug that survived | Gap | Fix | Commit |
|---|---|---|---|
| Mula: trap exit doesn't restore `t3` | the C handler never happened to use `t3`, so the stale value survived | trap entry poisons caller-saved registers before calling C | `2789c37` |
| Mula: `mtimecmp` written without the guard value | no test created a half-written compare value that lies in the past | `timer_mtimecmp_update_never_glitches` | `9520167` |
| Vahini mutant 2: DONE not cleared on W1C | START clears DONE by itself, so the random regression never needed a W1C | random STATUS W1C checks after operations | `ae983c6` |
