"""Scoreboard: compare the RTL's result with Pratibimba's after every operation.

Compared (docs/VAHINI_SPEC.md section 8): the whole memory window, STATUS
(BUSY, DONE, ERR, ERR_CODE), BYTES_DONE, CTRL, and the IRQ level.

Aborts are asynchronous, so the model can't know where the RTL's abort
landed. The rule: if the RTL reports code 5, step the model until its
BYTES_DONE equals the RTL's, then abort it; otherwise run the model with no
abort (the abort either arrived after the end, or an error/end beat it).
"""

from __future__ import annotations

from dataclasses import dataclass

from pratibimba_ctypes import (BYTES_DONE, CTRL, CTRL_ABORT, CTRL_IRQ_EN, CTRL_MODE,
                               CTRL_START, DESC_PTR, DST, LEN, SRC, STATUS, Pratibimba,
                               st_code)
from stimulus import Op


@dataclass
class RtlResult:
    status: int
    bytes_done: int
    ctrl: int
    irq: bool
    memory: bytes


def ctrl_bits(op: Op) -> int:
    return (CTRL_IRQ_EN if op.irq_en else 0) | (CTRL_MODE if op.mode else 0)


def model_expected(model: Pratibimba, op: Op, rtl: RtlResult) -> list[str]:
    """Replay op on the model (whose memory already equals the RTL's
    pre-op memory) and return the list of mismatches."""
    model.set_error_addr(op.err_addr)
    for addr, s, d, n, nf in op.descriptors:
        model.mem_write(addr, b"".join(v.to_bytes(4, "little") for v in (s, d, n, nf)))
    if op.mode:
        model.write(DESC_PTR, op.desc_ptr)
    else:
        model.write(SRC, op.src)
        model.write(DST, op.dst)
        model.write(LEN, op.length)
    model.write(CTRL, CTRL_START | ctrl_bits(op))

    if op.busy_start is not None:
        model.step()                              # engine is busy, as on the RTL
        s, d, n = op.busy_start
        model.write(SRC, s)
        model.write(DST, d)
        model.write(LEN, n)
        model.write(CTRL, CTRL_START | ctrl_bits(op))   # must be ignored (spec section 5)

    problems = []
    if op.abort_delay is not None and st_code(rtl.status) == 5:
        while model.busy and model.read(BYTES_DONE) < rtl.bytes_done:
            model.step()
        if not model.busy:
            problems.append(f"model finished before reaching RTL abort point BYTES_DONE={rtl.bytes_done}")
        model.write(CTRL, CTRL_ABORT | ctrl_bits(op))
    # (If the RTL got an ABORT write but didn't report code 5, that write only
    # rewrote IRQ_EN/MODE with the values they already had: nothing to replay.)
    model.run()

    exp_status = model.read(STATUS)
    exp_bytes = model.read(BYTES_DONE)
    exp_ctrl = model.read(CTRL)
    exp_irq = model.irq
    exp_mem = model.mem_read(model.base, model.size)

    if rtl.status != exp_status:
        problems.append(f"STATUS rtl={rtl.status:#x} model={exp_status:#x}")
    if rtl.bytes_done != exp_bytes:
        problems.append(f"BYTES_DONE rtl={rtl.bytes_done} model={exp_bytes}")
    if rtl.ctrl != exp_ctrl:
        problems.append(f"CTRL rtl={rtl.ctrl:#x} model={exp_ctrl:#x}")
    if rtl.irq != exp_irq:
        problems.append(f"IRQ rtl={int(rtl.irq)} model={int(exp_irq)}")
    if rtl.memory != exp_mem:
        diffs = [i for i in range(len(exp_mem)) if exp_mem[i] != rtl.memory[i]]
        first = diffs[0]
        problems.append(f"memory differs in {len(diffs)} bytes, first at {model.base + first:#x} "
                        f"(rtl={rtl.memory[first]:#04x} model={exp_mem[first]:#04x})")
    return problems
