#!/usr/bin/env python3
"""The lane unit's vectors test_ooap_lanes holds the emulator's lane unit (components/devices/ooap_lanes.cpp) to:
each case run by ooap's own reference, ref.lanes, from an ooap checkout at the pinned release (ooap/ooap.pin).

    python3 -m venv /tmp/ooap-venv && /tmp/ooap-venv/bin/pip install -r ../ooap/tools/requirements.txt
    OOAP_TREE=../ooap /tmp/ooap-venv/bin/python3 -I tools/ooap_lanes.py           # write test/host/ooap_lanes/
    OOAP_TREE=../ooap /tmp/ooap-venv/bin/python3 -I tools/ooap_lanes.py --check   # the committed file is ref's

The cases are every operation ref.lanes runs (the L operations of contracts/host.md's "Job operations"), at each
lane width and FIXED, with and without SAT and UNSIGNED, over slots whose lanes are drawn from a fixed-seed
generator and each lane width's edges (0, 1, -1, the smallest and the largest), and the reductions over 1 to 4
slots. The seed is fixed, so the file is the same at every run. A line a case, its numbers in hex:

    run OP WIDTH FLAGS PARAM FIXED INDEX A B R0 R1 = SLOT FLAGS FIRST
    reduce OP WIDTH FLAGS PARAM FIXED N A0..AN-1 B0..BN-1 = VALUE ELEMENT FLAGS

FIRST and ELEMENT are -1 for none; VRAND's FLAGS is its state, as ref.lanes returns it. R0 and R1 are the integers
the operation reads from R[s] on, signed.
"""

import argparse
import os
import pathlib
import random
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
OUT = REPO / "test" / "host" / "ooap_lanes" / "lanes.txt"
SEED = 0x0A0700

SAT, UNSIGNED, ACC = 0x08, 0x10, 0x02


def tree():
    t = os.environ.get("OOAP_TREE")
    if not t:
        sys.exit("ooap_lanes.py: OOAP_TREE names an ooap checkout at the pin")
    sys.path.insert(0, str(pathlib.Path(t).resolve()))
    from ref import exact, jobs, lanes  # noqa: E402 (the checkout's, at the pin)
    return exact, jobs, lanes


def lane_values(rng, w, uns):
    lo, hi = (0, (1 << w) - 1) if uns else (-(1 << (w - 1)), (1 << (w - 1)) - 1)
    edges = [0, 1, lo, hi, hi - 1, lo + 1] + ([] if uns else [-1])
    return lambda: rng.choice(edges) if rng.random() < 0.3 else rng.randint(lo, hi)


def slot(rng, w, uns, small=False):
    pick = lane_values(rng, w, uns)
    v = 0
    for i in range(64 // w):
        n = rng.randint(0, w + 2) if small else pick()  # a shift's amount: across the lane's width and past it
        v |= (n & ((1 << w) - 1)) << (w * i)
    return v


def cases(X, J, L):
    rng = random.Random(SEED)
    out = []
    elementwise = [J.VCOPY, J.VFILL, J.VADD, J.VSUB, J.VNEG, J.VABS, J.VMIN2, J.VMAX2, J.VAVG, J.VCMP, J.VSEL,
                   J.VSHL, J.VSAR, J.VSHR, J.VAND, J.VOR, J.VXOR, J.VMUL, J.VSCALE, J.SAXPY, J.VLERP, J.VCLAMP,
                   J.VRAMP, J.VRAND]
    shapes = [(8, False), (16, False), (32, False), (32, True)]
    for op in elementwise:
        for w, fixed in shapes:
            for flags in (0, SAT, UNSIGNED, SAT | UNSIGNED, ACC, ACC | SAT):
                if fixed and flags & UNSIGNED:
                    continue  # FIXED is signed: E_BADJOB
                if flags & ACC and op != J.SAXPY:
                    continue
                uns = bool(flags & UNSIGNED)
                for _ in range(3):
                    params = [0]
                    if op == J.VCMP:
                        params = [0, 1, 2, 3, 4]
                    elif op in (J.VMUL, J.VSCALE, J.SAXPY, J.VLERP) and not fixed:
                        params = [0, rng.randint(1, 31), 0x20 | rng.randint(1, 31)]
                    elif op in J.SHIFTS:
                        params = [rng.randint(0, w + 2)]
                    for param in params:
                        a = slot(rng, w, uns)
                        by_b = op in J.SHIFTS and rng.random() < 0.5
                        b = slot(rng, w, uns, small=op in J.SHIFTS) if op not in J.SHIFTS or by_b else 0
                        if by_b:
                            param = 0  # a shift by B takes no PARAM
                        pick = lane_values(rng, w, uns)
                        r0, r1 = pick(), pick()
                        if op == J.VCLAMP and r0 > r1:
                            r0, r1 = r1, r0
                        if op == J.VRAND:
                            r0, r1 = rng.choice([0, 1, rng.randint(0, 0xFFFFFFFF)]), 0
                        index = rng.randint(0, 1000) if op == J.VRAMP else 0
                        if by_b and b:  # ref.lanes takes a shift by B's lanes lane by lane
                            fmt = X.FIXED if fixed else {8: X.INT8, 16: X.INT16, 32: X.INT32}[w]
                            res = L.run_elements(op, w, a, b, flags, param, (r0, r1), fmt, index)
                        else:
                            res = L.run(op, w, a, b, flags, param, (r0, r1), fixed, index)
                        s, f, first = res
                        out.append("run %02x %d %02x %04x %d %x %016x %016x %x %x = %016x %x %d" % (
                            op, w, flags, param, int(fixed), index, a, b, r0 & ((1 << 64) - 1),
                            r1 & ((1 << 64) - 1), s, f, -1 if first is None else first))
    for op in (J.VSUM, J.VDOT, J.VMAX, J.VMIN):
        for w, fixed in shapes:
            for flags in (0, SAT, UNSIGNED, SAT | UNSIGNED):
                if fixed and flags & UNSIGNED:
                    continue
                uns = bool(flags & UNSIGNED)
                for _ in range(8):
                    n = rng.randint(1, 4)
                    a = [slot(rng, w, uns) for _ in range(n)]
                    b = [slot(rng, w, uns) for _ in range(n)] if op == J.VDOT else []
                    param = rng.choice([0, rng.randint(1, 31), 0x20 | rng.randint(1, 31)]) \
                        if op == J.VDOT and not fixed else 0
                    v, e, f = L.reduce(op, w, a, flags, param, fixed, b)
                    out.append("reduce %02x %d %02x %04x %d %d %s %s = %x %d %x" % (
                        op, w, flags, param, int(fixed), n, " ".join("%016x" % s for s in a),
                        " ".join("%016x" % s for s in b) if b else "-", v & ((1 << 64) - 1),
                        -1 if e is None else e, f))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true", help="compare with the committed file, write nothing")
    args = ap.parse_args()
    X, J, L = tree()
    text = "# ooap's ref.lanes at the pin (ooap/ooap.pin), made by tools/ooap_lanes.py: don't edit it\n" + \
        "\n".join(cases(X, J, L)) + "\n"
    if args.check:
        same = OUT.exists() and OUT.read_text() == text
        print("ooap_lanes: %s" % ("the committed vectors are ref.lanes'" if same else "the vectors differ"))
        return 0 if same else 1
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(text)
    print("ooap_lanes: %d cases in %s" % (text.count("\n") - 1, OUT.relative_to(REPO)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
