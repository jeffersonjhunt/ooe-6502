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
- every COND, both ways, but HALT (the host's halt request, CONTROL's RUN clear), which is tested false only;
- every MI and EI source, function and destination, CARRY, DSRC, ALIGN, SGN, and product byte (MSEL 0-15);
- every VMEM code (LDPTR inside its handle and outside it) and every HOST code, with and without FLAGS;
- every RSEL, both in a scalar command (REGSEL) and in a job (SCALAR), and BRK (the card halts before the word);
- the crossbar in every format, 0-15 (format 9 ARGS and format 10 BYTE included), through OPBUF and through vector
  memory;
- a PACKED job that walks A by a negative stride from an odd half (a non-zero offset) and D by another.

Each result `cover.mc` computes is read back in a later word, either as a sign brought to N by TSTA or as a value or
a counter's run that the trace shows, so a wrong code changes the trace and doesn't just run. `cover.mc` has no
scalar command served inside a job, so it runs the same under ooap issue 37's rules as at the pin.

Making `cover.mc` needs ooap's mpmath (its `tools/requirements.txt`, in a scratch virtualenv), because a bank-0
image carries `crom.py`'s constant ROM. The tool refuses the image unless that ROM is the vendored image's, byte for
byte.
