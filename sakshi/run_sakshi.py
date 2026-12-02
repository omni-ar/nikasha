#!/usr/bin/env python3
"""Build and run the Sakshi regression on Icarus Verilog.

Builds once, then splits the seeds across --jobs parallel simulations
("shards"). Each seed is independent and reproducible on its own
(`--seed N`), so sharding changes speed, not results. Shard results and
coverage are merged here.

The verdict comes from each shard's cocotb results XML and its SAKSHI
lines, never from the runner's exit code alone (docs/DESIGN.md D5: a
failing test was observed to exit 0).

usage:
  run_sakshi.py --seeds 1-200 [--ops 20] [--jobs 8] [--require-coverage]
  run_sakshi.py --seed 17                        # reproduce one seed
  run_sakshi.py --mutant LEN_OFF_BY_ONE --seeds 1-200 --stop-on-fail
"""

from __future__ import annotations

import argparse
import copy
import os
import re
import sys
import time
import xml.etree.ElementTree as ET
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
RTL = [os.path.join(REPO, "vahini", "rtl", f) for f in ("vahini.v", "vahini_apb.v")]


def parse_seed_spec(spec: str) -> list[int]:
    seeds: list[int] = []
    for part in spec.split(","):
        if "-" in part:
            a, b = part.split("-")
            seeds.extend(range(int(a), int(b) + 1))
        elif part:
            seeds.append(int(part))
    return seeds


def results_failures(path: str) -> int:
    """Failed/errored testcases in a cocotb results.xml (missing file = 1)."""
    if not os.path.exists(path):
        return 1
    root = ET.parse(path).getroot()
    return sum(1 for c in root.iter("testcase")
               if c.find("failure") is not None or c.find("error") is not None)


def run_shard(runner, build_dir: str, shard: int, seeds: list[int], args, env_base: dict) -> dict:
    test_dir = os.path.join(build_dir, f"shard{shard}")
    os.makedirs(test_dir, exist_ok=True)
    log = os.path.join(test_dir, "sim.log")
    results = os.path.join(test_dir, "results.xml")
    for f in (log, results):
        if os.path.exists(f):
            os.remove(f)
    env = dict(env_base, SEEDS=",".join(map(str, seeds)),
               COVERAGE_YAML=os.path.join(test_dir, "coverage.yml"))
    try:
        copy.copy(runner).test(test_module="test_vahini", hdl_toplevel="vahini",
                                  build_dir=build_dir, test_dir=test_dir, results_xml=results,
                                  extra_env=env, log_file=log, waves=args.waves)
    except Exception as exc:   # the runner may raise on failure; the verdict is parsed below
        print(f"run_sakshi: shard {shard}: runner raised {type(exc).__name__}: {exc}")
    text = open(log, encoding="utf-8", errors="replace").read() if os.path.exists(log) else ""
    return {"shard": shard, "seeds": seeds, "text": text, "xml_bad": results_failures(results),
            "log": log}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--seeds", default="1-5")
    g.add_argument("--seed", type=int)
    ap.add_argument("--ops", type=int, default=20)
    ap.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    ap.add_argument("--mutant", help="NIKASHA_MUT_<NAME> to define (see vahini/mutants.md)")
    ap.add_argument("--stop-on-fail", action="store_true")
    ap.add_argument("--require-coverage", action="store_true",
                    help="fail unless every coverage-plan bin was hit")
    ap.add_argument("--waves", action="store_true")
    ap.add_argument("--report", help="write a markdown summary here")
    args = ap.parse_args()

    os.environ["PYTHONPATH"] = HERE + os.pathsep + os.environ.get("PYTHONPATH", "")
    from cocotb_tools.runner import get_runner

    seeds = [args.seed] if args.seed is not None else parse_seed_spec(args.seeds)
    jobs = max(1, min(args.jobs, len(seeds)))
    tag = args.mutant or "default"
    build_dir = os.path.join(REPO, "build", "sakshi", tag)
    os.makedirs(build_dir, exist_ok=True)

    t0 = time.time()
    defines = {f"NIKASHA_MUT_{args.mutant}": 1} if args.mutant else {}
    runner = get_runner("icarus")
    runner.build(sources=RTL, hdl_toplevel="vahini", defines=defines,
                               build_dir=build_dir, timescale=("1ns", "1ps"), always=True,
                               waves=args.waves, log_file=os.path.join(build_dir, "build.log"))

    env_base = {"OPS_PER_SEED": str(args.ops), "STOP_ON_FAIL": "1" if args.stop_on_fail else "0",
                "PYTHONPATH": os.environ["PYTHONPATH"]}
    shards = [seeds[i::jobs] for i in range(jobs)]
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        outs = list(pool.map(lambda i: run_shard(runner, build_dir, i, shards[i], args, env_base), range(jobs)))
    wall = time.time() - t0

    seed_lines: dict[int, list[str]] = {}
    bins: dict[tuple[str, str], int] = defaultdict(int)
    problems: list[str] = []
    cycles = 0
    for o in outs:
        text = o["text"]
        if not re.search(r"SAKSHI SUMMARY", text):
            problems.append(f"shard {o['shard']}: no SAKSHI SUMMARY (simulation crashed?) see {o['log']}")
        if o["xml_bad"]:
            problems.append(f"shard {o['shard']}: results.xml reports a failed or missing testcase")
        current = None
        for line in text.splitlines():
            if "SAKSHI" not in line:
                continue
            line = line[line.index("SAKSHI"):]
            m = re.match(r"SAKSHI SEED (\d+) (PASS|FAIL)", line)
            if m:
                current = int(m.group(1))
                seed_lines.setdefault(current, []).append(line)
                if c := re.search(r"cycles=(\d+)", line):
                    cycles += int(c.group(1))
            elif line.startswith("SAKSHI   check failed") and current is not None:
                seed_lines[current].append(line)
            elif m := re.match(r"SAKSHI BIN (\S+) (\S+) (\d+)", line):
                bins[(m.group(1), m.group(2))] += int(m.group(3))

    failed = sorted(s for s, ls in seed_lines.items() if any(" FAIL" in l.split("op=")[0] for l in ls[:1]))
    for s in failed:
        for l in seed_lines[s]:
            print(l)
    passed = sorted(s for s in seed_lines if s not in failed)

    items: dict[str, list[tuple[str, int]]] = defaultdict(list)
    for (item, b), n in sorted(bins.items()):
        items[item].append((b, n))
    hit = sum(1 for n in bins.values() if n)
    total = len(bins)
    print(f"run_sakshi: mutant={tag} seeds_run={len(seed_lines)} pass={len(passed)} fail={len(failed)} "
          f"ops/seed={args.ops} cycles={cycles} jobs={jobs} wall={wall:.1f}s")
    for item, bl in items.items():
        h = sum(1 for _, n in bl if n)
        empty = [b for b, n in bl if n == 0]
        print(f"run_sakshi: coverage {item} {h}/{len(bl)}  "
              + " ".join(f"{b}:{n}" for b, n in bl) + (f"  EMPTY={empty}" if empty else ""))
    print(f"run_sakshi: coverage total {hit}/{total} ({100.0 * hit / total if total else 0:.1f}%)")

    if failed:
        problems.append(f"failing seeds: {failed}")
    if not args.stop_on_fail and len(seed_lines) != len(seeds):
        problems.append(f"only {len(seed_lines)} of {len(seeds)} seeds reported a result")
    if args.require_coverage and (total == 0 or hit != total):
        problems.append("coverage plan not closed")

    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write(f"seeds run: {len(seed_lines)}, pass: {len(passed)}, fail: {len(failed)}, "
                    f"ops/seed: {args.ops}, cycles: {cycles}, wall: {wall:.1f}s, jobs: {jobs}\n\n")
            f.write("| Coverpoint | Bins hit | Hits per bin |\n|---|---|---|\n")
            for item, bl in items.items():
                h = sum(1 for _, n in bl if n)
                f.write(f"| `{item}` | {h}/{len(bl)} | " + ", ".join(f"{b}: {n}" for b, n in bl) + " |\n")
            f.write(f"| **total** | **{hit}/{total}** | |\n")
            if failed:
                f.write("\nFailing seeds:\n\n")
                for s in failed:
                    f.write("\n".join(f"    {l}" for l in seed_lines[s]) + "\n")

    if problems:
        for p in problems:
            print(f"run_sakshi: PROBLEM {p}")
        print("run_sakshi: VERDICT FAIL")
        return 1
    print("run_sakshi: VERDICT PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
