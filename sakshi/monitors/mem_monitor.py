"""Passive monitor on Vahini's memory port.

Samples at each rising edge, which is the canonical monitor point: the
values seen there are exactly what the DUT samples on that edge (the DUT's
own outputs from the previous cycle, and the responder's inputs driven at
the falling edge before). On every cycle it:
- checks the request/grant protocol (spec C9): request fields stable until
  granted, no request dropped before its grant, word-aligned addresses, at
  most one request outstanding, no response without a request;
- counts requests and grant-stall cycles per operation, which is what the
  back-pressure coverage bins are built from (measured, not configured).
"""

from __future__ import annotations

from cocotb.triggers import RisingEdge


class MemMonitor:
    def __init__(self, dut, clk):
        self.dut = dut
        self.clk = clk
        self.violations: list[str] = []
        self.requests = 0
        self.stall_cycles = 0
        self.reads = 0
        self.writes = 0
        self._held = None          # fields of a request still waiting for its grant
        self._outstanding = 0

    def begin_op(self) -> None:
        self.requests = self.stall_cycles = self.reads = self.writes = 0

    def reset(self) -> None:
        self._held = None
        self._outstanding = 0

    async def run(self) -> None:
        d = self.dut
        while True:
            await RisingEdge(self.clk)
            if not int(d.presetn.value):
                self.reset()
                continue
            req, gnt = int(d.mem_req.value), int(d.mem_gnt.value)
            rvalid = int(d.mem_rvalid.value)
            if rvalid:
                if self._outstanding == 0:
                    self.violations.append("response with no outstanding request")
                else:
                    self._outstanding -= 1
            if not req and self._held is None:
                continue      # idle cycle: nothing else to check (saves handle reads)
            fields = (int(d.mem_addr.value), int(d.mem_we.value),
                      int(d.mem_wdata.value), int(d.mem_be.value))
            if self._held is not None:
                if not req:
                    self.violations.append(f"request dropped before grant at {self._held[0]:#010x}")
                elif fields != self._held:
                    self.violations.append(f"request changed while waiting for grant at {self._held[0]:#010x}")
            if req:
                if fields[0] & 3:
                    self.violations.append(f"misaligned address {fields[0]:#010x}")
                if gnt:
                    self._held = None
                    self.requests += 1
                    self.reads += 0 if fields[1] else 1
                    self.writes += 1 if fields[1] else 0
                    self._outstanding += 1
                    if self._outstanding > 1:
                        self.violations.append("more than one request outstanding")
                else:
                    self._held = fields
                    self.stall_cycles += 1
            else:
                self._held = None
