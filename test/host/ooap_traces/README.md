# The OO-AP engine's reference traces

ooap's `tools/usim.py` wrote these, at the pinned release, from `tools/ooap_traces.py`. `test_ooap_engine` runs
each trace's steps again on the emulator's engine, and the two must agree on every microcycle and on what the host
sees. The tool's docstring describes the format and the steps.

| Trace | Image | What it runs |
| --- | --- | --- |
| `kernel.trace` | the vendored bank 0 (`ooap/<release>/ap.mc`) | every scalar command group 1 has (NOP, BADOP, the trap, FLD and FST in each format and mode), and SYNC |
| `example.trace` | that, with `example.mc` in bank 1 | ooap's example overlay: a walk by LDPTR with a scalar command served at a jnext, an add through the call table, a probe outside its handle |
| `deep.trace` | that, with `deep.mc` in bank 1 | the deepest call path uasm allows |
| `cover.trace` | `cover.mc`, a bank 0 of its own | every code of every field the other traces leave out (ooe-6502 issue 143) |

**Which codes the traces cover.** `cover.trace` runs every code of every field of the microword, and BANK 1 is
covered by `example.trace` and `deep.trace`. That is:

- every SEQ instruction (each one that tests COND, both ways; JZ, through a reset that comes back);
- every COND, both ways, but HALT (the host's halt request, CONTROL's RUN clear), which is tested false only (AODD
  across a walk from an odd element);
- every MI and EI source, function and destination, CARRY, DSRC, ALIGN, SGN, and product part (HI40, FIX, LO32,
  HI32, with both operands negative and with one positive);
- the aligner's bit shifts: RIMM and LIMM by 0, 1, 7, 8, 39 and 40, REXP by 1, 17, 40 and past 40 and by a negative
  exponent, LLZC of a value and of 0 (uasm refuses an immediate past 40 and the reserved codes, so no trace has them);
- DSTEP with N clear (S - R) and set (R + S), into Q and into RAM, its exponent group by CARRY; TSTLT with V and
  without, and without FLAGS;
- every VMEM code (LDPTR inside its handle and outside it) and every HOST code, with and without FLAGS;
- every RSEL, both in a scalar command (REGSEL) and in a job (SCALAR), and BRK (the card halts before the word);
- the crossbar in every format, 0-15 (8 INT32HI, 9 ARGS, 10 BYTE, 11 RAWS, 12 RAWU and 13 ARGS2 included), through
  OPBUF and through vector memory, ARGS and ARGS2 both in a command (served) and in a job, and FMT 16 and up;
- every element width (a slot, four bytes, two, one) and every address mode (linear, circular, bit-reversed) in a
  2-D run (ROWS 2, each unit's pitch), with narrow reads and writes in the raw formats, INT32HI, IEEE32, MBF40 and
  BYTE, and LDPTR in each mode (a circular unit's past its handle: no modulo, outside);
- a built-in operation's unit modes, as the front end sets them: groups of 2 (COMPLEX), an indexed unit (VSCATTER's
  D, one element placed outside) and a unit that runs its own rows (VCOMPRESS's D). The job step carries each unit's
  mode (`units W,O,I`) so the C++ side needn't hold ooap's table of built-in operations.

Of 0.7's new codes the other traces run only the aligner's bit shifts (RIMM and LLZC, and the kernel's LIMM, by the
shifts bank 0's float words need); `engine_new_codes_match_usim` checks that `cover.trace` still runs each of them
before it compares it. LDPTR's 20-bit bound on Y is not reached by a trace: it differs from the handle's bound only
in a handle of more than 2^20 elements.

Each result `cover.mc` computes is read back in a later word, either as a sign brought to N by TSTA or as a value or
a counter's run that the trace shows, so a wrong code changes the trace and doesn't just run. `cover.mc` has no
scalar command served inside a job, so it runs the same under ooap issue 37's rules as at the pin.

Making `cover.mc` needs ooap's mpmath (its `tools/requirements.txt`, in a scratch virtualenv), because a bank-0
image carries `crom.py`'s constant ROM. The tool refuses the image unless that ROM is the vendored image's, byte for
byte.
