# Vahini v1 specification

Vahini (*vāhinī*, "that which carries") is a word-aligned DMA engine. This document is the single source of truth for both the RTL (`vahini/rtl/`) and the C reference model Pratibimba (`pratibimba/`). Where the two disagree, one of them has a bug, and this document says which.

Sections 1–6 are the v1 spec as given in the project brief. Section 7 lists **clarifications**: behaviour the brief leaves open, decided here before any RTL was written. They add no registers, bits or error codes.

## 1. Interfaces

### 1.1 Register interface: APB3 slave

| Signal | Dir | Width | |
|---|---|---|---|
| `pclk` | in | 1 | clock (shared with the whole engine) |
| `presetn` | in | 1 | synchronous, active-low reset |
| `psel` | in | 1 | |
| `penable` | in | 1 | |
| `pwrite` | in | 1 | |
| `paddr` | in | 12 | byte address; registers are word-aligned |
| `pwdata` | in | 32 | |
| `prdata` | out | 32 | |
| `pready` | out | 1 | |
| `pslverr` | out | 1 | |

### 1.2 Memory interface: request/grant master (Ibex LSU style)

| Signal | Dir | Width | |
|---|---|---|---|
| `mem_req` | out | 1 | request; held until `mem_gnt` |
| `mem_gnt` | in | 1 | request accepted this cycle |
| `mem_we` | out | 1 | 1 = write |
| `mem_addr` | out | 32 | word-aligned byte address |
| `mem_wdata` | out | 32 | |
| `mem_be` | out | 4 | byte enables (always `4'b1111` in v1) |
| `mem_rvalid` | in | 1 | response for an earlier granted request |
| `mem_rdata` | in | 32 | valid with `mem_rvalid` for reads |
| `mem_err` | in | 1 | valid with `mem_rvalid`: the access failed |

### 1.3 Interrupt

| Signal | Dir | |
|---|---|---|
| `irq` | out | level: `IRQ_EN & (DONE \| ERR)` |

## 2. Registers

| Offset | Name | Access | Reset | Description |
|---|---|---|---|---|
| 0x00 | ID | RO | `0x5648_4E31` | "VHN1" |
| 0x04 | CTRL | RW | 0 | bit0 START (write 1 to start, self-clearing), bit1 IRQ_EN, bit2 MODE (0 = single transfer from SRC/DST/LEN, 1 = descriptor chain from DESC_PTR), bit3 ABORT (self-clearing) |
| 0x08 | STATUS | RO/W1C | 0 | bit0 BUSY (RO), bit1 DONE (W1C), bit2 ERR (W1C), bits[7:4] ERR_CODE (RO, cleared with ERR) |
| 0x0C | SRC | RW | 0 | source address, word-aligned |
| 0x10 | DST | RW | 0 | destination address, word-aligned |
| 0x14 | LEN | RW | 0 | length in bytes, a non-zero multiple of 4 |
| 0x18 | DESC_PTR | RW | 0 | address of the first descriptor, 16-byte aligned |
| 0x1C | BYTES_DONE | RO | 0 | bytes transferred by the current or last operation |

## 3. Descriptor (16 bytes, little-endian words)

| Word | Field |
|---|---|
| 0 | `src` |
| 1 | `dst` |
| 2 | `len` |
| 3 | `next_and_flags`: bits [31:4] next descriptor address (bits [3:0] of the address are zero); bit0 LAST; bit1 IRQ_ON_COMPLETE; bits [3:2] reserved (ignored) |

## 4. Error codes (STATUS.ERR_CODE)

| Code | Meaning |
|---|---|
| 1 | misaligned SRC or DST |
| 2 | LEN is zero or not a multiple of 4 |
| 3 | memory bus error (`mem_err` asserted) |
| 4 | misaligned descriptor |
| 5 | aborted |

## 5. Semantics (from the brief)

- Forward word-by-word copy. Overlapping ranges behave exactly like a forward copy. When `DST` is above `SRC` and the ranges overlap, the source pattern repeats ("smears") through the destination; this is defined behaviour and is tested.
- START while BUSY is ignored and does not corrupt state.
- IRQ is a level signal, `IRQ_EN & (DONE | ERR)`. It deasserts when the condition is W1C-cleared.
- ABORT stops at the next word boundary, sets ERR with code 5, and BYTES_DONE reports the progress so far.

## 6. Implementation constraints (from the brief)

Plain Verilog-2005, lint-clean under `verilator --lint-only -Wall`, synchronous active-low reset, a named-state FSM, every register and state commented.

## 7. Clarifications

**C1. APB.** Zero wait states (`pready = 1`). `pslverr = 0` always. Reads of unmapped offsets return 0; writes to unmapped or read-only offsets are ignored. A write takes effect on the clock edge that ends the access phase (`psel & penable`). `prdata` is valid during the access phase. Reads have no side effects.

**C2. What START latches.** An accepted START copies SRC/DST/LEN (MODE 0) or DESC_PTR (MODE 1) and MODE into internal working registers. The programmer-visible registers keep the values that were written; the transfer never changes them. Writing them while BUSY affects only the next operation.

**C3. START clears the previous result.** An accepted START clears DONE, ERR, ERR_CODE and BYTES_DONE, so back-to-back transfers don't need a W1C in between.

**C4. When START is accepted.** START is accepted only if BUSY = 0 and the same write does not also set ABORT. Writing START and ABORT together is ignored entirely when idle.

**C5. Parameter checks and their order.**
- MODE 0, at START: SRC or DST misaligned → code 1; otherwise LEN zero or not a multiple of 4 → code 2.
- MODE 1, at START: DESC_PTR[3:0] ≠ 0 → code 4.
- MODE 1, after fetching each descriptor: its `src`/`dst` misaligned → code 1, then its `len` → code 2.
- An error found at START makes no memory access, and BUSY is never set (the engine goes straight from idle to reporting ERR).

**C6. Bus errors.** A response with `mem_err = 1`, whether to a descriptor read, a data read or a data write, ends the operation with code 3. On a read error the matching write is not issued. The failed word is not counted in BYTES_DONE.

**C7. Abort.** Writing ABORT while BUSY records an abort request. Any memory access already requested is completed, including the write half of a word whose read was already issued, and then the engine stops with ERR, code 5. No new access is started after the request is seen. BYTES_DONE counts every word whose write completed. ABORT while idle is ignored.

**C8. Descriptor chains.**
- Words are fetched in order 0, 1, 2, 3, one request at a time.
- After a descriptor's data is copied: if LAST is set, the operation ends with DONE. Otherwise the next descriptor is fetched from `next_and_flags & 0xFFFF_FFF0`.
- IRQ_ON_COMPLETE on a **non-last** descriptor sets DONE when that descriptor's copy finishes, while BUSY stays 1 and the chain continues. Software tells an intermediate completion (BUSY = 1, DONE = 1) from the end of the chain (BUSY = 0, DONE = 1), and acknowledges it with W1C. On the last descriptor the flag is redundant: DONE is always set at the end of the chain.
- BYTES_DONE is cumulative across the whole chain.
- A chain with no LAST bit runs forever (until ABORT). The engine doesn't detect loops.

**C9. Memory protocol.** At most one request is outstanding. Once `mem_req` is asserted, `mem_addr`, `mem_we`, `mem_wdata` and `mem_be` stay stable until the cycle `mem_gnt` is high. Every granted request receives exactly one `mem_rvalid` response, which may arrive the cycle after the grant or later. This matches the Ibex data interface.

**C10. Set beats clear.** If hardware sets DONE or ERR in the same cycle that software W1C-clears it, the bit ends up set.

**C11. IRQ_EN** can change at any time, and `irq` follows immediately (it is combinational from the registers).

**C12. Address arithmetic** wraps modulo 2^32. Transfers that wrap are not tested.

**C13. Reset.** `presetn` low on a rising edge resets every register to the values in section 2, returns the FSM to idle, and drops any request. A memory response still outstanding at reset is the system's problem; the testbench never resets mid-transfer.

## 8. Model vs RTL: what is compared

Pratibimba is transaction-level: it has no clock. It advances one **step** at a time, where a step is one descriptor fetch or one word copied. The RTL is cycle-accurate. They must agree on:
- the final memory image,
- STATUS (DONE, ERR, ERR_CODE; BUSY = 0 at the end),
- BYTES_DONE,
- the IRQ level after the operation.

They are **not** expected to agree on how many cycles anything takes, or on exactly which word an asynchronous ABORT lands on. For aborts, the scoreboard runs the model up to the RTL's reported BYTES_DONE and then aborts it, and checks that everything else matches.
