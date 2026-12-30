#!/usr/bin/env python3
"""The reference traces test_ooap_engine holds the emulator's microcode engine to: each made by ooap's own simulator,
tools/usim.py, from an ooap checkout at the pinned release (ooap/ooap.pin), over the vendored bank-0 image.

    python3 -m venv /tmp/ooap-venv && /tmp/ooap-venv/bin/pip install -r ../ooap/tools/requirements.txt
    OOAP_TREE=../ooap /tmp/ooap-venv/bin/python3 -I tools/ooap_traces.py           # write test/host/ooap_traces/
    OOAP_TREE=../ooap /tmp/ooap-venv/bin/python3 -I tools/ooap_traces.py --check   # the committed ones are usim.py's

A trace is ooap's docs/trace.md format, a line a microcycle. Its comments carry the run that made it, so the C++ test
needs no copy of the steps: `# > ` lines are the host's steps, in order, and `# = ` lines what the host saw after
them (OPBUF and ERRCODE after a command, a job's REPLY, a handle's bytes, the registers at the end). The steps:

    # > overlay FILE              load FILE (beside the trace) into bank 1, as a UCLOAD that passes leaves it
    # > control HH                CONTROL (its ROUND and SINGLE: the mode a command or job takes)
    # > alloc H SLOTS             a handle of SLOTS slots, after the last one (from slot 0)
    # > write H HEX               bytes into handle H from its start
    # > cmd CMD REGSEL FMT HEX    a scalar command, OPBUF's 8 bytes, run to its DONE
    # > job HEX units A B D        JOB's 44 bytes, handed to the engine as the front end would, not run yet; each
                                  unit's mode from a built-in operation, as usim.py's unit_modes sets it: its
                                  group width, COUNT where it runs its rows by its own steps (else 0) and 1 where
                                  it is indexed, as W,O,I
    # > until-done N              run until the job has done N elements
    # > until-end                 run until the job ends
    # > boot FILE                 power-on (FWRESTART) with FILE (beside the trace) as bank 0, not the vendored image
    # > until-halt                run until the card halts (a BRK)

The example overlay (ooap's ucode/examples/example.uc) and deep.mc (ooap's test_usim.py's deepest allowed call
path) are assembled against the vendored calls.sym, and written beside the traces; so is scratch.mc, which no trace
runs: test_ooap_overlays' overlay that wrongly keeps a value in R9 across jnext (ooap issue 29, RD29-14), and
mid.mc, its copy with words between an element's read and its store, where a command is written (ooap issue 37); and
acc.mc, an overlay that keeps a sum in R2 across its jnext, where a command is served (R150-1). cover.mc is a bank-0
image of its own, which cover.trace boots: it runs every code of every field the other traces leave out (ooe-6502
issue 143).

ooap's tools are read from OOAP_TREE, which must be at the pin. The Python that runs this needs ooap's
tools/requirements.txt (mpmath), in a scratch virtualenv as above: cover.mc's constant ROM is crom.py's.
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


# An overlay that keeps a sum in R2 across its jnext, as an overlay may (R0-R7 are its own): each element adds 1 to
# R2's exponent, so R2 = 1.0 ends as 2^COUNT. A command served at its jnext must neither wipe it nor read it stale
# (R150-1). $80 reads nothing and writes nothing.
ACC = """\
.bank 1
.name ACC
.revision 1
.context job
acc:    seq=CJS next=jargs
aloop:  dsrc=IMM imm=1 a=2 b=2 mi=NOP,OR,ZA ei=RAMF,ADD,DA
        host=ENDEL
        seq=CJS next=jnext
        seq=CJP cond=CZERO next=jend
        seq=CJP next=aloop
.mapjob $80 acc
"""


def pin():
    with open(REPO / "ooap" / "ooap.pin", encoding="utf-8") as f:
        lines = [line.split("#", 1)[0].split() for line in f]
    return lines[0][0], {p[0]: p[1] for p in lines[1:] if p}


def vendored():
    return REPO / "ooap" / pin()[1]["release"].removeprefix("ooap-")


# cover.mc: a bank-0 image of its own that runs every code of every field the other traces leave out (ooe-6502 issue
# 143, R142-1): every SEQ instruction (each that tests COND both ways, JZ by a reset that comes back), every COND,
# each group's every source, function and destination, every CARRY, DSRC, ALIGN, SGN and product part, every VMEM
# code, every HOST code and FLAGS, every RSEL, the crossbar in every format (0-15) through OPBUF and vector memory,
# LDPTR inside and outside its handle, and BRK; and firmware 0.3's (ooe-6502 issue 159; ooap issue 46): the product
# parts (HI40, FIX, LO32, HI32), the aligner's bit shifts (0, 1, 7, 8, 39, 40; past 40 by the E latch), DSTEP and
# TSTLT, the raw formats and ARGS2, AODD both ways, every element width and address mode by rows (a 2-D run), and
# the built-in operations' unit modes (a group of 2, an indexed unit, a unit that runs its own rows). It is bank 0's
# so that JZ, JMAP, CJV, JOBEND and a scalar command's own words (REGSEL, HOST DONE, OPBUF, TEXT and ERR while a
# command runs) are its to use. Its constant ROM is ooap's tools/crom.py's, which needs ooap's mpmath
# (tools/requirements.txt, in a scratch virtualenv) in the Python that runs this; make() holds it to the vendored ROM.
# It has no scalar command served inside a job, so it runs the same at the pin and under ooap issue 37's rules.
COVER = """\
.bank 0
.name COVER
.revision 1

; -- the reset, the trap, the idle loop ------------------------------------------------------------------------------
; $0000 is power-on's and JZ's: at power-on the flags are clear, so it goes on to the trap and the idle loop; the job's
; JZ comes with C set, and goes back into the job.
        .org $000
        .context any
reset:  seq=CJP cond=C next=jzback
trap:   seq=CJP next=idle
idle:   seq=CJS cond=HOST next=serve
        seq=CJP cond=JOB next=job
        seq=CJP next=idle
serve:  seq=CJV
job:    seq=JMAP

; -- $00 SC: a scalar command through REGSEL and the crossbar, by FMT -------------------------------------------------
        .context scalar
sc:     dsrc=OPBUF b=d mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR             ; R[d] = OPBUF by FMT
        a=s b=d mi=RAMF,ADD,AB ei=RAMF,ADD,AB carry=Z sgn=XOR flags     ; R[d] += R[s]
        a=s b=R9 mi=RAMF,OR,ZA ei=RAMF,OR,ZA sgn=COPY                   ; R9 = R[s]
        a=s mi=NOP,OR,ZA ei=NOP,OR,ZA host=OPBUF                        ; OPBUF = R[s] by FMT
        dsrc=OPBUF b=R10 mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR           ; and read back
        a=R10 mi=NOP,OR,ZA host=TEXT                                    ; its low byte to TEXT
        dsrc=IMM imm=$84 mi=NOP,OR,DZ host=ERR                          ; DZ and INEXACT
        dsrc=ZERO mi=NOP,OR,DZ host=ERR                                 ; an ERR of nothing
        seq=CRTN host=DONE
        .map $00 sc

; -- $46 COV: every other code, once or more ---------------------------------------------------------------------------
        .context job
cov:    dsrc=IMM imm=FMT_ARGS mi=NOP,OR,DZ vmem=LDFMT                   ; the job's argument latch
        dsrc=OPBUF b=R12 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        a=s b=d mi=RAMF,OR,DA ei=RAMF,OR,DA                             ; RSEL in a job: SCALAR
        dsrc=IMM imm=FMT_ARGS2 mi=NOP,OR,DZ vmem=LDFMT                  ; the job's second argument latch
        dsrc=OPBUF b=R12 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        dsrc=IMM imm=FMT_BYTE mi=NOP,OR,DZ vmem=LDFMT
        dsrc=IMM imm=$5A mi=NOP,OR,DZ host=TEXT                         ; TEXT at the pointer
        dsrc=OPBUF b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ                    ; TEXT read back, by BYTE
        dsrc=IMM imm=4 mi=NOP,OR,DZ vmem=LDFMT
        dsrc=IMM imm=$123 mi=NOP,OR,DZ ei=NOP,OR,DZ host=OPBUF          ; OPBUF in a job
        dsrc=OPBUF b=R14 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        host=DONE                                                       ; no command: nothing
        dsrc=IMM imm=ERR_UNF mi=NOP,OR,DZ host=ERR                      ; the job's first exception: UNF

; the slices: every destination, function and source, both groups, and every CARRY; each result read back (`see`),
; so that the trace's F shows what a destination wrote to RAM and Q
        .macro SEE r
        a={r} mi=NOP,OR,ZA ei=NOP,OR,ZA
        mi=NOP,OR,ZQ ei=NOP,OR,ZQ
        .endm
        dsrc=IMM imm=$9C5 b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        dsrc=IMM imm=$3A7 b=R14 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        dsrc=IMM imm=$E81 mi=QREG,OR,DZ ei=QREG,OR,DZ carry=Z            ; Q = D
        SEE R13
        dsrc=IMM imm=$411 a=R13 b=R15 mi=RAMF,OR,DA ei=RAMF,OR,DA carry=F1
        SEE R15
        a=R13 b=R15 mi=RAMQD,ADD,AQ ei=RAMQD,ADD,AQ carry=FCO flags
        SEE R15
        a=R13 b=R14 mi=RAMD,SUBR,AB ei=RAMD,SUBR,AB carry=FS flags
        SEE R14
        dsrc=IMM imm=$0F0 b=R13 mi=RAMQU,SUBS,DQ ei=RAMQU,SUBS,DQ carry=ONEF1 flags
        SEE R13
        dsrc=ZERO b=R14 mi=RAMF,EXNOR,DZ ei=RAMF,EXNOR,DZ                ; all ones: FN's fill is 1
        b=R14 mi=RAMU,NOTRS,ZB ei=RAMU,NOTRS,ZB carry=FN flags
        SEE R14
        a=R15 b=R13 mi=RAMA,SUBR,ZQ ei=RAMA,SUBR,ZQ carry=ONE flags
        SEE R13
        a=R14 b=R15 mi=NOP,AND,ZA ei=NOP,AND,ZA carry=C flags
        a=R15 b=R15 mi=RAMF,EXNOR,ZA ei=RAMF,EXNOR,ZA flags              ; NOT R15
        SEE R15
        b=R15 mi=RAMQD,EXNOR,ZB ei=RAMU,EXNOR,ZB carry=FN
        SEE R15
        a=R13 b=R14 mi=RAMQU,EXOR,AB ei=RAMQD,AND,AQ carry=FCO
        SEE R14
        a=R14 b=R13 mi=RAMD,ADD,AB ei=RAMU,SUBS,DA carry=ONEF1
        SEE R13
        a=R13 b=R14 mi=RAMU,ADD,AB ei=RAMD,NOTRS,AB carry=F1
        SEE R14
        a=R13 b=R14 mi=RAMQD,SUBS,AB ei=RAMQU,EXOR,AB carry=FS
        SEE R14

; COND on the flags, each both ways: Z, N, C, V, NORM, ENEG, EZERO
        dsrc=ZERO mi=NOP,OR,DZ ei=NOP,OR,DZ flags                       ; Z, EZERO
        seq=CJP cond=Z next=c1
        seq=JZ
c1:     seq=CJP cond=EZERO next=c2
        seq=JZ
c2:     seq=CJP cond=N next=fail
        seq=CJP cond=C next=fail
        seq=CJP cond=V next=fail
        seq=CJP cond=NORM next=fail
        seq=CJP cond=ENEG next=fail
        dsrc=ZERO b=R13 mi=RAMF,EXNOR,DZ ei=RAMF,EXNOR,DZ               ; all ones
        a=R13 b=R13 mi=RAMD,OR,ZA ei=RAMD,OR,ZA carry=Z                 ; $7F..F
        a=R13 mi=NOP,ADD,ZA ei=NOP,ADD,ZA carry=ONE flags               ; + 1: N, V, NORM, ENEG; not Z
        seq=CJP cond=Z next=fail
        seq=CJP cond=EZERO next=fail
        seq=CJP cond=N next=c3
        seq=JZ
c3:     seq=CJP cond=V next=c4
        seq=JZ
c4:     seq=CJP cond=NORM next=c5
        seq=JZ
c5:     seq=CJP cond=ENEG next=c6
        seq=JZ
c6:     seq=CJP cond=C next=fail
        a=R13 b=R13 mi=RAMF,ADD,AB ei=RAMF,ADD,AB carry=Z flags         ; $7F..F doubled less 1: no carry
        a=R13 mi=NOP,SUBS,ZA ei=NOP,SUBS,ZA carry=ONE flags             ; 0 - R13: a borrow, so no C
        seq=CJP cond=C next=fail
        b=R13 mi=RAMF,AND,ZA ei=RAMF,AND,ZA                             ; R13 = 0
        a=R13 mi=NOP,SUBS,ZA ei=NOP,SUBS,ZA carry=ONE flags             ; 0 - 0: C
        seq=CJP cond=C next=c7
        seq=JZ
; sticky, Q0, the element count, and the live ones
c7:     dsrc=IMM imm=3 b=R13 mi=RAMF,OR,DZ host=CLRSTK
        seq=CJP cond=STICKY next=fail
        a=R13 b=R13 mi=RAMD,OR,ZA carry=Z                               ; a 1 shifted out: sticky
        seq=CJP cond=STICKY next=c8
        seq=JZ
c8:     dsrc=IMM imm=1 mi=QREG,OR,DZ host=CLRSTK
        seq=CJP cond=Q0 next=c9
        seq=JZ
c9:     seq=CJP cond=STICKY next=fail
        mi=QREG,AND,ZA a=R13 b=R13
        seq=CJP cond=Q0 next=fail
        seq=CJP cond=CZERO next=fail
        seq=CJP cond=HOST next=fail
        seq=CJP cond=JOB next=fail
        seq=CJP cond=HALT next=fail
        seq=CJP cond=NEVER next=fail
        seq=CJP cond=ALWAYS next=c10
        seq=JZ
c10:

; the sequencer: every instruction the kernel's words don't use, each both ways
        seq=LDCT count=2
rp:     seq=RPCT next=rp                                                ; 2, 1, then on
        seq=PUSH cond=ALWAYS count=1                                    ; push rf; the counter 1
rf:     seq=RFCT                                                        ; back to rf once, then pop
        dsrc=IMM imm=2 b=R13 mi=RAMF,OR,DZ
        seq=PUSH cond=NEVER count=7                                     ; push lp; the counter kept (0)
lp:     a=R13 b=R13 mi=RAMF,SUBR,ZA carry=Z flags                       ; R13 - 1: 1, then 0
        seq=LOOP cond=Z                                                 ; not Z: back to lp; Z: pop, on
        seq=PUSH cond=ALWAYS count=1                                    ; push tw; the counter 1
tw:     seq=TWB cond=NEVER next=tw2                                     ; the counter 1: back; 0: pop, to tw2
        seq=JZ
tw2:    seq=PUSH cond=ALWAYS count=3
        seq=TWB cond=ALWAYS next=fail                                   ; pass: pop, the counter less 1, on
rp2:    seq=RPCT next=rp2                                               ; the counter run out: 2, 1, 0
        seq=PUSH cond=NEVER count=0
        seq=CJPP cond=NEVER next=fail                                   ; fail: on, the stack kept
        seq=CJPP cond=ALWAYS next=cj                                    ; pass: pop, to cj
        seq=JZ
cj:     seq=LDCT count=subr
        seq=JSRP cond=ALWAYS next=subd                                  ; pass: call D
        seq=JSRP cond=NEVER next=fail                                   ; fail: call the register
        seq=JRP cond=NEVER next=fail                                    ; fail: to the register
jrp:    seq=JRP cond=ALWAYS next=jrd                                    ; pass: to D
        seq=JZ
jrd:    seq=CJV cond=NEVER                                              ; a vector not taken
        seq=CJS cond=NEVER next=fail                                    ; a call not taken
        seq=CJS cond=ALWAYS next=crt
        seq=CJP next=dsr
crt:    seq=CRTN cond=NEVER                                             ; a return not taken
        seq=CRTN cond=ALWAYS
subd:   seq=CRTN
subr:   seq=LDCT count=jrq                                              ; the register: jrq, not the next word
        seq=CRTN
jrq:    seq=CJP next=jrp

; the D bus: CROM, PROD, ALIGN, LZC (ZERO, VMEM, OPBUF and IMM are elsewhere)
dsr:    dsrc=IMM imm=5 mi=NOP,OR,DZ vmem=LDROM
        dsrc=CROM imm=3 b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ               ; the ROM at 5 + 3
        dsrc=IMM imm=$FF0 mi=NOP,OR,DZ vmem=LDROM
        dsrc=CROM imm=$FFF b=R14 mi=RAMF,OR,DZ ei=RAMF,OR,DZ            ; past its end: 0
        dsrc=ZERO mi=NOP,OR,DZ vmem=LDROM
        dsrc=CROM imm=0 b=R15 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA align=LDMA
        a=R15 mi=NOP,OR,ZA align=LDMB
        dsrc=PROD msel=HI40 b=R14 mi=RAMF,OR,DZ host=CLRSTK            ; both negative: its low 24 bits to sticky
        dsrc=PROD msel=FIX b=R14 mi=RAMF,ADD,DA a=R14
        dsrc=PROD msel=LO32 b=R14 mi=RAMF,ADD,DA a=R14
        dsrc=PROD msel=HI32 b=R14 mi=RAMF,ADD,DA a=R14
        dsrc=IMM imm=$7C5 mi=NOP,OR,DZ align=LDMB                       ; MB small and positive
        dsrc=PROD msel=HI40 b=R15 mi=RAMF,OR,DZ host=CLRSTK
        dsrc=PROD msel=FIX b=R15 mi=RAMF,OR,DZ
        dsrc=PROD msel=LO32 b=R15 mi=RAMF,OR,DZ
        dsrc=PROD msel=HI32 b=R15 mi=RAMF,OR,DZ
        a=R15 mi=NOP,OR,ZA align=LDMB
        a=R13 mi=NOP,OR,ZA ei=NOP,OR,ZA host=CLRSTK
        dsrc=ALIGN align=PASS b=R15 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        .macro SHIFT mode k
        a=R13 mi=NOP,OR,ZA host=CLRSTK
        dsrc=ALIGN align={mode} imm={k} b=R15 mi=RAMF,OR,DZ             ; a right shift's bits out into sticky
        .endm
        SHIFT RIMM 0
        SHIFT RIMM 1
        SHIFT RIMM 7
        SHIFT RIMM 8
        SHIFT RIMM 39
        SHIFT RIMM 40
        SHIFT LIMM 0
        SHIFT LIMM 1
        SHIFT LIMM 7
        SHIFT LIMM 8
        SHIFT LIMM 39
        SHIFT LIMM 40
        dsrc=IMM imm=17 a=R13 mi=NOP,OR,ZA ei=NOP,OR,DZ                 ; E = 17: 17 bits
        dsrc=ALIGN align=REXP b=R15 mi=RAMF,OR,DZ
        dsrc=IMM imm=40 a=R13 mi=NOP,OR,ZA ei=NOP,OR,DZ                 ; E = 40: everything
        dsrc=ALIGN align=REXP b=R15 mi=RAMF,OR,DZ
        dsrc=IMM imm=$7FF a=R13 mi=NOP,OR,ZA ei=NOP,OR,DZ               ; E past 40: everything
        dsrc=ALIGN align=REXP b=R15 mi=RAMF,OR,DZ
        dsrc=IMM imm=1 a=R13 mi=NOP,OR,ZA ei=NOP,OR,DZ                  ; E = 1
        dsrc=ALIGN align=REXP b=R15 mi=RAMF,OR,DZ
        dsrc=IMM imm=$FF8 a=R13 mi=NOP,OR,ZA ei=NOP,OR,DZ               ; E negative: none
        dsrc=ALIGN align=REXP b=R15 mi=RAMF,OR,DZ
        dsrc=IMM imm=$4C mi=NOP,OR,DZ
        dsrc=ALIGN align=LLZC b=R15 mi=RAMF,OR,DZ
        dsrc=ZERO mi=NOP,OR,DZ
        dsrc=ALIGN align=LLZC b=R15 mi=RAMF,OR,DZ                       ; 0: 40 zeros, 0
        dsrc=IMM imm=$4C mi=NOP,OR,DZ
        dsrc=LZC b=R15 mi=RAMF,OR,DZ ei=RAMF,OR,DZ

; the sign unit: every operation, each result brought to N by TSTA (so the trace's flags show it)
        dsrc=ZERO b=R13 mi=NOP,OR,DZ sgn=SET                            ; S13 = 1
        a=R13 sgn=TSTA flags
        a=R13 b=R14 sgn=COPY                                            ; S14 = 1
        a=R14 sgn=TSTA flags
        a=R13 b=R15 sgn=NEG                                             ; S15 = 0
        a=R15 sgn=TSTA flags
        a=R13 b=R15 sgn=INV                                             ; S[A] 1, S[B] 0: S15 = 1
        a=R15 sgn=TSTA flags
        a=R13 b=R14 sgn=XOR                                             ; S14 = 0
        a=R14 sgn=TSTA flags
        a=R14 b=R15 sgn=NEG                                             ; S[A] 0, S[B] 1: S15 = 1
        a=R15 sgn=TSTA flags
        b=R13 sgn=CLR                                                   ; S13 = 0
        a=R13 sgn=TSTA flags
        a=R15 b=R13 sgn=KEEP                                            ; S13 still 0
        a=R13 sgn=TSTA flags
        a=R14 mi=NOP,OR,ZA b=R13 sgn=N                                  ; R14's top bit: 0
        a=R13 sgn=TSTA flags
        dsrc=IMM imm=1 mi=NOP,SUBR,DZ carry=Z b=R15 sgn=N               ; 0 - 1: F's top bit set
        a=R15 sgn=TSTA flags
        seq=CJP cond=N next=s1
        seq=JZ
s1:     a=R15 b=R13 sgn=TSTX flags
        seq=CJP cond=N next=s2
        seq=JZ
s2:

; DSTEP: N clear, S - R with a carry-in of 1; N set, R + S with 0; the fill the quotient bit, F's top bit inverted,
; into Q (RAMQU) and into RAM (RAMD); the exponent group by CARRY as ever
        dsrc=IMM imm=$5A3 b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        dsrc=IMM imm=$C3 mi=QREG,OR,DZ
        dsrc=ZERO b=R14 mi=RAMF,EXNOR,DZ ei=RAMF,OR,DZ                  ; R14 all ones (-1)
        dsrc=ZERO mi=NOP,OR,DZ flags                                    ; N clear
        a=R13 b=R14 mi=RAMQU,ADD,AB ei=NOP,ADD,AB carry=ONE sgn=DSTEP flags
        SEE R14
        a=R13 b=R14 mi=RAMQU,ADD,AB ei=RAMF,ADD,AB carry=C sgn=DSTEP flags
        SEE R14
        dsrc=ZERO mi=NOP,EXNOR,DZ flags                                 ; N set
        a=R13 b=R14 mi=RAMQU,ADD,AB carry=ONE sgn=DSTEP flags
        SEE R14
        dsrc=ZERO mi=NOP,EXNOR,DZ flags
        a=R13 b=R14 mi=RAMD,SUBS,AB carry=F1 sgn=DSTEP flags
        SEE R14
        dsrc=ZERO mi=NOP,OR,DZ flags
        a=R13 b=R15 mi=RAMD,OR,AB carry=FCO sgn=DSTEP flags
        SEE R15
; TSTLT: N is F's top bit XOR V, with FLAGS; without, nothing
        dsrc=ZERO b=R13 mi=RAMF,EXNOR,DZ                                ; R13 = -1
        a=R13 b=R14 mi=RAMD,OR,ZA carry=Z                               ; R14 = $7F..F, the largest
        a=R14 b=R13 mi=NOP,SUBS,AB carry=ONE sgn=TSTLT flags            ; max - (-1): V, F's top set, so N clear
        seq=CJP cond=N next=fail
        a=R13 b=R14 mi=NOP,SUBS,AB carry=ONE sgn=TSTLT flags            ; -1 - max: no V, F's top set: N
        seq=CJP cond=N next=s3
        seq=JZ
s3:     a=R14 b=R13 mi=NOP,SUBS,AB carry=ONE sgn=TSTLT                  ; no FLAGS: N kept
        seq=CJP cond=N next=s4
        seq=JZ
s4:     dsrc=PROD msel=FIX a=R13 b=R14 mi=NOP,SUBS,AB carry=ONE flags   ; DSRC PROD: MSEL is the product's

; every format of the crossbar through vector memory: A's element k by format k, stored to D's element k
        .macro LDST k
        dsrc=IMM imm={k} mi=NOP,OR,DZ vmem=LDFMT
        vmem=RDA+
        dsrc=VMEM b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR
        a=R13 b=R13 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD+
        .endm
        LDST 0
        LDST 1
        LDST 2
        LDST 3
        LDST 4
        LDST 5
        LDST 6
        LDST 7
        LDST 8
        LDST 9
        LDST 10
        LDST 11
        LDST 12
        LDST 13
        LDST 14
        LDST 15
; the other reads and writes: through B, D and A, without a step and with one
        dsrc=IMM imm=7 mi=NOP,OR,DZ vmem=LDFMT                          ; MBF64: a write changes the whole slot
        vmem=RDB
        dsrc=VMEM b=R14 mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR vmem=RDB+
        dsrc=VMEM b=R15 mi=RAMF,ADD,DA a=R14 ei=RAMF,OR,DZ sgn=XBAR vmem=RDD
        dsrc=VMEM a=R15 mi=NOP,ADD,DA vmem=RDD+
        a=R14 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRB
        a=R15 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRB+
        a=R14 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRA
        a=R15 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRA+
        a=R15 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD
        vmem=NONE
; LDPTR: inside, outside (a read 0 and OPERR), and back inside
        dsrc=IMM imm=1 b=R13 mi=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=A
        dsrc=IMM imm=$800 b=R13 mi=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=B
        vmem=RDB
        dsrc=VMEM b=R14 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        a=R14 mi=NOP,OR,ZA vmem=WRB
        dsrc=ZERO mi=NOP,OR,DZ vmem=LDPTR unit=B
        dsrc=IMM imm=2 b=R13 mi=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=D
        vmem=RDA
        dsrc=VMEM b=R15 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
; HOST: sticky cleared, the element ended
        host=CLRSTK
        host=ENDEL
        seq=CJP cond=CZERO next=fail
        host=ENDEL
        seq=CJP cond=CZERO next=jzgo
        seq=JZ
; JZ: back to $0000, with C set, which comes back here
jzgo:   b=R13 mi=RAMF,AND,ZA
        a=R13 mi=NOP,SUBS,ZA carry=ONE flags                            ; 0 - 0: C
        seq=JZ
jzback: seq=CJP next=done
fail:   seq=CJP next=fail                                               ; never reached: the job would never end
done:   seq=CJP next=idle host=JOBEND
        .mapjob $46 cov

; -- $47 AM: the element widths and the address modes, by rows: A one byte, linear, from an odd element; B two
; bytes, circular, by 3; D four, bit-reversed (PARAM's high byte 2); every unit's next row by its pitch
am:     dsrc=IMM imm=FMT_ARGS2 mi=NOP,OR,DZ vmem=LDFMT
        dsrc=OPBUF b=R12 mi=RAMF,OR,DZ ei=RAMF,OR,DZ                    ; PARAM, ROWS and MODES
aloop:  seq=CJP cond=AODD next=aodd
        dsrc=IMM imm=FMT_RAWS mi=NOP,OR,DZ vmem=LDFMT                   ; A even: its byte, sign-extended
        seq=CJP next=ard
aodd:   dsrc=IMM imm=FMT_RAWU mi=NOP,OR,DZ vmem=LDFMT                   ; A odd: zero-extended
ard:    vmem=RDA+
        dsrc=VMEM b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        dsrc=IMM imm=FMT_RAWS mi=NOP,OR,DZ vmem=LDFMT
        vmem=RDB+
        dsrc=VMEM a=R13 b=R14 mi=RAMF,ADD,DA ei=RAMF,OR,DZ              ; + B's two bytes, sign-extended
        a=R14 mi=NOP,OR,ZA vmem=WRD+                                    ; D's four bytes, raw
        host=ENDEL
        seq=CJP cond=CZERO next=amore
        seq=CJP next=aloop
; the other formats through narrow elements, and LDPTR in each mode
amore:  dsrc=ZERO mi=NOP,OR,DZ vmem=LDFMT                               ; MBF40 into B's two bytes: its first two
        a=R13 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRB
        dsrc=IMM imm=8 mi=NOP,OR,DZ vmem=LDFMT                          ; INT32HI: D's element at the latch's 4-7
        vmem=RDD
        dsrc=VMEM b=R15 mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR
        a=R15 b=R15 mi=RAMF,ADD,AB ei=RAMF,OR,ZA
        a=R15 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD                        ; and back, from the value's bytes 4-7
        dsrc=IMM imm=1 mi=NOP,OR,DZ vmem=LDFMT                          ; IEEE32 through A's one byte
        a=R15 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRA
        dsrc=IMM imm=FMT_BYTE mi=NOP,OR,DZ vmem=LDFMT                   ; a byte read through A: the whole slot
        vmem=RDA
        dsrc=VMEM b=R15 mi=RAMF,OR,DZ
        dsrc=IMM imm=$3C mi=NOP,OR,DZ vmem=WRA                          ; and a byte written at the text pointer
        dsrc=IMM imm=FMT_RAWU mi=NOP,OR,DZ vmem=LDFMT
        dsrc=IMM imm=1 b=R13 mi=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=D                            ; bit-reversed D: its start + 1
        vmem=RDD+
        dsrc=VMEM b=R15 mi=RAMF,OR,DZ
        vmem=RDD
        dsrc=VMEM a=R15 b=R15 mi=RAMF,ADD,DA
        dsrc=IMM imm=2 b=R13 mi=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=B                            ; circular B: its start + 2, inside
        vmem=RDB+
        dsrc=VMEM b=R15 mi=RAMF,OR,DZ
        vmem=RDB                                                        ; a step past its end comes round
        dsrc=VMEM a=R15 b=R15 mi=RAMF,ADD,DA
        dsrc=IMM imm=100 b=R13 mi=RAMF,OR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=B                            ; past its handle: no modulo, outside
        vmem=RDB
        dsrc=VMEM a=R15 b=R15 mi=RAMF,ADD,DA
        dsrc=ZERO b=R13 mi=RAMF,EXNOR,DZ
        a=R13 mi=NOP,OR,ZA vmem=LDPTR unit=A                            ; A's start - 1: inside, from an odd start
        seq=CJP cond=AODD next=fail
        vmem=RDA
        dsrc=VMEM a=R15 b=R15 mi=RAMF,ADD,DA
        seq=CJP next=idle host=JOBEND
        .mapjob $47 am

; -- $25 and $2A: a built-in operation's unit modes, as the front end sets them (ooap issue 46): with COMPLEX, each
; unit's group of 2, and $25's D indexed (VSCATTER's), placed by B's element; $2A's D runs its own rows (VCOMPRESS's)
umx:    vmem=RDA+
        dsrc=VMEM b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR
        vmem=RDB+
        dsrc=VMEM b=R14 mi=RAMF,OR,DZ ei=RAMF,OR,DZ
        a=R14 mi=NOP,OR,ZA vmem=LDPTR unit=D                            ; D at its row's start + B x stride x w
        a=R13 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD+
        a=R13 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD                        ; and the group's second element
        host=ENDEL
        seq=CJP cond=CZERO next=uend
        seq=CJP next=umx
umc:    vmem=RDA+
        dsrc=VMEM b=R13 mi=RAMF,OR,DZ ei=RAMF,OR,DZ sgn=XBAR
        a=R13 mi=NOP,OR,ZA ei=NOP,OR,ZA vmem=WRD+
        host=ENDEL
        seq=CJP cond=CZERO next=uend
        seq=CJP next=umc
uend:   seq=CJP next=idle host=JOBEND
        .mapjob $25 umx
        .mapjob $2A umc

; -- $48 BRK: the card halts before the word runs ---------------------------------------------------------------------
brk:    dsrc=IMM imm=$77 b=R13 mi=RAMF,OR,DZ
        brk dsrc=IMM imm=$66 b=R13 mi=RAMF,OR,DZ
        seq=CJP next=idle host=JOBEND
        .mapjob $48 brk
"""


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
        fmt=4, widths=0, modes=0, rows=0, apitch=0, bpitch=0, dpitch=0, reserved=0):
    """JOB's 44 bytes (contracts/host.md, "JOB"): each operand its handle, first element, stride and pitch."""
    out = struct.pack("<BBBBHHBBH", op, flags, widths, fmt, count, rows, scalar, modes, param)
    for h, off, stride, pitch in ((a, aoff, stra, apitch), (b, boff, strb, bpitch), (d, doff, strd, dpitch)):
        out += struct.pack("<H", h) + (off & 0xFFFFFF).to_bytes(3, "little") + struct.pack("<h", stride) \
            + (pitch & 0xFFFFFF).to_bytes(3, "little")
    return out + struct.pack("<H", reserved)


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


# cover's values: A's element k in format k (16 slots), B's MBF64 values, D zero, so that every store lands on zeros
COVER_A = [mbf40(0, 0x81, 0x40000000) + bytes(3), struct.pack("<I", 0xC2F6E979) + bytes(4), bytes([0x80]) + bytes(7),
           struct.pack("<h", -12345) + bytes(6), struct.pack("<i", 123456789) + bytes(4),
           struct.pack("<i", -0x18000) + bytes(4), bytes([0x56, 0x34, 0x92, 0x90]) + bytes(4),
           bytes([0xFF] * 6 + [0x7F, 0x81]), struct.pack("<ii", 7, -99), bytes(range(0x90, 0x98)), b"OO-AP 1!",
           *[bytes([0x11 * k] * 8) for k in range(11, 16)]]
COVER_B = [bytes([1, 2, 3, 4, 5, 6, 0x40, 0x83]), bytes([9, 8, 7, 6, 5, 4, 0xC0, 0x7E]),
           bytes([0, 0, 0, 0, 0, 0, 0x10, 0x90]), bytes(8)]


def cover_steps():
    s = ["boot cover.mc", "alloc 1 16", f"write 1 {b''.join(COVER_A).hex()}", "alloc 2 4",
         f"write 2 {b''.join(COVER_B).hex()}", "alloc 3 20"]
    for fmt in range(16):                                   # SC in every format, REGSEL's nibbles each 0-7
        s.append(f"cmd 00 {((fmt * 5 + 3) % 8) << 4 | (fmt * 3 + 1) % 8:02X} {fmt:02X} {COVER_A[fmt].hex()}")
    s.append(f"cmd 00 21 13 {COVER_A[4].hex()}")           # FMT 16 and up: 15, a reserved code
    s += [f"job {job(0x46, 2, a=1, b=2, d=3, scalar=3, flags=0x05, param=0x1221, fmt=4, rows=1).hex()}",
          "until-end"]
    # widths and modes by rows: A bytes from element 1 by 1, rows 3 apart; B two bytes, circular, from element 5 by
    # 3 in its 8, rows 1 apart; D four bytes, bit-reversed by 2 bits, rows 4 apart
    s += ["alloc 4 2", f"write 4 {bytes([0x81, 0x7F, 0x02, 0xFE, 0x40, 0xC0, 0x11, 0x99, 0x05]).hex()}",
          "alloc 5 2", f"write 5 {struct.pack('<8h', 1000, -2, 300, -4000, 5, 32767, -32768, 7).hex()}",
          "alloc 6 4"]
    am = job(0x47, 3, a=4, aoff=1, apitch=3, b=5, boff=5, strb=3, bpitch=1, d=6, dpitch=4, param=0x0200, rows=2,
             widths=0x1B, modes=0x24)
    s += [f"job {am.hex()}", "until-end"]
    # the unit modes: groups of 2 (COMPLEX), D indexed by B, one element outside; then D running its own rows
    s += ["alloc 7 12", f"write 7 {i32(range(100, 112)).hex()}",
          "alloc 8 12", f"write 8 {i32([0, 0, 2, 2, 1, 1, 0, 0, 9, 9, 1, 1]).hex()}", "alloc 9 12",
          f"job {job(0x25, 3, a=7, apitch=3, b=8, bpitch=3, d=9, dpitch=4, flags=0x04, rows=2).hex()}", "until-end",
          "alloc 10 12",
          f"job {job(0x2A, 3, a=7, apitch=4, b=8, d=10, dpitch=5, rows=2).hex()}", "until-end",
          f"job {job(0x48, 1).hex()}", "until-halt"]
    return s


RUNS = {"kernel": kernel_steps, "example": example_steps, "deep": deep_steps, "cover": cover_steps}


# -- running them under usim.py -------------------------------------------------------------------------------------

def job_start(usim, card, args):
    """The front end's hand-over (usim.py's own, as its ring_job does without the checks): each operand's first
    element, stride, handle bounds and pitch, and the units' modes a built-in operation sets."""
    from ref import jobs as J
    jj = J.Job.unpack(args)
    ptrs, bounds, pitches = card.job_units(jj)
    modes_of = usim.unit_modes(jj.op, jj.count, jj.flags, jj.param, jj.fmt, jj.widths, jj.modes, jj.rows,
                               [s for _, s in ptrs], pitches)
    units = " ".join("%d,%d,%d" % modes_of.get(o, (1, 0, False)) for o in "ABD")
    return jj, ptrs, bounds, pitches, units


def run(usim, mcfile, image, steps, folder):
    out = io.StringIO()
    card = usim.Card(image, out)
    for line in steps:
        word, *rest = line.split()
        if word == "job":
            jj, (a, b, d), bounds, pitches, units = job_start(usim, card, bytes.fromhex(rest[0]))
            line = f"{line} units {units}"
        out.write(f"# > {line}\n")
        if word == "overlay":
            card.store.overlay((folder / rest[0]).read_bytes())
        elif word == "boot":
            card.power_on((folder / rest[0]).read_bytes())
        elif word == "until-halt":
            card.run(lambda c: False, MAX_CYCLES)
            if not card.halted:
                raise SystemExit(f"ooap_traces.py: {line}: no halt")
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
            card.replies.clear()
            if not card.submit_job(jj.op, jj.count, a, b, d, jj.flags, jj.scalar, jj.param, jj.fmt, bounds,
                                   widths=jj.widths, modes=jj.modes, rows=jj.rows, pitches=pitches):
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


def make_cover(tree, folder, mcfile):
    """cover.mc, bank 0, with crom.py's constant ROM: refused unless that ROM is the vendored image's, byte for byte."""
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / "cover.uc"
        src.write_text(f'.include "{tree / "ucode" / "names.uc"}"\n' + COVER)
        r = subprocess.run([sys.executable, "-I", "-B", str(tree / "tools" / "uasm.py"), str(src), "-o",
                            str(folder / "cover.mc")], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"ooap_traces.py: uasm.py cover.uc: {r.stderr.strip()} (bank 0 needs ooap's mpmath)")
    rom = mcfile.parse_mc((folder / "cover.mc").read_bytes(), 0).crom
    if rom != mcfile.parse_mc((vendored() / "ap.mc").read_bytes(), 0).crom:
        raise SystemExit("ooap_traces.py: cover.mc's constant ROM isn't the vendored image's")


def make(tree, folder):
    sys.path.insert(0, str(tree))
    sys.path.insert(0, str(tree / "tools"))
    import mcfile  # noqa: E402
    import usim  # noqa: E402

    folder.mkdir(parents=True, exist_ok=True)
    calls = vendored() / "calls.sym"
    make_cover(tree, folder, mcfile)
    assemble(tree, tree / "ucode" / "examples" / "example.uc", calls, folder / "example.mc")
    with tempfile.TemporaryDirectory() as tmp:
        for name, text in (("deep", DEEP), ("scratch", SCRATCH), ("mid", MID), ("acc", ACC)):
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
