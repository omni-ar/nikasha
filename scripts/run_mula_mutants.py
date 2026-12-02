#!/usr/bin/env python3
"""Planted-bug (mutation) check for the bare-metal runtime and its tests.

Each mutant is one small, deliberate bug in Mula. For each one, the tree is
copied to a temporary directory, the bug is applied there (the working tree
is never modified), and `make test PLATFORM=qemu` is run. A mutant is
"killed" if the run fails. A surviving mutant means the tests have a gap.

Each mutation must match its target text exactly once, so a mutant cannot
silently turn into a no-op when the code changes.

usage: scripts/run_mula_mutants.py [--out build/mula-mutants.md]
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IRP_ALL = ("    .irp n, 1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,"
           "24,25,26,27,28,29,30,31\n    lw")


@dataclass
class Mutant:
    name: str
    description: str
    path: str
    old: str
    new: str


MUTANTS = [
    Mutant("insn_len_always_4", "trap handler always skips 4 bytes (ignores compressed)",
           "mula/trap.c",
           "return ((first & 0x3u) == 0x3u) ? 4u : 2u;", "(void)first; return 4u;"),
    Mutant("restore_skips_t3", "trap exit does not restore x28 (t3)",
           "mula/trap_entry.S", IRP_ALL, IRP_ALL.replace(",28,", ",")),
    Mutant("restore_skips_a5", "trap exit does not restore x15 (a5)",
           "mula/trap_entry.S", IRP_ALL, IRP_ALL.replace(",15,", ",")),
    Mutant("mret_mstatus_not_restored", "trap exit does not write mstatus back",
           "mula/trap_entry.S",
           "    lw      t0, FRAME_STATUS(sp)\n    csrw    mstatus, t0\n",
           "    lw      t0, FRAME_STATUS(sp)\n"),
    Mutant("plic_no_complete", "PLIC dispatch never completes the claimed source",
           "mula/plic.c",
           "    plic_complete(VIRT_PLIC_CTX_M0, source);\n}", "    (void)0;\n}"),
    Mutant("plic_threshold_ignored", "PLIC threshold write always writes 0",
           "mula/plic.c", "PLIC_THRESHOLD_OFF), threshold);", "PLIC_THRESHOLD_OFF), 0u * threshold);"),
    Mutant("timer_disarm_noop", "clint_timer_disarm does nothing (interrupt storm)",
           "mula/clint.c", "    clint_set_mtimecmp(UINT64_MAX);", "    (void)0;"),
    Mutant("mtimecmp_no_guard", "mtimecmp: high then low, without parking low at all-ones",
           "mula/clint.c",
           "    mmio_write32(REG(CLINT_MTIMECMP0), 0xFFFFFFFFu);\n", ""),
    Mutant("mtimecmp_low_then_high", "mtimecmp: low then high, no guard",
           "mula/clint.c",
           "    mmio_write32(REG(CLINT_MTIMECMP0), 0xFFFFFFFFu);\n"
           "    mmio_write32(REG(CLINT_MTIMECMP0 + 4), (uint32_t)(when >> 32));\n"
           "    mmio_write32(REG(CLINT_MTIMECMP0), (uint32_t)when);\n",
           "    mmio_write32(REG(CLINT_MTIMECMP0), (uint32_t)when);\n"
           "    mmio_write32(REG(CLINT_MTIMECMP0 + 4), (uint32_t)(when >> 32));\n"),
    Mutant("pte_always_writable", "Sv32 4 KiB mappings always grant W",
           "mula/mmu_sv32.c",
           "l0[SV32_VPN0(va)] = make_pte(pa, flags | PTE_V | PTE_A | PTE_D);",
           "l0[SV32_VPN0(va)] = make_pte(pa, flags | PTE_W | PTE_V | PTE_A | PTE_D);"),
    Mutant("satp_mode_missing", "satp written without MODE=Sv32 (paging stays off)",
           "mula/mmu_sv32.c",
           "return SATP_MODE_SV32 | ((uint32_t)(uintptr_t)root >> 12);",
           "return ((uint32_t)(uintptr_t)root >> 12);"),
    Mutant("uart_rx_drops_data_ready", "uart_getc_nonblock ignores LSR.DR",
           "mula/uart_ns16550.c",
           "    if (!uart_rx_ready())\n        return -1;\n", ""),
]

FAIL_RE = re.compile(r"^PARIKSHA RESULT (\S+) FAIL")
PROBLEM_RE = re.compile(r"^nikasha_run: PROBLEM (.*)$")


def copy_tree(dst: str) -> None:
    ignore = shutil.ignore_patterns(".git", ".venv", "build", "__pycache__", ".pytest_cache")
    shutil.copytree(REPO, dst, ignore=ignore, dirs_exist_ok=True)


def run_make(tree: str, timeout_s: int) -> tuple[int, str]:
    py = os.path.join(REPO, ".venv", "bin", "python")
    cmd = ["make", "-s", "test", "PLATFORM=qemu", f"PY={py}", f"QEMU_TIMEOUT={timeout_s}"]
    p = subprocess.run(cmd, cwd=tree, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def evidence(output: str) -> str:
    fails = [m.group(1) for line in output.splitlines() if (m := FAIL_RE.match(line))]
    if fails:
        return ", ".join(fails)
    probs = [m.group(1) for line in output.splitlines() if (m := PROBLEM_RE.match(line))]
    return "; ".join(probs[:2]) if probs else "(build failed or no output)"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(REPO, "build", "mula-mutants.md"))
    ap.add_argument("--timeout", type=int, default=20, help="per-run QEMU timeout (s)")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory(prefix="nikasha-mut-") as base:
        tree = os.path.join(base, "baseline")
        copy_tree(tree)
        code, out = run_make(tree, args.timeout)
        if code != 0:
            print(out)
            print("baseline (no mutation) failed: mutation results would be meaningless")
            return 1
        print("baseline: PASS")

        rows = []
        for m in MUTANTS:
            tree = os.path.join(base, m.name)
            copy_tree(tree)
            path = os.path.join(tree, m.path)
            src = open(path, encoding="utf-8").read()
            n = src.count(m.old)
            if n != 1:
                print(f"{m.name}: target text found {n} times in {m.path}; fix the mutant")
                return 1
            open(path, "w", encoding="utf-8").write(src.replace(m.old, m.new))
            code, out = run_make(tree, args.timeout)
            killed = code != 0
            rows.append((m, killed, evidence(out) if killed else "-"))
            print(f"{m.name}: {'KILLED' if killed else 'SURVIVED'} ({rows[-1][2]})")

    killed_n = sum(k for _, k, _ in rows)
    lines = ["| Mutant | Planted bug | Result | Caught by |", "|---|---|---|---|"]
    for m, killed, ev in rows:
        lines.append(f"| `{m.name}` | {m.description} | {'killed' if killed else '**survived**'} | {ev} |")
    lines.append("")
    lines.append(f"{killed_n}/{len(rows)} mutants killed.")
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if killed_n == len(rows) else 1


if __name__ == "__main__":
    sys.exit(main())
