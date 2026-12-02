#!/usr/bin/env python3
"""RTL mutation check: every planted Vahini bug must be caught.

For each mutant (vahini/mutants.md):
  1. Sakshi constrained-random regression with that bug defined, stopping
     at the first failing seed: records the seed, the operation and the
     check that failed.
  2. The 25 directed DMA tests on the rtl platform with the same bug:
     records which directed tests fail.

A mutant that Sakshi does not catch means the testbench has a gap; the
script exits non-zero and the gap must be fixed in the testbench.

usage: scripts/run_rtl_mutants.py [--seeds 1-200] [--jobs 8] [--out build/rtl-mutants.md]
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = os.path.join(REPO, ".venv", "bin", "python")

MUTANTS = [
    ("LEN_OFF_BY_ONE", "off-by-one on LEN: copies one word too many"),
    ("DONE_NO_W1C", "DONE not cleared on W1C"),
    ("DESC_LAST_IGNORED", "descriptor LAST bit ignored"),
    ("IRQ_WITHOUT_EN", "IRQ asserted without IRQ_EN"),
    ("ABORT_NO_BYTES", "ABORT does not report BYTES_DONE"),
    ("NO_ERR_LEN", "error code 2 never raised"),
    ("LANE_LOST_UNDER_BACKPRESSURE", "one byte lane lost under back-pressure"),
]


def run(cmd: list[str]) -> tuple[int, str]:
    p = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def sakshi(name: str, seeds: str, jobs: int) -> tuple[bool, str, str]:
    code, out = run([PY, "sakshi/run_sakshi.py", "--mutant", name, "--seeds", seeds,
                     "--jobs", str(jobs), "--stop-on-fail"])
    fails = re.findall(r"^SAKSHI SEED (\d+) FAIL op=(\d+)", out, re.M)
    checks = re.findall(r"^SAKSHI   check failed: (.*)$", out, re.M)
    if not fails:
        return False, "-", "-"
    seed, op = min((int(s), int(o)) for s, o in fails)
    # The check lines of the lowest failing seed come right after its FAIL line.
    block = out.split(f"SAKSHI SEED {seed} FAIL", 1)[1]
    first = re.findall(r"^SAKSHI   check failed: (.*)$", block, re.M)
    return True, f"seed {seed}, op {op}", (first or checks or ["?"])[0]


def directed(name: str) -> str:
    code, out = run(["make", "-s", "test", "PLATFORM=rtl", f"RTL_MUTANT={name}"])
    fails = re.findall(r"^PARIKSHA RESULT (\S+) FAIL", out, re.M)
    fatal = re.findall(r"^PARIKSHA FATAL (.*)$", out, re.M)
    if fails:
        return f"{len(fails)}/25: " + ", ".join(fails)
    if fatal:
        return f"run stopped: {fatal[0]}"
    return "none" if code == 0 else "run failed (see build log)"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--seeds", default="1-200")
    ap.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    ap.add_argument("--out", default=os.path.join(REPO, "build", "rtl-mutants.md"))
    args = ap.parse_args()

    rows, survivors = [], []
    for i, (name, desc) in enumerate(MUTANTS, 1):
        caught, where, check = sakshi(name, args.seeds, args.jobs)
        d = directed(name)
        print(f"mutant {i} {name}: sakshi={'CAUGHT ' + where if caught else 'SURVIVED'} | {check} | directed: {d}",
              flush=True)
        rows.append((i, name, desc, caught, where, check, d))
        if not caught:
            survivors.append(name)

    lines = ["| # | Mutant (`NIKASHA_MUT_*`) | Planted bug | Sakshi: first failing seed | Failed check | Directed tests (rtl) that fail |",
             "|---|---|---|---|---|---|"]
    for i, name, desc, caught, where, check, d in rows:
        lines.append(f"| {i} | `{name}` | {desc} | {where if caught else '**survived**'} | {check} | {d} |")
    lines.append("")
    lines.append(f"{len(MUTANTS) - len(survivors)}/{len(MUTANTS)} mutants caught by Sakshi "
                 f"(seeds {args.seeds}, stopping at the first failure).")
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main())
