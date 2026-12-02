#!/usr/bin/env python3
"""Turn a flat binary (objcopy -O binary) into a $readmemh image of 32-bit
little-endian words, one per line, starting at word 0 of the RAM.

usage: elf2hex.py <in.bin> <out.hex>
"""

import sys


def main() -> int:
    data = open(sys.argv[1], "rb").read()
    data += b"\0" * (-len(data) % 4)
    with open(sys.argv[2], "w", encoding="ascii") as f:
        for i in range(0, len(data), 4):
            f.write(f"{int.from_bytes(data[i:i + 4], 'little'):08x}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
