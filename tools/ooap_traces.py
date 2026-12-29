#!/usr/bin/env python3
"""The reference traces test_ooap_engine holds the emulator's microcode engine to: each made by ooap's own simulator,
tools/usim.py, from an ooap checkout at the pinned release (ooap/ooap.pin), over the vendored bank-0 image.

    OOAP_TREE=../ooap python3 -I tools/ooap_traces.py           # write test/host/ooap_traces/
    OOAP_TREE=../ooap python3 -I tools/ooap_traces.py --check   # the committed ones are what usim.py makes

A trace is ooap's docs/trace.md format, a line a microcycle. Its comments carry the run that made it, so the C++ test
needs no copy of the steps: `# > ` lines are the host's steps, in order, and `# = ` lines what the host saw after
them (OPBUF and ERRCODE after a command, a job's REPLY, a handle's bytes, the registers at the end). The steps:

    # > overlay FILE              load FILE (beside the trace) into bank 1, as a UCLOAD that passes leaves it
    # > control HH                CONTROL (its ROUND and SINGLE: the mode a command or job takes)
    # > alloc H SLOTS             a handle of SLOTS slots, after the last one (from slot 0)
    # > write H HEX               bytes into handle H from its start
    # > cmd CMD REGSEL FMT HEX    a scalar command, OPBUF's 8 bytes, run to its DONE
    # > job HEX                   JOB's 24 bytes, handed to the engine as the front end would, not run yet
    # > until-done N              run until the job has done N elements
    # > until-end                 run until the job ends

The example overlay (ooap's ucode/examples/example.uc) and deep.mc (ooap's test_usim.py's deepest allowed call
path) are assembled against the vendored calls.sym, and written beside the traces; so is scratch.mc, which no trace
runs: test_ooap_overlays' overlay that wrongly keeps a value in R9 across jnext (ooap issue 29, RD29-14), and
mid.mc, its copy with words between an element's read and its store, where a command is written (ooap issue 37). The
standard library only; ooap's tools are read from OOAP_TREE, which must be at the pin.
"""

import argparse
import io
import os
import pathlib
import struct
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
OUT = REPO / "test" / "host" / "ooap_traces"
MAX_CYCLES = 1 << 22

# ooap's test_usim.py's deepest allowed call path: 1 + 1 + jnext's 3, the stack's 5
DEEP = """\
.bank 1
.name DEEP
.context job
op:     seq=CJS next=jargs
loop:   seq=CJS next=fldv
        seq=CJS next=fstv
        host=ENDEL
        seq=CJS next=step
        seq=CJP cond=CZERO next=jend
        seq=CJP next=loop
step:   seq=CJS next=jnext
        seq=CRTN
.mapjob $80 op
"""

# An overlay that keeps an element in R9, a scalar routine's register, across its jnext (ooap issue 29, RD29-14):
# right only while no scalar command is served there. $80: D = A, element by element, through R9.
SCRATCH = """\
.bank 1
.name SCRATCH
.revision 1
.context job
keep:   seq=CJS next=jargs
kloop:  vmem=RDA+
        dsrc=VMEM b=RW mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR
        seq=CJS next=jnext
        a=RW mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD+ host=ENDEL
        seq=CJP cond=CZERO next=jend
        seq=CJP next=kloop
.mapjob $80 keep
"""

# A copy with four words between each element's read and its store, so a command can be written part-way through an
# element; the store uses the format latch, which must still be the job's (ooap issue 37, R142-2). $80: D = A.
MID = """\
.bank 1
.name MID
.revision 1
.context job
copy:   seq=CJS next=jargs
cloop:  vmem=RDA+
        dsrc=VMEM b=RW mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR
        a=RW mi=NOP,OR,ZA
        a=RW mi=NOP,OR,ZA
        a=RW mi=NOP,OR,ZA
        a=RW mi=NOP,OR,ZA
        a=RW mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD+ host=ENDEL
        seq=CJS next=jnext
        seq=CJP cond=CZERO next=jend
        seq=CJP next=cloop
.mapjob $80 copy
"""


def pin():
    with open(REPO / "ooap" / "ooap.pin", encoding="utf-8") as f:
        lines = [line.split("#", 1)[0].split() for line in f]
    return lines[0][0], {p[0]: p[1] for p in lines[1:] if p}


def vendored():
    return REPO / "ooap" / pin()[1]["release"].removeprefix("ooap-")


# -- the values the runs use ----------------------------------------------------------------------------------------

def i32(xs):
    return b"".join(struct.pack("<i", x) + bytes(4) for x in xs)


def mbf40(sign, exp, mant32):
    """MBF40's bytes: the exponent, then the sign and the mantissa below its leading 1, most significant first."""
    return bytes([exp, (sign << 7) | ((mant32 >> 24) & 0x7F), (mant32 >> 16) & 0xFF, (mant32 >> 8) & 0xFF,
                  mant32 & 0xFF])


def pad8(b):
    return bytes(b) + bytes(8 - len(b))


def job(op, count, a=0, aoff=0, b=0, boff=0, d=0, doff=0, stra=1, strb=1, strd=1, flags=0, scalar=0, param=0,
        fmt=4, reserved=0):
    return struct.pack("<BBHHHHHHHbbbBBBH", op, flags, count, a, aoff, b, boff, d, doff, stra, strb, strd, scalar,
                       param, fmt, reserved)


# The kernel's runs: every scalar command bank 0 has (NOP, BADOP, the trap, FLD and FST in each format and mode),
# and the built-in job it has (SYNC).
LOADS = [
    (0, mbf40(0, 0x81, 0x40000000)),            # MBF40 1.5
    (0, mbf40(1, 0x98, 0x12345678)),            # a negative one with every mantissa bit in play
    (0, bytes(5)),                              # 0
    (1, struct.pack("<I", 0x3FC00000)),         # IEEE32 1.5
    (1, struct.pack("<I", 0xC2F6E979)),         # -123.456
    (1, struct.pack("<I", 0x7F800000)),         # +infinity: OPERR
    (1, struct.pack("<I", 0x7FC00000)),         # a NaN: OPERR
    (1, struct.pack("<I", 0x00000001)),         # a denormal: 0
    (1, struct.pack("<I", 0x7F7FFFFF)),         # FLT_MAX: past MBF's range, OVF
    (2, bytes([0x80])),                         # INT8 -128
    (2, bytes([0x7F])),
    (3, struct.pack("<h", -12345)),
    (4, struct.pack("<i", -2 ** 31)),
    (4, struct.pack("<i", 123456789)),
    (5, struct.pack("<i", -0x18000)),           # FIXED -1.5
    (6, bytes([0x00, 0x00, 0x40, 0x81])),       # MBF32 1.5
    (6, bytes([0x56, 0x34, 0x92, 0x90])),
    (7, bytes([0xFF] * 6 + [0x7F, 0x81])),      # MBF64: bits past 32 lost, INEXACT
    (7, bytes([0, 0, 0, 0, 0, 0, 0x40, 0x81])),
    (8, bytes(8)),                              # a reserved format: BADOP
]
MODES = (0x12, 0x82, 0x92)                      # with ROUND, SINGLE, both (RUN set in each)


def fld_fst(steps, fmt, value, outs):
    steps.append(f"cmd 01 30 {fmt:02X} {pad8(value).hex()}")                  # FLD R3
    for out in outs:
        steps.append(f"cmd 02 03 {out:02X} {bytes(8).hex()}")                 # FST R3


def kernel_steps():
    steps = []
    for cmd in (0x00, 0x40, 0x06, 0x80, 0x03, 0x2A):     # NOP twice, BADOP twice, two commands with no routine
        steps.append(f"cmd {cmd:02X} 00 00 {bytes(8).hex()}")
    steps.append("control 02")
    for fmt, value in LOADS:                            # each load, and its store to its own format
        fld_fst(steps, fmt, value, [fmt if fmt < 8 else 0])
    fld_fst(steps, 0, LOADS[1][1], [0, 1, 2, 3, 4, 5, 6, 7, 11])     # one value to every format, and a reserved one
    fld_fst(steps, 4, LOADS[13][1], [2, 3, 5, 1])       # INT32 to the narrower integers and FIXED: OPERR; IEEE32
    fld_fst(steps, 1, LOADS[8][1], [1, 6])              # FLT_MAX, saturated
    fld_fst(steps, 0, mbf40(0, 0x01, 0x40000000), [1])  # MBF's smallest range, IEEE32's underflow: UNF
    for mode in MODES:                                  # the rounding modes, on values whose low bits are lost
        steps.append(f"control {mode:02X}")
        for k in (1, 4, 17):
            fld_fst(steps, LOADS[k][0], LOADS[k][1], [6, 1, 0, 4])
    steps.append("control 02")
    steps.append(f"job {job(0x7F, 5, fmt=0).hex()}")                          # SYNC, the built-in job
    steps.append("until-end")
    return steps


TABLE = [-50, -3, 0, 7, 19, 40, 1000]
KEYS = [19, -50, 1000, 5, -51, 2000, 0]


def example_steps():
    s = ["overlay example.mc",
         f"alloc 1 {len(TABLE) + 1}", f"write 1 {i32([len(TABLE)] + TABLE).hex()}",
         f"alloc 2 {len(KEYS)}", f"write 2 {i32(KEYS).hex()}",
         f"alloc 3 {len(KEYS)}",
         f"job {job(0x80, len(KEYS), a=2, b=1, strb=0, d=3).hex()}", "until-end"]
    xs, ys = [1, -5, 2 ** 31 - 1, -2 ** 31, 123456789, 0], [2, 5, 1, -1, -987654321, 0]
    for h, v in ((4, xs), (5, ys), (6, [0] * 6)):
        s += [f"alloc {h} 6", f"write {h} {i32(v).hex()}"]
    s += [f"job {job(0x81, 6, a=4, b=5, d=6).hex()}", "until-end"]
    # a scalar command served at a jnext of a walk: FLD R3 between the walk's steps
    keys = KEYS * 4
    s += [f"alloc 7 {len(keys)}", f"write 7 {i32(keys).hex()}", f"alloc 8 {len(keys)}",
          f"job {job(0x80, len(keys), a=7, b=1, strb=0, d=8).hex()}", "until-done 3",
          f"cmd 01 30 00 {pad8(mbf40(1, 0x95, 0x16B4C000)).hex()}", "until-end"]
    # the table's length larger than its handle: a probe past the handle reads 0, with OPERR
    s += ["alloc 9 4", f"write 9 {i32([9, 1, 2, 3]).hex()}", "alloc 10 2", f"write 10 {i32([2, 30]).hex()}",
          "alloc 11 2", f"job {job(0x80, 2, a=10, b=9, strb=0, d=11).hex()}", "until-end"]
    return s


def deep_steps():
    xs = list(range(-6, 6))
    return ["overlay deep.mc",
            f"alloc 1 {len(xs)}", f"write 1 {i32(xs).hex()}", f"alloc 2 {len(xs)}",
            f"job {job(0x80, len(xs), a=1, d=2).hex()}", "until-done 2",
            f"cmd 01 50 03 {pad8(struct.pack('<h', 300)).hex()}",            # FLD R5 = 300, at a jnext
            "until-done 4",
            f"cmd 02 05 02 {bytes(8).hex()}",                                 # FST R5 to INT8: saturated, OPERR
            "until-end"]


RUNS = {"kernel": kernel_steps, "example": example_steps, "deep": deep_steps}


# -- running them under usim.py -------------------------------------------------------------------------------------

def job_start(card, args):
    """The front end's hand-over: each operand's first element, stride and handle bounds (usim.py's own)."""
    j = struct.unpack("<BBHHHHHHHbbbBBBH", args)
    ptrs, bounds = card.job_addresses(j)
    op, flags, count, scalar, param, fmt = j[0], j[1], j[2], j[12], j[13], j[14]
    return op, count, ptrs, flags, scalar, param, fmt, bounds


def run(usim, mcfile, image, steps, folder):
    out = io.StringIO()
    card = usim.Card(image, out)
    for line in steps:
        out.write(f"# > {line}\n")
        word, *rest = line.split()
        if word == "overlay":
            card.store.overlay((folder / rest[0]).read_bytes())
        elif word == "control":
            card.control = int(rest[0], 16)
        elif word == "alloc":
            card.mem_alloc(int(rest[0]), int(rest[1]))
        elif word == "write":
            card.mem_write(int(rest[0]), bytes.fromhex(rest[1]))
        elif word == "cmd":
            cmd, regsel, fmt = (int(x, 16) for x in rest[:3])
            if card.scalar(cmd, regsel, fmt, bytes.fromhex(rest[3]), MAX_CYCLES) is None:
                raise SystemExit(f"ooap_traces.py: {line}: no DONE")
            out.write(f"# = opbuf {bytes(card.opbuf).hex()} errcode {card.errcode:02X}\n")
        elif word == "job":
            op, count, (a, b, d), flags, scalar, param, fmt, bounds = job_start(card, bytes.fromhex(rest[0]))
            card.replies.clear()
            if not card.submit_job(op, count, a, b, d, flags, scalar, param, fmt, bounds):
                raise SystemExit(f"ooap_traces.py: {line}: refused")
        elif word == "until-done":
            n = int(rest[0])
            card.run(lambda c: c.job is None or c.job.done >= n, MAX_CYCLES)
        elif word == "until-end":
            card.run(lambda c: c.job is None, MAX_CYCLES)
            if card.job is not None:
                raise SystemExit(f"ooap_traces.py: {line}: no REPLY")
            for op, status, done, first in card.replies:
                out.write(f"# = reply {op:02X} {status:02X} {done} {first:04X}\n")
        else:
            raise SystemExit(f"ooap_traces.py: {line}: no such step")
    for h, (slot, slots) in sorted(card.handles.items()):
        out.write(f"# = mem {h} {card.mem_read(h).hex()}\n")
    for i in range(16):
        out.write(f"# = reg {i} {card.mant.ram[i]:010X} {card.exp.ram[i]:03X} {card.signs[i]}\n")
    return out.getvalue()


def assemble(tree, source, calls, out):
    r = subprocess.run([sys.executable, "-I", "-B", str(tree / "tools" / "uasm.py"), str(source), "--import",
                        str(calls), "-o", str(out)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"ooap_traces.py: uasm.py {source}: {r.stderr.strip()}")


def make(tree, folder):
    sys.path.insert(0, str(tree / "tools"))
    import mcfile  # noqa: E402
    import usim  # noqa: E402

    folder.mkdir(parents=True, exist_ok=True)
    calls = vendored() / "calls.sym"
    assemble(tree, tree / "ucode" / "examples" / "example.uc", calls, folder / "example.mc")
    with tempfile.TemporaryDirectory() as tmp:
        for name, text in (("deep", DEEP), ("scratch", SCRATCH), ("mid", MID)):
            src = pathlib.Path(tmp) / f"{name}.uc"
            src.write_text(f'.include "{tree / "ucode" / "names.uc"}"\n' + text)
            assemble(tree, src, calls, folder / f"{name}.mc")
    image = (vendored() / "ap.mc").read_bytes()
    for name, steps in RUNS.items():
        (folder / f"{name}.trace").write_text(run(usim, mcfile, image, steps(), folder))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true", help="compare with the committed traces; write nothing")
    args = ap.parse_args()
    tree = os.environ.get("OOAP_TREE")
    if not tree:
        raise SystemExit("ooap_traces.py: set OOAP_TREE to an ooap checkout at the pin")
    tree = pathlib.Path(tree).resolve()
    commit, _ = pin()
    head = subprocess.run(["git", "-C", str(tree), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    if head != commit:
        raise SystemExit(f"ooap_traces.py: {tree} is at {head[:12]}, the pin is {commit[:12]}")
    if not args.check:
        make(tree, OUT)
        print(f"ooap_traces.py: {', '.join(RUNS)} written in {OUT.relative_to(REPO)}")
        return 0
    with tempfile.TemporaryDirectory() as tmp:
        make(tree, pathlib.Path(tmp))
        bad = [p.name for p in sorted(pathlib.Path(tmp).iterdir())
               if not (OUT / p.name).exists() or (OUT / p.name).read_bytes() != p.read_bytes()]
    print(f"ooap_traces.py: {'differ: ' + ', '.join(bad) if bad else 'the committed traces are usim.py' + chr(39) + 's'}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
