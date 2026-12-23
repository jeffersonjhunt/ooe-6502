#!/usr/bin/env python3
"""The Eater machine in the real app, in a pseudo-terminal.

  test_app_eater.py <emulator binary> <machines dir> <test rom dir>

What only the app can show: the host terminal driving our test monitor
(roms/sermon.rom) over the 6551 (keys in as bytes, CR out as a new line),
and roms/kbd.rom typing through the PS/2 keyboard onto the LCD, which the
terminal draws as a box. A machine
with nothing to talk through is refused before the terminal goes raw.

The pty helpers are test_app_tty.py's, loaded by path (python -I does not
put this directory on sys.path).
"""

import importlib.util
import os
import sys
import tempfile
import termios

LFLAG = 3

sys.dont_write_bytecode = True  # no __pycache__ in the source tree
spec = importlib.util.spec_from_file_location("tty", os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                                  "test_app_tty.py"))
tty = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tty)


def session(binary, args, cwd, steps):
    """Run, then for each (bytes to send, bytes to wait for): send and wait. Ctrl-C at the end.

    The bytes go in one write: the app queues keys until the machine takes them (test_app_tty's pipe and backlog
    checks), so none is lost to a program that reads slower than they come."""
    proc, master, slave = tty.start(binary, args, cwd)
    before = termios.tcgetattr(slave)
    seen = []
    for send, want in steps:
        if send:
            os.write(master, send)
        seen.append(tty.read_until(master, want, 10))
    os.write(master, b"\x03")
    rc = tty.finish(proc)
    after = termios.tcgetattr(slave)
    os.close(slave)
    tty.drain(master)
    os.close(master)
    lost = [f for f in ("ICANON", "ECHO")
            if (before[LFLAG] & getattr(termios, f)) and not (after[LFLAG] & getattr(termios, f))]
    return rc, lost, seen


def listening(rom):
    """kbd.rom's main loop, where it waits for keys: right after it enables CA1's interrupt and CLI (STA VIA_IER;
    CLI), found in the ROM's bytes (it has no labels). The ROM is the top 32 KB, $8000-$FFFF."""
    with open(rom, "rb") as f:
        code = f.read()
    at = code.find(bytes([0x8D, 0x0E, 0x60, 0x58]))  # STA $600E; CLI
    return 0x8000 + at + 4 if at >= 0 else None


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    binary, machines, roms = sys.argv[1:]
    monitor, keyboard = os.path.join(roms, "sermon.rom"), os.path.join(roms, "kbd.rom")
    if not os.path.exists(monitor) or not os.path.exists(keyboard):
        print(f"FAIL: {monitor} or {keyboard} is not there (they are committed: test/host/roms)")
        return 1
    eater = os.path.join(machines, "eater.machine")

    failures = []
    with tempfile.TemporaryDirectory() as cwd:
        rc, lost, seen = session(binary, ["--machine", eater, monitor], cwd,
                                 [(b"", b"#"), (b"M FF00\r", b"FF00=D8")])
        if b"#" not in seen[0]:
            failures.append(f"monitor: no prompt (got {seen[0][-200:]!r})")
        if b"FF00=D8" not in seen[1]:
            failures.append(f"monitor: no examine output (got {seen[1][-300:]!r})")
        if b"\n" not in seen[1].split(b"FF00=")[0]:  # (the pty itself turns \n into \r\n)
            failures.append(f"monitor: echoed CR not shown as a new line (got {seen[1][-300:]!r})")
        if rc != 0 or lost:
            failures.append(f"monitor: rc={rc} lost={lost}")

        # The keyboard is the program's once it enables CA1's interrupt, after
        # setting up the LCD: a key before that isn't offered. So the program
        # is stopped at its main loop first (a breakpoint there), then let go,
        # and typed to.
        ready = listening(keyboard)
        if ready is None:
            failures.append("keyboard: kbd.rom's main loop not found (STA VIA_IER; CLI)")
        else:
            rc, lost, seen = session(binary, ["--machine", eater, "--break", f"{ready:04X}", keyboard], cwd,
                                     [(b"", b"halted (break)"), (b"d all\nr\n", b"running"), (b"hi", b"|hi    ")])
            if b"|hi              |" not in seen[2]:
                failures.append(f"keyboard: LCD box does not show 'hi' (got {seen[2][-400:]!r})")
            if rc != 0 or lost:
                failures.append(f"keyboard: rc={rc} lost={lost}")

        bare = os.path.join(cwd, "bare.machine")
        with open(bare, "w") as f:
            f.write("ram 0000-7FFF\n")
        proc, master, slave = tty.start(binary, ["--machine", bare], cwd)
        rc = tty.finish(proc, timeout=5)
        os.close(slave)
        out = tty.drain(master).decode(errors="replace")
        os.close(master)
        if rc in (None, 0) or "no 'terminal'" not in out:
            failures.append(f"bare machine: rc={rc}, got {out[-300:]!r}")

    for f in failures:
        print(f"FAIL {f}")
    print(f"{'NOT OK' if failures else 'ok'}: {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
