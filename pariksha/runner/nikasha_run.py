#!/usr/bin/env python3
"""Pariksha host runner.

Launches one platform image, streams its console, answers HOST_SEND
requests, parses PARIKSHA lines and decides pass/fail. The verdict needs
*every* signal to agree: the declared test count, the per-test results, the
summary line and the process exit code. A run that crashes half-way, hangs,
or exits 0 while reporting a failure is a failure, never a pass.

Exit status: 0 = verdict pass, 1 = verdict fail, 2 = usage error.
"""

from __future__ import annotations

import argparse
import queue
import re
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field

BEGIN_RE = re.compile(r"^PARIKSHA BEGIN platform=(\S+) tests=(\d+)$")
RESULT_RE = re.compile(r"^PARIKSHA RESULT (\S+) (PASS|FAIL|SKIP)(?: (.*))?$")
SUMMARY_RE = re.compile(r"^PARIKSHA SUMMARY pass=(\d+) fail=(\d+) skip=(\d+)$")
HOST_SEND_RE = re.compile(r"^PARIKSHA HOST_SEND (\S+)$")
FATAL_RE = re.compile(r"^(MULA|PARIKSHA) FATAL (.*)$")


@dataclass
class Result:
    name: str
    status: str          # PASS | FAIL | SKIP
    detail: str


@dataclass
class Report:
    platform: str | None = None
    declared: int | None = None
    results: list[Result] = field(default_factory=list)
    summary: tuple[int, int, int] | None = None
    fatal: list[str] = field(default_factory=list)


def parse_lines(lines: list[str]) -> Report:
    """Parse console lines into a Report. Pure function, unit-tested."""
    rep = Report()
    for raw in lines:
        line = raw.rstrip("\r\n").strip("\r")
        if m := BEGIN_RE.match(line):
            rep.platform, rep.declared = m.group(1), int(m.group(2))
        elif m := RESULT_RE.match(line):
            rep.results.append(Result(m.group(1), m.group(2), m.group(3) or ""))
        elif m := SUMMARY_RE.match(line):
            rep.summary = (int(m.group(1)), int(m.group(2)), int(m.group(3)))
        elif m := FATAL_RE.match(line):
            rep.fatal.append(m.group(2))
    return rep


def verdict(rep: Report, exit_code: int | None, timed_out: bool,
            expect_fail: str | None = None) -> list[str]:
    """Return the list of problems; an empty list means the run passed.

    With expect_fail=NAME (negative control), the run passes only if NAME is
    the one and only failing test and the run otherwise behaved normally
    (exit code 1, complete, consistent).
    """
    problems: list[str] = []
    if timed_out:
        problems.append("timed out")
    if rep.fatal:
        problems.extend(f"fatal: {f}" for f in rep.fatal)
    if rep.declared is None:
        problems.append("no PARIKSHA BEGIN line")
    elif len(rep.results) != rep.declared:
        problems.append(f"incomplete: {len(rep.results)} results for {rep.declared} declared tests")

    names = [r.name for r in rep.results]
    dupes = sorted({n for n in names if names.count(n) > 1})
    if dupes:
        problems.append(f"duplicate test names: {', '.join(dupes)}")

    counts = (sum(r.status == "PASS" for r in rep.results),
              sum(r.status == "FAIL" for r in rep.results),
              sum(r.status == "SKIP" for r in rep.results))
    if rep.summary is None:
        problems.append("no PARIKSHA SUMMARY line")
    elif rep.summary != counts:
        problems.append(f"summary {rep.summary} disagrees with results {counts}")

    failed = [r.name for r in rep.results if r.status == "FAIL"]
    if expect_fail is None:
        if failed:
            problems.append(f"failed: {', '.join(failed)}")
        if exit_code != 0 and not timed_out:
            problems.append(f"exit code {exit_code}")
        if exit_code == 0 and failed:
            problems.append("exit code 0 despite failures (inconsistent)")
    else:
        if failed != [expect_fail]:
            problems.append(f"negative control: expected only {expect_fail} to fail, got {failed}")
        if exit_code != 1 and not timed_out:
            problems.append(f"negative control: expected exit code 1, got {exit_code}")
    return problems


def platform_command(platform: str, image: str, extra: list[str] | None = None) -> list[str]:
    if platform == "qemu":
        # -bios none: our code is first to run, in M-mode, at 0x8000_0000.
        return ["qemu-system-riscv32", "-machine", "virt", "-nographic",
                "-bios", "none", "-kernel", image] + (extra or [])
    # Host platforms (model, rtl, ibex) are ordinary executables.
    return [image] + (extra or [])


def run(cmd: list[str], timeout_s: float, log) -> tuple[list[str], int | None, bool]:
    """Run cmd, echo and log its output, answer HOST_SEND. Returns
    (lines, exit_code, timed_out)."""
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, bufsize=0)
    lines_q: queue.Queue[bytes | None] = queue.Queue()

    def reader() -> None:
        assert proc.stdout is not None
        for raw in iter(proc.stdout.readline, b""):
            lines_q.put(raw)
        lines_q.put(None)

    threading.Thread(target=reader, daemon=True).start()
    deadline = time.monotonic() + timeout_s
    lines: list[str] = []
    timed_out = False

    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            timed_out = True
            proc.kill()
            break
        try:
            raw = lines_q.get(timeout=min(remaining, 0.5))
        except queue.Empty:
            continue
        if raw is None:
            break
        line = raw.decode("utf-8", errors="replace").rstrip("\r\n").strip("\r")
        lines.append(line)
        print(line, flush=True)
        if log:
            log.write(line + "\n")
        if (m := HOST_SEND_RE.match(line)) and proc.stdin:
            proc.stdin.write(m.group(1).encode())
            proc.stdin.flush()

    try:
        code = proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        code = None
    if timed_out:
        code = None
    return lines, code, timed_out


def write_junit(path: str, platform: str, rep: Report, problems: list[str]) -> None:
    suite = ET.Element("testsuite", name=f"pariksha.{platform}")
    fails = skips = 0
    for r in rep.results:
        case = ET.SubElement(suite, "testcase", classname=platform, name=r.name)
        if r.status == "FAIL":
            ET.SubElement(case, "failure", message=r.detail)
            fails += 1
        elif r.status == "SKIP":
            ET.SubElement(case, "skipped", message=r.detail)
            skips += 1
    # Run-level problems (timeout, crash, inconsistency) get their own case
    # so CI shows them even when no individual test failed.
    run_problems = [p for p in problems if not p.startswith("failed:")]
    errors = 0
    if run_problems:
        case = ET.SubElement(suite, "testcase", classname=platform, name="pariksha_run")
        ET.SubElement(case, "error", message="; ".join(run_problems))
        errors = 1
    suite.set("tests", str(len(rep.results) + errors))
    suite.set("failures", str(fails))
    suite.set("skipped", str(skips))
    suite.set("errors", str(errors))
    ET.ElementTree(suite).write(path, encoding="utf-8", xml_declaration=True)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--platform", required=True)
    ap.add_argument("--image", required=True, help="ELF (qemu) or host executable")
    ap.add_argument("--timeout", type=float, default=60.0)
    ap.add_argument("--junit", help="write JUnit XML here")
    ap.add_argument("--log", help="write the console log here")
    ap.add_argument("--expect-fail", metavar="TEST",
                    help="negative control: pass only if TEST is the sole failure")
    ap.add_argument("--arg", action="append", default=[],
                    help="extra argument for the platform command (repeatable)")
    args = ap.parse_args(argv)

    log = open(args.log, "w", encoding="utf-8") if args.log else None
    try:
        lines, code, timed_out = run(platform_command(args.platform, args.image, args.arg),
                                     args.timeout, log)
    finally:
        if log:
            log.close()

    rep = parse_lines(lines)
    problems = verdict(rep, code, timed_out, args.expect_fail)
    if args.junit:
        write_junit(args.junit, args.platform, rep, problems)

    p, f, s = (sum(r.status == st for r in rep.results) for st in ("PASS", "FAIL", "SKIP"))
    print(f"nikasha_run: platform={args.platform} pass={p} fail={f} skip={s} exit={code}")
    if problems:
        for prob in problems:
            print(f"nikasha_run: PROBLEM {prob}")
        print("nikasha_run: VERDICT FAIL")
        return 1
    print("nikasha_run: VERDICT PASS" + (" (negative control failed as expected)" if args.expect_fail else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
