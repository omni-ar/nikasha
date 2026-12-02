"""Memory responder: answers Vahini's request/grant master port.

All decisions are made at the falling edge, when the DUT's outputs (which
only change after rising edges) are stable. Values driven there are
sampled by the DUT at the next rising edge.

- Back-pressure: a request waits a random 0..gnt_max cycles for mem_gnt.
- Latency: a granted request's mem_rvalid comes 1..lat_max cycles later.
- Error injection: accesses to one word address return mem_err.
- Byte enables are honoured, so a wrong mem_be shows up as wrong data.
All randomness comes from a seeded random.Random, so a seed replays exactly.
"""

from __future__ import annotations

import random
from collections import deque

from cocotb.triggers import FallingEdge

BACKPRESSURE = {           # name: (max grant delay, max response latency)
    "none": (0, 1),
    "light": (2, 3),
    "heavy": (8, 8),
}

GARBAGE = 0xBADC0DE5       # driven on mem_rdata when mem_rvalid is low


class MemResponder:
    def __init__(self, dut, clk, base: int, size: int):
        self.dut = dut
        self.clk = clk
        self.base = base
        self.mem = bytearray(size)
        self.rng = random.Random(0)
        self.gnt_max, self.lat_max = BACKPRESSURE["none"]
        self.err_addr: int | None = None
        self.pending: deque[tuple[int, int, int]] = deque()   # (due cycle, rdata, err)
        self.gnt_wait = -1
        self.cycle = 0
        self._drive(0, 0, GARBAGE, 0)

    # ---- configuration ------------------------------------------------------
    def configure(self, level: str, seed: int, err_addr: int | None) -> None:
        self.gnt_max, self.lat_max = BACKPRESSURE[level]
        self.rng = random.Random(seed)
        self.err_addr = None if err_addr is None else err_addr & ~3

    def reset(self) -> None:
        self.pending.clear()
        self.gnt_wait = -1

    # ---- backdoor ------------------------------------------------------------
    def in_range(self, addr: int, n: int) -> bool:
        return self.base <= addr and addr + n <= self.base + len(self.mem)

    def write_bytes(self, addr: int, data: bytes) -> None:
        o = addr - self.base
        self.mem[o:o + len(data)] = data

    def read_bytes(self, addr: int, n: int) -> bytes:
        o = addr - self.base
        return bytes(self.mem[o:o + n])

    # ---- bus -------------------------------------------------------------------
    def _drive(self, gnt: int, rvalid: int, rdata: int, err: int) -> None:
        # Only touch signals that change: each handle write costs a trip
        # into the simulator, and most cycles change nothing.
        new = (gnt, rvalid, rdata, err)
        old = getattr(self, "_last", None)
        if old is None or new[0] != old[0]:
            self.dut.mem_gnt.value = gnt
        if old is None or new[1] != old[1]:
            self.dut.mem_rvalid.value = rvalid
        if old is None or new[2] != old[2]:
            self.dut.mem_rdata.value = rdata
        if old is None or new[3] != old[3]:
            self.dut.mem_err.value = err
        self._last = new

    def _access(self, addr: int, we: int, wdata: int, be: int) -> tuple[int, int]:
        if (self.err_addr is not None and (addr & ~3) == self.err_addr) or not self.in_range(addr, 4):
            return GARBAGE, 1
        o = addr - self.base
        if we:
            for lane in range(4):
                if be & (1 << lane):
                    self.mem[o + lane] = (wdata >> (8 * lane)) & 0xFF
            return GARBAGE, 0
        return int.from_bytes(self.mem[o:o + 4], "little"), 0

    async def run(self) -> None:
        dut = self.dut
        while True:
            await FallingEdge(self.clk)
            self.cycle += 1
            rvalid, rdata, err = 0, GARBAGE, 0
            if self.pending and self.pending[0][0] <= self.cycle:
                _, rdata, err = self.pending.popleft()
                rvalid = 1
            gnt = 0
            if int(dut.mem_req.value):
                if self.gnt_wait < 0:
                    self.gnt_wait = self.rng.randint(0, self.gnt_max)
                if self.gnt_wait == 0:
                    gnt = 1
                    self.gnt_wait = -1
                    r, e = self._access(int(dut.mem_addr.value), int(dut.mem_we.value),
                                        int(dut.mem_wdata.value), int(dut.mem_be.value))
                    self.pending.append((self.cycle + self.rng.randint(1, self.lat_max), r, e))
                else:
                    self.gnt_wait -= 1
            self._drive(gnt, rvalid, rdata, err)
