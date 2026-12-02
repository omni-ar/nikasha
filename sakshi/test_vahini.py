"""Sakshi: constrained-random regression for Vahini, checked against Pratibimba.

One simulation runs many seeds back to back (one process start for the
whole regression). Each seed: reset the DUT and the model, fill the memory
window with seed-derived random bytes in both, then run OPS_PER_SEED random
operations. After every operation the scoreboard compares RTL and model,
and the monitor's protocol checks must be clean.

Environment:
  SEED=n           run only seed n (reproduce a failure exactly)
  SEEDS=a-b|a,b,c  seeds to run (default 1-5)
  OPS_PER_SEED     operations per seed (default 20)
  STOP_ON_FAIL=1   stop at the first failing seed (used by the mutant runs)
  COVERAGE_YAML    write the coverage database here
"""

from __future__ import annotations

import os
import random

import cocotb
from cocotb.clock import Clock
from cocotb.triggers import ClockCycles, ReadOnly, RisingEdge

import coverage as cov
from drivers.apb_driver import ApbDriver
from drivers.mem_responder import MemResponder
from monitors.mem_monitor import MemMonitor
from pratibimba_ctypes import (BYTES_DONE, CTRL, CTRL_ABORT, CTRL_START, DESC_PTR, DST,
                               LEN, SRC, ST_BUSY, ST_DONE, ST_ERR, STATUS, Pratibimba,
                               st_code)
from scoreboard import RtlResult, ctrl_bits, model_expected
from stimulus import MEM_BASE, MEM_SIZE, Op, generate


def parse_seeds() -> list[int]:
    if os.environ.get("SEED"):
        return [int(os.environ["SEED"], 0)]
    spec = os.environ.get("SEEDS", "1-5")
    seeds: list[int] = []
    for part in spec.split(","):
        if "-" in part:
            a, b = part.split("-")
            seeds.extend(range(int(a), int(b) + 1))
        elif part:
            seeds.append(int(part))
    return seeds


def emit(line: str) -> None:
    print(line, flush=True)


class Bench:
    def __init__(self, dut):
        self.dut = dut
        self.clk = dut.pclk
        self.apb = ApbDriver(dut, self.clk)
        self.resp = MemResponder(dut, self.clk, MEM_BASE, MEM_SIZE)
        self.mon = MemMonitor(dut, self.clk)
        self.model = Pratibimba(MEM_BASE, MEM_SIZE)

    async def reset(self) -> None:
        self.dut.presetn.value = 0
        self.apb.idle()
        await ClockCycles(self.clk, 3)
        self.dut.presetn.value = 1
        self.resp.reset()
        self.mon.reset()
        await ClockCycles(self.clk, 2)

    async def run_op(self, op: Op, op_seed: int) -> tuple[RtlResult | None, str]:
        apb, resp = self.apb, self.resp
        resp.configure(op.bp, op_seed, op.err_addr)
        for addr, s, d, n, nf in op.descriptors:
            resp.write_bytes(addr, b"".join(v.to_bytes(4, "little") for v in (s, d, n, nf)))
        self.mon.begin_op()
        self.mon.violations.clear()

        if op.mode:
            await apb.write(DESC_PTR, op.desc_ptr)
        else:
            await apb.write(SRC, op.src)
            await apb.write(DST, op.dst)
            await apb.write(LEN, op.length)
        await apb.write(CTRL, CTRL_START | ctrl_bits(op))
        start = resp.cycle

        if op.busy_start is not None:
            s, d, n = op.busy_start
            await apb.write(SRC, s)
            await apb.write(DST, d)
            await apb.write(LEN, n)
            await apb.write(CTRL, CTRL_START | ctrl_bits(op))
        if op.abort_delay is not None:
            await ClockCycles(self.clk, op.abort_delay)
            await apb.write(CTRL, CTRL_ABORT | ctrl_bits(op))

        budget = op.est_cycles * 8 + 4000
        while True:
            status = await apb.read(STATUS)
            if not status & ST_BUSY:
                break
            if resp.cycle - start > budget:
                return None, f"timeout: still BUSY after {resp.cycle - start} cycles"
            await ClockCycles(self.clk, 8)
        bytes_done = await apb.read(BYTES_DONE)
        ctrl = await apb.read(CTRL)
        await ReadOnly()
        irq = bool(int(self.dut.irq.value))
        await RisingEdge(self.clk)
        return RtlResult(status, bytes_done, ctrl, irq, resp.read_bytes(MEM_BASE, MEM_SIZE)), ""

    async def w1c_check(self, mask: int) -> list[str]:
        """Write STATUS with a W1C mask on both RTL and model; compare the
        resulting STATUS and IRQ. Added because the DONE_NO_W1C mutant
        survived: START clears DONE by itself, so the regression never
        needed a W1C until this step existed."""
        await self.apb.write(STATUS, mask)
        status = await self.apb.read(STATUS)
        await ReadOnly()
        irq = bool(int(self.dut.irq.value))
        await RisingEdge(self.clk)
        self.model.write(STATUS, mask)
        exp_status, exp_irq = self.model.read(STATUS), self.model.irq
        problems = []
        if status != exp_status:
            problems.append(f"after W1C {mask:#x}: STATUS rtl={status:#x} model={exp_status:#x}")
        if irq != exp_irq:
            problems.append(f"after W1C {mask:#x}: IRQ rtl={int(irq)} model={int(exp_irq)}")
        return problems


def sample_coverage(op: Op, rtl: RtlResult, mon: MemMonitor) -> None:
    err = bool(rtl.status & ST_ERR)
    code = st_code(rtl.status)
    if op.mode == 0:
        segs = [(op.src, op.dst, op.length)]
    else:
        segs = [(s, d, n) for _, s, d, n, _ in op.descriptors]
    total = sum(n for _, _, n in segs)
    cum = 0
    for s, d, n in segs:
        if rtl.bytes_done > cum:
            cov.sample_segment(n, s < d + n and d < s + n)
        cum += n
    if op.mode and not err and rtl.status & ST_DONE:
        cov.sample_chain(len(op.descriptors))
    if err:
        cov.sample_error(code)
    cov.sample_outcome(op.irq_en, "error" if err else "done")
    if code == 5:
        cov.sample_abort(rtl.bytes_done, total)
    if mon.requests:
        cov.sample_backpressure(mon.requests, mon.stall_cycles)
    if op.busy_start is not None:
        cov.sample_start_while_busy(True)


@cocotb.test()
async def random_regression(dut):
    seeds = parse_seeds()
    ops_per_seed = int(os.environ.get("OPS_PER_SEED", "20"))
    stop_on_fail = os.environ.get("STOP_ON_FAIL") == "1"

    cocotb.start_soon(Clock(dut.pclk, 10, unit="ns").start())
    bench = Bench(dut)
    cocotb.start_soon(bench.resp.run())
    cocotb.start_soon(bench.mon.run())

    failed: list[int] = []
    for seed in seeds:
        rng = random.Random(seed)
        await bench.reset()
        bench.model.reset()
        image = rng.randbytes(MEM_SIZE)
        bench.resp.write_bytes(MEM_BASE, image)
        bench.model.mem_write(MEM_BASE, image)
        cycle0 = bench.resp.cycle
        verdict = "PASS"
        for k in range(ops_per_seed):
            op = generate(rng)
            op_seed = rng.getrandbits(32)
            rtl, why = await bench.run_op(op, op_seed)
            problems = [why] if rtl is None else model_expected(bench.model, op, rtl)
            problems += bench.mon.violations
            if not problems and rng.random() < 0.5:
                # Acknowledge DONE and/or ERR, sometimes with junk in the
                # other bit positions, which must be ignored.
                mask = rng.choice([ST_DONE, ST_ERR, ST_DONE | ST_ERR])
                if rng.random() < 0.3:
                    mask |= rng.getrandbits(32) & ~(ST_DONE | ST_ERR)
                problems += await bench.w1c_check(mask)
            if problems:
                verdict = "FAIL"
                emit(f"SAKSHI SEED {seed} FAIL op={k} {op.describe()}")
                for p in problems:
                    emit(f"SAKSHI   check failed: {p}")
                break
            sample_coverage(op, rtl, bench.mon)
        emit(f"SAKSHI SEED {seed} {verdict} ops={ops_per_seed if verdict == 'PASS' else k} "
             f"cycles={bench.resp.cycle - cycle0}")
        if verdict == "FAIL":
            failed.append(seed)
            if stop_on_fail:
                break

    rows, hit, size = cov.plan_report()
    for name, b, n in cov.plan_bins():
        emit(f"SAKSHI BIN {name} {b} {n}")
    for name, h, s, empty in rows:
        emit(f"SAKSHI COVERAGE {name} {h}/{s}" + (f" empty={empty}" if empty else ""))
    emit(f"SAKSHI COVERAGE total {hit}/{size} ({100.0 * hit / size:.1f}%)")
    if os.environ.get("COVERAGE_YAML"):
        cov.export(os.environ["COVERAGE_YAML"])
    ran = seeds if not (stop_on_fail and failed) else seeds[: seeds.index(failed[0]) + 1]
    emit(f"SAKSHI SUMMARY seeds={len(ran)} pass={len(ran) - len(failed)} "
         f"fail={len(failed)} failed_seeds={failed}")
    bench.model.close()
    assert not failed, f"failing seeds: {failed}"
