# Cycle profile format

What `CycleProfiler` (`components/debug/include/cycle_profiler.h`, on a `Session` or the test API's `Rig` by
`set_observer()`) writes: where a run's CPU cycles went, by the
address of each instruction, each call and each interrupt, counted exactly on the emulator's bus. One text file,
read by oocc's `util/profile/` (its reports, `size`, `diff` and `hot-sequences`), which add the symbols, the C lines
and the bytes. Nothing here knows a symbol.

Version 1 is below.

## Lines

```
ooe-profile 1
cpu w65c816s
total 1234
dma 129
entry 13
interrupt 31
irqoff 47 00F02A 00F040
I 00F000 18 1 2
I 00F001 FB 1 2
I 00F010 20 1 6
C 00F010 00F100 1 24
X 00FFEE 00F200 1 31
```

One record a line, its fields separated by single spaces, the first field its kind. Lines starting with `#` are
comments. The first line is `ooe-profile 1`. Numbers are decimal; an address is six upper-case hex digits,
A23-A0 (a 6502's bank is `00`); an opcode is two.

| Line | Fields | Meaning |
|---|---|---|
| `ooe-profile` | version | the format's version: `1` |
| `cpu` | name | the machine file's CPU: `w65c816s`, `w65c02s` or `6502` |
| `total` | cycles | every CPU clock cycle the profiler counted, from its first to its last, whatever it was spent on |
| `dma` | cycles | of `total`, those a bus master took from the CPU: the DMA controller's (taking the bus, its poll, its transfers) and the OO-2 Console card's grant |
| `entry` | cycles | of `total`, the hardware interrupts' and resets' own sequences, from their first cycle to their last vector read |
| `interrupt` | cycles | of `total`, the cycles inside interrupts: their entries, their handlers' instructions and what those call (the sum of the `X` lines) |
| `irqoff` | cycles, from, to | the longest stretch with interrupts off (P's I flag set): from the start of the first instruction run with I set to the start of the first run with it clear again, DMA included; `from` and `to` are those two instructions, `to` is `-` if the run ended with I still set. `0 - -` if I was never set |
| `cpu1` | cycles, dma, entry, interrupt | only with the dual-816 card's CPU 1 fitted: CPU 1's own `total`, `dma`, `entry` and `interrupt`, counted apart from CPU 0's (whose the other lines are) |
| `I` | address, opcode, executions, cycles | one instruction: the opcode last fetched there, how many times it ran, and its cycles (below) |
| `C` | site, callee, calls, cycles | calls from the instruction at `site` to the code at `callee`: how many, and the callee's inclusive cycles (below) |
| `X` | vector, handler, count, cycles | hardware interrupts through `vector` (its low byte's address, `00FFEE` for a native IRQ) whose handler's first instruction is at `handler`: how many were taken and their inclusive cycles (below) |

The header lines come first, in that order; then the `I` lines by address, the `C` lines by site then callee, and the
`X` lines by vector then handler. Only addresses that ran appear. A reader skips a kind it doesn't know: version 1 may
gain kinds; a change to an existing kind's fields or meaning is a new version.

**Exact totals.** Every counted cycle is in exactly one of: an `I` line's cycles, `entry`, `dma`. So

    total = sum of the I lines' cycles + entry + dma

## What the counts mean

**An instruction's cycles** are its bus cycles, each with the wait states its device held it for (`/WAIT`), from its
opcode fetch to the cycle before the next opcode fetch, less the cycles a bus master took from it (those are `dma`'s)
and less a hardware interrupt's entry that follows it (`entry`'s). A `WAI`'s include the cycles the CPU waits in it,
and a `STP`'s those to the end of the run.

**A call** is `JSR` ($20), `JSL` ($22), and on a 65816 `JSR (a,X)` ($FC) and `COP` ($02); and `BRK` ($00), whose handler
runs as the callee. The call's site is the calling instruction, its callee the first instruction run after it. It is
matched to its return by the stack pointer, not by opcode: it ends when an instruction starts with S above the S its
callee started with. So an `RTS`, `RTL` or `RTI` ends it, and so does a `longjmp` that moves S past it; a tail jump
(`JMP` into a shared helper that returns) ends it with the helper's return, and the helper's cycles are the callee's.

**A call's cycles** are inclusive: from its callee's first instruction to the end of the instruction that returns, with
everything it calls, without interrupts taken meanwhile or `dma`. A call to a function already running at the same
interrupt depth (recursion) is counted in `calls` but adds no cycles, so its outer call's figure holds them once, and
the `C` lines into one callee add up to that function's inclusive cycles. The call instruction's own cycles are its
caller's, in its `I` line.

**An interrupt** is the CPU's hardware IRQ, NMI or ABORT (a `BRK` or `COP` is a call). Its cycles are inclusive: its
entry (the cycles from the end of the instruction it interrupted to its last vector read: 8 on a 65816 in native
mode, 7 in emulation mode and on a 6502), its handler's instructions and calls to the end of the instruction that
returns (by the stack pointer, as a call), without interrupts nested in it or `dma`.

**A reset** (the reset button, START, a power cycle, a `power_cycle()` or a reload) ends every open call and interrupt
where it is. Its own sequence's cycles are `entry`'s. Open calls and interrupts at the end of a run are counted as far
as they ran.

**A power cycle or reload** makes a new machine, whose CPU counts from 0: the profiler goes on adding to the same
counts, `total` the sum of each machine's.

## Limits

- The stack pointer must stay put: code that switches stacks (an OS changing tasks) ends calls early. Following
  processes is oocc's P4.
- An instruction's address is its opcode's, A23-A0 as the CPU puts it out (PBR and PC), before a north bridge's
  mapping. Code moved or banked into the same addresses is counted together.
- Cycles are the CPU's clock cycles. A machine whose CPU clock changes (Apple II mode on the OO-1) counts its cycles
  at whatever rate they ran.
