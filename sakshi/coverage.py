"""Functional coverage for Sakshi, as defined in docs/COVERAGE_PLAN.md.

Plan items live under the "plan." prefix; helper coverpoints that only
feed the cross live under "helper." and are not counted.
"""

from __future__ import annotations

from cocotb_coverage.coverage import CoverCross, CoverPoint, coverage_db

LEN_BINS = ["4", "8-64", "65-1024", ">1024"]
CHAIN_BINS = ["1", "2-3", "4-8"]
ERR_BINS = [1, 2, 3, 4, 5]
ABORT_BINS = ["early", "middle", "late"]
BP_BINS = ["none", "light", "heavy"]

PLAN_ITEMS = [
    "plan.len", "plan.chain_len", "plan.err_code", "plan.irq_x_outcome",
    "plan.abort_timing", "plan.backpressure", "plan.overlap", "plan.start_while_busy",
]


def len_bin(n: int) -> str:
    if n == 4:
        return "4"
    if n <= 64:
        return "8-64"
    if n <= 1024:
        return "65-1024"
    return ">1024"


def chain_bin(n: int) -> str:
    return "1" if n == 1 else "2-3" if n <= 3 else "4-8"


def abort_bin(done: int, total: int) -> str:
    f = done / total if total else 0.0
    return "early" if f < 1 / 3 else "middle" if f < 2 / 3 else "late"


def bp_bin(requests: int, stalls: int) -> str:
    if stalls == 0:
        return "none"
    return "light" if stalls / requests <= 2.0 else "heavy"


@CoverPoint("plan.len", xf=lambda n, overlap: len_bin(n), bins=LEN_BINS)
@CoverPoint("plan.overlap", xf=lambda n, overlap: overlap, bins=[True, False])
def sample_segment(n: int, overlap: bool) -> None:
    """A segment the engine actually started copying."""


@CoverPoint("plan.chain_len", xf=lambda n: chain_bin(n), bins=CHAIN_BINS)
def sample_chain(n: int) -> None:
    """A chain that ran to completion."""


@CoverPoint("plan.err_code", xf=lambda code: code, bins=ERR_BINS)
def sample_error(code: int) -> None:
    pass


@CoverPoint("helper.irq_en", xf=lambda irq_en, outcome: irq_en, bins=[False, True])
@CoverPoint("helper.outcome", xf=lambda irq_en, outcome: outcome, bins=["done", "error"])
@CoverCross("plan.irq_x_outcome", items=["helper.irq_en", "helper.outcome"])
def sample_outcome(irq_en: bool, outcome: str) -> None:
    pass


@CoverPoint("plan.abort_timing", xf=lambda done, total: abort_bin(done, total), bins=ABORT_BINS)
def sample_abort(done: int, total: int) -> None:
    pass


@CoverPoint("plan.backpressure", xf=lambda requests, stalls: bp_bin(requests, stalls), bins=BP_BINS)
def sample_backpressure(requests: int, stalls: int) -> None:
    pass


@CoverPoint("plan.start_while_busy", xf=lambda issued: issued, bins=[True])
def sample_start_while_busy(issued: bool) -> None:
    pass


def plan_report() -> tuple[list[tuple[str, int, int, list]], int, int]:
    """Per plan item: (name, bins hit, bins total, empty bins); and totals."""
    rows, hit_total, size_total = [], 0, 0
    for name in PLAN_ITEMS:
        item = coverage_db[name]
        size = item.size
        hits = item.coverage
        empty = [b for b, n in item.detailed_coverage.items() if n == 0] if hasattr(item, "detailed_coverage") else []
        rows.append((name, hits, size, empty))
        hit_total += hits
        size_total += size
    return rows, hit_total, size_total


def plan_bins() -> list[tuple[str, str, int]]:
    """Every plan bin with its hit count, so parallel shards can be merged
    by summing (run_sakshi.py)."""
    out = []
    for name in PLAN_ITEMS:
        for b, n in coverage_db[name].detailed_coverage.items():
            out.append((name, str(b).replace(" ", ""), n))
    return out


def export(path: str) -> None:
    coverage_db.export_to_yaml(filename=path)
