"""APB3 master driver.

A transfer is a setup phase (PSEL=1, PENABLE=0) followed by an access
phase (PENABLE=1) that ends on the rising edge where PREADY is high.
Signals are driven just after a rising edge, so the DUT samples them on the
next one. Read data is sampled in the ReadOnly phase of the access cycle,
when PRDATA has settled but before the edge that ends the transfer.
"""

from __future__ import annotations

from cocotb.triggers import ReadOnly, RisingEdge


class ApbDriver:
    def __init__(self, dut, clk):
        self.dut = dut
        self.clk = clk
        self.idle()

    def idle(self) -> None:
        self.dut.psel.value = 0
        self.dut.penable.value = 0
        self.dut.pwrite.value = 0
        self.dut.paddr.value = 0
        self.dut.pwdata.value = 0

    async def _transfer(self, write: bool, addr: int, data: int) -> int:
        await RisingEdge(self.clk)
        # Setup phase.
        self.dut.psel.value = 1
        self.dut.penable.value = 0
        self.dut.pwrite.value = int(write)
        self.dut.paddr.value = addr & 0xFFF
        self.dut.pwdata.value = data & 0xFFFFFFFF
        await RisingEdge(self.clk)
        # Access phase: wait for PREADY (Vahini has zero wait states, C1).
        self.dut.penable.value = 1
        while True:
            await ReadOnly()
            ready = int(self.dut.pready.value)
            rdata = int(self.dut.prdata.value)
            await RisingEdge(self.clk)
            if ready:
                break
        self.idle()
        return rdata

    async def write(self, addr: int, data: int) -> None:
        await self._transfer(True, addr, data)

    async def read(self, addr: int) -> int:
        return await self._transfer(False, addr, 0)
