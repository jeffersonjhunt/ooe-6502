#!/usr/bin/env python3
"""The CPU clock written as a number where the one constant should be (the roadmap's phase 2, step 6).

    tools/clock_literals.py            fails, naming each line, on a clock literal in code outside ALLOWED
    tools/clock_literals.py --list     the lines it finds, allowed or not

The emulator's native clock is emulator/components/devices/include/oo1_clock.h's (clock::NATIVE_HZ, and from
it test_support.h's SIXTIETH and VIDEO_FRAME), and the ROM's and OODOS's is HZ in backplane/bios/backplane.inc.
Before step 6 each card had its own 7'159'090, and the suites their own 119'318 a frame and 7,159 a
millisecond, so a clock change would have to find them all. This finds a new one: the old clock's figures
and the new one's (7,159,090 and 8,181,818 Hz; a millisecond, 7,159 or 8,181; a 60th of a second, 119,318 or
136,363; the video card's frame, 119,437 or 136,499), in any spelling (7159090, 7'159'090, 7_159_090,
7,159,090), in the code of the files git tracks under emulator/, backplane/ and oodos/. Comments are prose
and not looked at (the books and the design record say what the clock was).

ALLOWED are the places the figure is meant: the constants themselves, a chip with its own clock that happens
to be the same (the ES5503's), and the suites that pin the constants (test_clock) or count a VIA timer's
reload, whose cycles are the program's and not the clock's.
"""

import argparse
import os
import re
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCOPE = ["emulator/", "backplane/", "oodos/"]
SKIP = ["emulator/test/host/fixtures/", "emulator/third_party/"]
CODE = {".h": "c", ".hpp": "c", ".cpp": "c", ".c": "c", ".ts": "c", ".mjs": "c", ".js": "c",
        ".py": "py", ".s": "asm", ".inc": "asm", ".cfg": "asm"}
ALLOWED = {
    "emulator/components/devices/include/oo1_clock.h": "the constant",
    "backplane/bios/backplane.inc": "HZ, the ROM's and OODOS's constant",
    "emulator/apps/web/ui/src/port/machine-port.ts": "the page's NATIVE_HZ, held to the core's nativeHz() (wasm-port.test.ts)",
    "oodos/sys/disk2.inc": "the Disk II write loop's table, a row for each clock it is counted for",
    "emulator/components/devices/include/es5503.h": "the ES5503's own clock (as on the IIgs), not the CPU's",
    "backplane/bios/splash/docsamples.py": "the ES5503's own clock, for the splash's samples",
    "emulator/test/host/test_clock.cpp": "the pins of the constants",
    "emulator/test/host/test_via.cpp": "a VIA timer's reload counted in cycles",
    "emulator/test/host/test_joyports.cpp": "a VIA timer's reload counted in cycles",
}
SEP = r"[',_]?"
FIGURES = [
    ("the clock in Hz", rf"7{SEP}159{SEP}090|8{SEP}181{SEP}818"),
    ("a millisecond in cycles", rf"7{SEP}159|8{SEP}181"),
    ("a 60th of a second in cycles", rf"119{SEP}318|136{SEP}36[34]"),
    ("a video frame in cycles", rf"119{SEP}43[67]|136{SEP}499"),
]
# A figure is a whole number, with or without C's suffixes (u, ull): no digit, separator or letter right before it or
# after it (a decimal point after it is allowed: 7159.09 is a millisecond too). The thousands comma counts only between digit groups,
# so "7,159" in an argument list (f(7, 159)) has a space and isn't one.
PATTERN = re.compile(r"(?<![\w'.])(?:%s)(?:[uU]?[lL]{0,2}|[lL]{0,2}[uU]?)(?![\w']|,\d)" % "|".join(f"(?:{p})" for _, p in FIGURES))


def strip(line, kind, state):
    """The code on a line, its comments removed; state carries a C block comment over lines."""
    if kind == "asm":
        out, quote = [], False
        for ch in line:
            if ch == '"':
                quote = not quote
            elif ch == ";" and not quote:
                break
            out.append(ch)
        return "".join(out)
    if kind == "py":
        out, quote = [], None
        for ch in line:
            if quote:
                if ch == quote:
                    quote = None
            elif ch in "\"'":
                quote = ch
            elif ch == "#":
                break
            out.append(ch)
        return "".join(out)
    out, i, quote = [], 0, None
    while i < len(line):
        if state["block"]:
            end = line.find("*/", i)
            if end < 0:
                return "".join(out)
            state["block"], i = False, end + 2
            continue
        ch = line[i]
        if quote:
            out.append(ch)
            if ch == "\\":
                out.append(line[i + 1 : i + 2])
                i += 1
            elif ch == quote:
                quote = None
        elif ch == '"' or (ch == "`"):
            quote = ch
            out.append(ch)
        elif line.startswith("//", i):
            break
        elif line.startswith("/*", i):
            state["block"], i = True, i + 2
            continue
        else:
            out.append(ch)
        i += 1
    return "".join(out)


def found():
    files = subprocess.run(["git", "-c", "safe.directory=*", "-C", REPO, "ls-files", "--", *SCOPE],
                           check=True, capture_output=True, text=True).stdout.split("\n")
    for path in files:
        kind = CODE.get(os.path.splitext(path)[1])
        if not path or not kind or any(path.startswith(s) for s in SKIP):
            continue
        full = os.path.join(REPO, path)
        if os.path.islink(full) or not os.path.isfile(full):
            continue
        state = {"block": False}
        with open(full, encoding="utf-8", errors="replace") as f:
            for n, line in enumerate(f, 1):
                code = strip(line.rstrip("\n"), kind, state)
                for m in PATTERN.finditer(code):
                    yield path, n, m.group(0), line.strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="every line found, allowed or not")
    args = ap.parse_args()
    bad = 0
    for path, n, figure, line in found():
        why = ALLOWED.get(path)
        if why and not args.list:
            continue
        if not why:
            bad += 1
        print(f"{path}:{n}: {figure}{' (allowed: ' + why + ')' if why else ''}: {line}")
    if args.list:
        return 0
    if bad:
        print(f"clock_literals: {bad} clock figure(s) written as numbers; derive them from oo1_clock.h "
              "(clock::NATIVE_HZ, SIXTIETH, VIDEO_FRAME) or backplane.inc's HZ", file=sys.stderr)
        return 1
    print("clock_literals: no clock figure outside the constants")
    return 0


if __name__ == "__main__":
    sys.exit(main())
