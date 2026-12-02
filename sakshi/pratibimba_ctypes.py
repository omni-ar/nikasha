"""ctypes binding to Pratibimba (build/pratibimba/libpratibimba.so).

The scoreboard uses the same C reference model as the `model` platform,
not a Python re-implementation that could drift from it.
"""

from __future__ import annotations

import ctypes
import os

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB_PATH = os.environ.get("PRATIBIMBA_SO",
                          os.path.join(REPO, "build", "pratibimba", "libpratibimba.so"))

# Register map (vahini/include/vahini_regs.h).
ID, CTRL, STATUS, SRC, DST, LEN, DESC_PTR, BYTES_DONE = 0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18, 0x1C
CTRL_START, CTRL_IRQ_EN, CTRL_MODE, CTRL_ABORT = 1, 2, 4, 8
ST_BUSY, ST_DONE, ST_ERR = 1, 2, 4
DESC_LAST, DESC_IRQ = 1, 2


def st_code(status: int) -> int:
    return (status >> 4) & 0xF


class Pratibimba:
    """One model instance with its own flat memory window."""

    _lib = None

    @classmethod
    def lib(cls):
        if cls._lib is None:
            lib = ctypes.CDLL(LIB_PATH)
            u32, vp, i = ctypes.c_uint32, ctypes.c_void_p, ctypes.c_int
            sigs = {
                "prat_sys_new": ([u32, u32], vp),
                "prat_sys_free": ([vp], None),
                "prat_sys_reset": ([vp], None),
                "prat_sys_set_error_addr": ([vp, u32, i], None),
                "prat_sys_mem_write": ([vp, u32, ctypes.c_char_p, u32], i),
                "prat_sys_mem_read": ([vp, u32, ctypes.c_char_p, u32], i),
                "prat_sys_read32": ([vp, u32], u32),
                "prat_sys_write32": ([vp, u32, u32], None),
                "prat_sys_step": ([vp], i),
                "prat_sys_run": ([vp, u32], u32),
                "prat_sys_busy": ([vp], i),
                "prat_sys_irq": ([vp], i),
            }
            for name, (args, res) in sigs.items():
                fn = getattr(lib, name)
                fn.argtypes = args
                fn.restype = res
            cls._lib = lib
        return cls._lib

    def __init__(self, base: int, size: int):
        self.base, self.size = base, size
        self.h = self.lib().prat_sys_new(base, size)
        if not self.h:
            raise MemoryError("prat_sys_new failed")

    def close(self) -> None:
        if self.h:
            self.lib().prat_sys_free(self.h)
            self.h = None

    def reset(self) -> None:
        self.lib().prat_sys_reset(self.h)

    def set_error_addr(self, addr: int | None) -> None:
        self.lib().prat_sys_set_error_addr(self.h, addr or 0, 1 if addr is not None else 0)

    def mem_write(self, addr: int, data: bytes) -> None:
        if self.lib().prat_sys_mem_write(self.h, addr, data, len(data)):
            raise ValueError(f"model mem_write out of range: {addr:#x}+{len(data)}")

    def mem_read(self, addr: int, n: int) -> bytes:
        buf = ctypes.create_string_buffer(n)
        if self.lib().prat_sys_mem_read(self.h, addr, buf, n):
            raise ValueError(f"model mem_read out of range: {addr:#x}+{n}")
        return buf.raw

    def read(self, off: int) -> int:
        return self.lib().prat_sys_read32(self.h, off)

    def write(self, off: int, value: int) -> None:
        self.lib().prat_sys_write32(self.h, off, value & 0xFFFFFFFF)

    def step(self) -> bool:
        return bool(self.lib().prat_sys_step(self.h))

    def run(self, max_steps: int = 10_000_000) -> int:
        return self.lib().prat_sys_run(self.h, max_steps)

    @property
    def busy(self) -> bool:
        return bool(self.lib().prat_sys_busy(self.h))

    @property
    def irq(self) -> bool:
        return bool(self.lib().prat_sys_irq(self.h))
