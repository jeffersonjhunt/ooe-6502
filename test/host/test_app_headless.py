#!/usr/bin/env python3
"""The app run headless, by a program: its stdin and stdout pipes, no terminal.

  test_app_headless.py <emulator binary> <oo-2.machine> <a1mon.rom>

The OO-2 is the kit's machine (the latest kit) with no SD card: its BIOS boots to its monitor, which prints on COM1
and draws the same text on the screen's text layer, and answers COM1 and the USB keyboard alike. The 6502's run
loop is the Apple-1's with our test monitor (roms/a1mon.rom), whose banner is "OOE TEST ROM".

What only the app can show (headless.h, the README's "Running headless"):
  - --until ends the run when COM1 prints its text (status 0), on either CPU; --exit-on when it prints one that
    means failure (status 3); escapes in the text; whichever comes first wins.
  - --cycles and --timeout end a run: status 254 with an --until unmet, 0 without one.
  - --end-on-eof ends a run once stdin has ended; without it, the end of stdin doesn't end the run.
  - --screen writes the OO-2's frame as a 640 x 480 PPM; --screen-text its text layer, characters and cells.
  - --ooap fits the kit's OO-AP (its `ooap` line); without it module 5 is empty.
  - The debugger's commands, from one script on stdin: until (its text's spaces kept) and wait stop again with
    the script's next lines kept for the prompt; type and key reach the program as USB keys; mouse sets the
    USB card's buttons; text shows the screen's text; screen writes the frame.
  - Bad values are usage errors (status 2) before anything runs.
"""

import os
import re
import subprocess
import sys
import tempfile

MONITOR = "monitor: ? for its commands\\r\\n*"  # the BIOS's prompt, as TEXT with escapes
BANNER = re.compile(rb"OO-2 BIOS \d+\.\d+")  # the kit's, whichever it is


def run(binary, args, cwd, stdin=b"", timeout=60):
    """One run to its end: status (None if it never ended: `timeout` seconds bound that failure), stdout, stderr."""
    try:
        p = subprocess.run([binary] + args, cwd=cwd, input=stdin, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout)
    except subprocess.TimeoutExpired as e:
        return None, e.stdout or b"", e.stderr or b""
    return p.returncode, p.stdout, p.stderr


def check(failures, name, cond, detail=""):
    if not cond:
        failures.append(f"{name}: {detail}"[:1500])


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    binary, oo2, a1mon = sys.argv[1:]
    failures = []
    with tempfile.TemporaryDirectory() as cwd:
        m = ["--machine", oo2, "--clock", "0"]

        # --until: met, on the 65816 and the 6502
        rc, out, err = run(binary, m + ["--until", MONITOR], cwd)
        check(failures, "--until on the OO-2", rc == 0 and out.endswith(b"monitor: ? for its commands\r\n*"),
              f"rc={rc} out={out[-300:]!r} err={err!r}")
        rc, out, err = run(binary, ["--clock", "0", "--until", "TEST ROM", a1mon], cwd)
        check(failures, "--until on the 6502", rc == 0 and b"OOE TEST ROM" in out, f"rc={rc} out={out!r}")

        # --exit-on: the failure text first, then the --until's first
        rc, out, err = run(binary, m + ["--until", MONITOR, "--exit-on", "SD: no card"], cwd)
        check(failures, "--exit-on", rc == 3 and b"monitor:" not in out, f"rc={rc} out={out[-300:]!r}")
        rc, out, err = run(binary, m + ["--until", "SD: no card", "--exit-on", MONITOR], cwd)
        check(failures, "--until before --exit-on", rc == 0, f"rc={rc} out={out[-300:]!r}")

        # the limits
        rc, out, err = run(binary, m + ["--until", "never printed", "--cycles", "100000"], cwd)
        check(failures, "--cycles with --until unmet", rc == 254, f"rc={rc}")
        rc, out, err = run(binary, m + ["--cycles", "100000"], cwd)
        check(failures, "--cycles alone", rc == 0, f"rc={rc}")
        # Nothing else ends this run (stdin's end doesn't, without --end-on-eof): status 254 is --timeout's doing. How
        # long it ran isn't checked: that is the wall clock's, which no test reads (the owner, 2026-12-18).
        rc, out, err = run(binary, m + ["--until", "never printed", "--timeout", "1"], cwd)
        check(failures, "--timeout with --until unmet", rc == 254, f"rc={rc}")

        # end of input: stdin is empty from the start in every run here, so above, without --end-on-eof, the
        # timeout ended it
        rc, out, err = run(binary, m + ["--end-on-eof"], cwd)  # no other end: one that never came is run()'s None
        check(failures, "--end-on-eof", rc == 0, f"rc={rc}")
        rc, out, err = run(binary, m + ["--until", "never printed", "--end-on-eof"], cwd)
        check(failures, "--end-on-eof with --until unmet", rc == 254, f"rc={rc}")

        # the screen, on the way out
        ppm, txt = os.path.join(cwd, "s.ppm"), os.path.join(cwd, "s.txt")
        rc, out, err = run(binary, m + ["--until", MONITOR, "--screen", ppm, "--screen-text", txt], cwd)
        check(failures, "--screen: rc", rc == 0, f"rc={rc} err={err!r}")
        with open(ppm, "rb") as f:
            head = f.read(15)
            check(failures, "--screen: a 640 x 480 PPM", head == b"P6\n640 480\n255\n" and
                  len(head) + len(f.read()) == 15 + 640 * 480 * 3, f"{head!r}")
        with open(txt, "rb") as f:
            lines = f.read().split(b"\n")
        check(failures, "--screen-text: the heading", lines[0] == b"text layer 0, 80 x 30", f"{lines[0]!r}")
        check(failures, "--screen-text: 30 rows of 80 characters, the banner first",
              all(len(r) == 80 for r in lines[1:31]) and BANNER.match(lines[1]) and
              any(r.startswith(b"monitor: ? for its commands") for r in lines[1:31]), f"{lines[1:31]!r}")
        cells = lines[32:62]
        check(failures, "--screen-text: 30 rows of 80 cells, CCAA", len(cells) == 30 and
              all(re.fullmatch(rb"[0-9A-F]{4}( [0-9A-F]{4}){79}", r) for r in cells) and
              cells[0][:2] == b"%02X" % ord("O"), f"{lines[31:33]!r}")  # the banner's first character
        a1 = os.path.join(cwd, "a1.txt")
        rc, out, err = run(binary, ["--clock", "0", "--cycles", "1000", "--screen-text", a1, a1mon], cwd)
        check(failures, "--screen-text without the OO-2's video card", rc == 1 and b"no OO-2 video card" in err,
              f"rc={rc} err={err!r}")

        # The debugger, from one script: each stop keeps the script's next lines for the prompt.
        frame = os.path.join(cwd, "d.ppm")
        script = "\n".join([
            "until module  ID  card",           # two spaces each: the text as typed
            "until " + MONITOR,
            "type 1000.1001\\r",                # the USB keyboard: the monitor answers it
            "until 001000:",
            "f F8B011 1",                       # MBTN (the CPU's view): no button
            "mouse down 1",
            "wait 50",
            "f F8B011 1",                       # the left button
            "mouse up",
            "wait 50",
            "f F8B011 1",
            "key shift+a bogus",                # refused whole: nothing queued
            "key $04 ctrl+shift+tab",
            "text",
            "screen " + frame,
            "q",
        ]) + "\n"
        rc, out, err = run(binary, m + ["--halt"], cwd, stdin=script.encode())
        text = out.decode("latin-1")
        check(failures, "script: until with spaces", "halted (until)" in text and
              text.index("module  ID  card") < text.index("halted (until)"), text[:600])
        check(failures, "script: typed on the USB keyboard, answered", "*1000.1001" in text.replace("\r\n", "") or
              "1000.1001\r\n001000:" in text, text[-3000:])
        mbtn = re.findall(r"F8:B011  ([0-9A-F]{2})", text)
        check(failures, "script: the mouse's button down, then up", mbtn == ["00", "01", "00"], f"{mbtn} {text[-2500:]}")
        check(failures, "script: wait stops again", text.count("halted (wait)") == 2, text[-2500:])
        check(failures, "script: a bad key refused", "no key 'bogus'" in text, text[-2500:])
        check(failures, "script: key queued", "8 key change(s) queued" in text and text.count("key change(s)") == 1,
              text[-2500:])
        check(failures, "script: text shows the screen", "text layer 0, 80 x 30" in text and
              "*1000.1001" in text and "cells," not in text, text[-2500:])
        check(failures, "script: screen", os.path.getsize(frame) == 15 + 640 * 480 * 3 if os.path.exists(frame)
              else False, text[-500:])
        check(failures, "script: q", rc == 0, f"rc={rc} err={err!r}")

        # --ooap: the OO-AP switch. The kit's `ooap` line is fitted only with it (off by default): the ID byte's
        # place, $F8507F, read by the debugger's f
        ids = {}
        for flag in ([], ["--ooap"]):
            rc, out, err = run(binary, m + flag + ["--halt"], cwd, stdin=("until " + MONITOR + "\nf F8507F 1\nq\n").encode())
            ids[" ".join(flag)] = re.findall(r"F8:507F  ([0-9A-F]{2})", out.decode("latin-1"))
            check(failures, f"--ooap {flag}: q", rc == 0, f"rc={rc} err={err!r}")
        check(failures, "--ooap: the card at module 5 only when switched on",
              ids["--ooap"] == ["51"] and len(ids[""]) == 1 and ids[""] != ["51"], f"{ids}")

        # usage errors: status 2, before anything runs
        for args in (["--cycles", "0"], ["--cycles", "x"], ["--timeout", "0"], ["--until", "\\q"],
                     ["--until", "x\\"], ["--exit-on", "\\x4"], ["--screen-text"], ["--until", ""]):
            rc, out, err = run(binary, m + args, cwd)
            check(failures, f"usage {args}", rc == 2 and b"usage:" in err, f"rc={rc} err={err!r}")
        rc, out, err = run(binary, m + ["--exit-on", "-ERR", "--cycles", "1000"], cwd)
        check(failures, "a text may start with '-'", rc == 0, f"rc={rc} err={err!r}")

    for f in failures:
        print(f"FAIL {f}")
    print(f"{'NOT OK' if failures else 'ok'}: {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
