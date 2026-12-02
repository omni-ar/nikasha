"""Constrained-random operations for Vahini.

Every choice comes from one random.Random seeded per seed, so the same
seed always produces the same sequence of operations.

Constraints (docs/COVERAGE_PLAN.md):
- addresses word-aligned and inside the memory window; data and
  descriptors live in separate areas so a transfer never overwrites the
  chain it is executing;
- lengths drawn bucket-first (4 / 8-64 / 65-1024 / >1024, capped at 2048)
  so every bucket is equally likely regardless of its width;
- a controlled share of overlapping source/destination ranges;
- chains of 1-8 descriptors (bucket-first: 1 / 2-3 / 4-8), random
  IRQ_ON_COMPLETE on intermediate descriptors, random reserved bits;
- random IRQ_EN, random abort timing, occasional illegal programming,
  occasional bus-error injection, START while busy, random back-pressure.
"""

from __future__ import annotations

import random
from dataclasses import dataclass, field

from pratibimba_ctypes import DESC_IRQ, DESC_LAST

MEM_BASE = 0x80000000
MEM_SIZE = 0x10000                     # 64 KiB window
DATA_LO, DATA_HI = 0x0000, 0xC000      # offsets for data buffers
DESC_LO, DESC_HI = 0xC000, 0x10000     # offsets for descriptors

LEN_BUCKETS = [(4, 4), (8, 64), (68, 1024), (1028, 2048)]
CHAIN_BUCKETS = [(1, 1), (2, 3), (4, 8)]
BP_LEVELS = ["none", "light", "heavy"]

# Rough cycles per word / per descriptor fetch, used only to pick abort
# delays that spread across a transfer.
WORD_CYCLES = {"none": 6, "light": 10, "heavy": 22}
FETCH_CYCLES = {"none": 12, "light": 20, "heavy": 44}


@dataclass
class Segment:
    src: int
    dst: int
    length: int

    @property
    def overlaps(self) -> bool:
        return self.src < self.dst + self.length and self.dst < self.src + self.length


@dataclass
class Op:
    mode: int                               # 0 single, 1 chain
    irq_en: bool
    bp: str
    segments: list[Segment] = field(default_factory=list)
    # single-mode register values (may be illegal on purpose)
    src: int = 0
    dst: int = 0
    length: int = 0
    # chain
    desc_ptr: int = 0
    descriptors: list[tuple[int, int, int, int, int]] = field(default_factory=list)  # (addr, src, dst, len, next|flags)
    # perturbations
    illegal: str | None = None              # which illegal programming, if any
    err_addr: int | None = None             # responder/model bus-error address
    abort_delay: int | None = None          # cycles after START before ABORT
    busy_start: tuple[int, int, int] | None = None   # (src, dst, len) of the ignored START
    est_cycles: int = 0

    @property
    def total_bytes(self) -> int:
        return sum(s.length for s in self.segments)

    def describe(self) -> str:
        parts = [f"mode={'chain' if self.mode else 'single'}", f"irq_en={int(self.irq_en)}", f"bp={self.bp}"]
        if self.mode:
            parts.append(f"desc_ptr={self.desc_ptr:#x} n={len(self.descriptors)}")
        else:
            parts.append(f"src={self.src:#x} dst={self.dst:#x} len={self.length}")
        for name in ("illegal", "err_addr", "abort_delay", "busy_start"):
            v = getattr(self, name)
            if v is not None:
                parts.append(f"{name}={v if not isinstance(v, int) else hex(v) if name == 'err_addr' else v}")
        return " ".join(parts)


def rand_len(rng: random.Random, cap: int = 2048) -> int:
    lo, hi = rng.choice(LEN_BUCKETS)
    hi = min(hi, cap)
    lo = min(lo, hi)
    return rng.randrange(lo, hi + 1, 4)


def rand_range(rng: random.Random, n: int, avoid: list[tuple[int, int]]) -> int:
    """A word-aligned start offset for n bytes in the data area, not
    overlapping any (start, end) in avoid."""
    for _ in range(200):
        start = rng.randrange(DATA_LO, DATA_HI - n + 1, 4)
        if all(start + n <= a or b <= start for a, b in avoid):
            return start
    return rng.randrange(DATA_LO, DATA_HI - n + 1, 4)   # give up on avoidance


def single_segment(rng: random.Random, overlap: bool) -> Segment:
    n = rand_len(rng)
    src = rand_range(rng, n, [])
    if overlap and n > 4:
        for _ in range(100):
            k = rng.randrange(-n + 4, n, 4)
            dst = src + k
            if k != 0 and DATA_LO <= dst and dst + n <= DATA_HI:
                return Segment(MEM_BASE + src, MEM_BASE + dst, n)
    dst = rand_range(rng, n, [(src, src + n)])
    return Segment(MEM_BASE + src, MEM_BASE + dst, n)


def generate(rng: random.Random) -> Op:
    op = Op(mode=0, irq_en=rng.random() < 0.5, bp=rng.choice(BP_LEVELS))
    kind = rng.random()

    if kind < 0.45:
        # ---- single transfer ----
        seg = single_segment(rng, overlap=rng.random() < 0.3)
        op.segments = [seg]
        op.src, op.dst, op.length = seg.src, seg.dst, seg.length
    else:
        # ---- descriptor chain ----
        op.mode = 1
        lo, hi = rng.choice(CHAIN_BUCKETS)
        count = rng.randint(lo, hi)
        budget = 6144
        for _ in range(count):
            n = rand_len(rng, cap=max(4, min(2048, budget)))
            budget = max(4, budget - n)
            op.segments.append(single_segment_fixed(rng, n, overlap=rng.random() < 0.1))
        slots = rng.sample(range(DESC_LO, DESC_HI, 16), count)
        addrs = [MEM_BASE + s for s in slots]
        for i, seg in enumerate(op.segments):
            rsvd = rng.choice([0, 0, 0, 4, 8, 12])       # reserved bits [3:2] must be ignored
            if i == count - 1:
                flags = DESC_LAST | (DESC_IRQ if rng.random() < 0.5 else 0)
                nxt = MEM_BASE + rng.randrange(DESC_LO, DESC_HI, 16)   # ignored after LAST
            else:
                flags = DESC_IRQ if rng.random() < 0.25 else 0
                nxt = addrs[i + 1]
            op.descriptors.append((addrs[i], seg.src, seg.dst, seg.length, nxt | flags | rsvd))
        op.desc_ptr = addrs[0]

    # ---- perturbations (at most one "error" kind per op) ----
    p = rng.random()
    if p < 0.12:
        make_illegal(rng, op)
    elif p < 0.22:
        op.err_addr = pick_error_addr(rng, op)

    op.est_cycles = (op.total_bytes // 4) * WORD_CYCLES[op.bp] + len(op.descriptors) * FETCH_CYCLES[op.bp] + 20

    if op.illegal is None and op.err_addr is None:
        r = rng.random()
        if r < 0.22:
            op.abort_delay = rng.randint(1, max(2, op.est_cycles))
        elif r < 0.32 and op.mode == 0 and op.length >= 256:
            n = rand_len(rng, cap=256)
            s = rand_range(rng, n, [])
            d = rand_range(rng, n, [(s, s + n)])
            op.busy_start = (MEM_BASE + s, MEM_BASE + d, n)
    return op


def single_segment_fixed(rng: random.Random, n: int, overlap: bool) -> Segment:
    src = rand_range(rng, n, [])
    if overlap and n > 4:
        k = rng.randrange(4, n, 4) * rng.choice([1, -1])
        dst = src + k
        if DATA_LO <= dst and dst + n <= DATA_HI:
            return Segment(MEM_BASE + src, MEM_BASE + dst, n)
    dst = rand_range(rng, n, [(src, src + n)])
    return Segment(MEM_BASE + src, MEM_BASE + dst, n)


def make_illegal(rng: random.Random, op: Op) -> None:
    if op.mode == 0:
        op.illegal = rng.choice(["misaligned_src", "misaligned_dst", "len_zero", "len_odd"])
        if op.illegal == "misaligned_src":
            op.src += rng.choice([1, 2, 3])
        elif op.illegal == "misaligned_dst":
            op.dst += rng.choice([1, 2, 3])
        elif op.illegal == "len_zero":
            op.length = 0
        else:
            op.length += rng.choice([1, 2, 3])
    else:
        op.illegal = rng.choice(["misaligned_desc_ptr", "bad_desc_src", "bad_desc_len"])
        if op.illegal == "misaligned_desc_ptr":
            op.desc_ptr += rng.choice([4, 8, 12, 2])
        else:
            k = rng.randrange(len(op.descriptors))
            a, s, d, n, nf = op.descriptors[k]
            if op.illegal == "bad_desc_src":
                s += rng.choice([1, 2, 3])
            else:
                n = rng.choice([0, n + 2])
            op.descriptors[k] = (a, s, d, n, nf)


def pick_error_addr(rng: random.Random, op: Op) -> int:
    choices = []
    for seg in op.segments:
        choices.append(seg.src + rng.randrange(0, seg.length, 4))
        choices.append(seg.dst + rng.randrange(0, seg.length, 4))
    for a, *_ in op.descriptors:
        choices.append(a + 4 * rng.randrange(4))
    return rng.choice(choices)
