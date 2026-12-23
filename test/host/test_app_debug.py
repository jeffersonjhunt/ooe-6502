#!/usr/bin/env python3
"""The Phase 5 bring-up tools in the real app, in a pseudo-terminal.

  test_app_debug.py <emulator binary> <a1mon.rom> <a1mon.lbl> <trace_diff.py> <machines dir>

The ROM is our test monitor on the Apple-1 (roms/mon.s, built as
roms/a1mon.rom, its ld65 labels in a1mon.lbl): reset at $FF00 (RESET: CLD;
LDX #$FF; TXS), a '#' prompt, every key echoed through PUTCH.

What only the app can show: Ctrl-] stops a running machine into the
debugger and `r` resumes it; --halt, --break and --symbols work from the
command line; Ctrl-C at the debugger's prompt (a blocked read, not the raw
keyboard) still quits and restores the terminal; --load puts HEX and raw
images on the bus, ROM included; STP stops into the debugger; so does a
Console card's HALT set by the program, and `r` releases it; --trace
writes a well-formed trace that tools/trace_diff.py agrees with, and
disagrees with once a byte is changed; --screen saves the video card's
frame as a PPM, and fails on a machine without one; `vram` shows and
writes the card's memory, which the aperture shows too; leaving Apple II mode
by a hard reset paces at --clock again; the flash's busy times are
counted at --clock. That check covers only the clock the app gives the
flash at start: the one clock change the app has is Apple II mode's, and
there the CPU's addresses reach the IIe image's copy in RAM, not the flash,
so no flash command can be timed at 1.02 MHz, and leaving the mode puts
--clock back, the start's clock again. The app sets the clock at start
and in on_clock_change by one call, the bus's set_cpu_rate (the CPU's
clock domain); that a change moves every flash's cycles is test_machine's
set_cpu_rate_moves_every_flash_s_cycles.
The OO-2's 65816 under its debugger: --halt, --break at a 24-bit address,
its status and fetch. Bad --load and --break arguments,
an option missing its value or given twice, stop the app before the
terminal goes raw.

The pty helpers are test_app_tty.py's, loaded by path (python -I does not
put this directory on sys.path).
"""

import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import termios

SKIP = 77
LFLAG = 3

sys.dont_write_bytecode = True  # no __pycache__ in the source tree
spec = importlib.util.spec_from_file_location("tty", os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                                  "test_app_tty.py"))
tty = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tty)

PROMPT = b"debug> "
MONITOR = b"#"  # the test monitor's prompt
RESET_BYTES = b"FF00  D8 A2 FF 9A"  # a fetch of the reset entry: CLD; LDX #$FF; TXS


def labels(path):
    """An ld65 -Ln file's labels: name -> address."""
    found = {}
    with open(path) as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3 and parts[0] == "al":
                found[parts[2].lstrip(".")] = int(parts[1], 16)
    return found


class Session:
    """One emulator run; send() returns everything printed up to `until` (or all there is, at the timeout). What came
    after it in the same read is kept for the next expect(), so a prompt already printed isn't waited for again."""

    def __init__(self, binary, args, cwd):
        self.proc, self.master, self.slave = tty.start(binary, args, cwd)
        self.before = termios.tcgetattr(self.slave)
        self.log = b""
        self.pending = b""

    def expect(self, needle, timeout=10):
        if needle not in self.pending:
            self.pending += tty.read_until(self.master, needle, timeout)
        at = self.pending.find(needle)
        end = len(self.pending) if at < 0 else at + len(needle)
        out, self.pending = self.pending[:end], self.pending[end:]
        self.log += out
        return out

    def send(self, data, until=PROMPT, timeout=10):
        os.write(self.master, data)
        return self.expect(until, timeout)

    def close(self):
        rc = tty.finish(self.proc)
        after = termios.tcgetattr(self.slave)
        os.close(self.slave)
        self.log += self.pending + tty.drain(self.master)
        self.pending = b""
        os.close(self.master)
        lost = [f for f in ("ICANON", "ECHO")
                if (self.before[LFLAG] & getattr(termios, f)) and not (after[LFLAG] & getattr(termios, f))]
        return rc, lost


def check(failures, name, cond, detail=""):
    if not cond:
        failures.append(f"{name}{': ' + detail if detail else ''}")


def text(b):
    return b.decode(errors="replace")[-600:]


def write_hex(path, records):
    """records: [(addr, bytes)] -> an Intel HEX file with an EOF record."""
    with open(path, "w") as f:
        for addr, data in records:
            rec = bytes([len(data), addr >> 8, addr & 0xFF, 0]) + bytes(data)
            f.write(":" + rec.hex().upper() + f"{(-sum(rec)) & 0xFF:02X}\n")
        f.write(":00000001FF\n")


def main():
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    binary, rom, lbl, trace_diff, machines = sys.argv[1:]
    if not os.path.exists(rom) or not os.path.exists(lbl):
        print(f"FAIL: {rom} or {lbl} is not there (they are committed: test/host/roms)")
        return 1
    syms = labels(lbl)
    putch, readline = syms.get("PUTCH"), syms.get("READLINE")
    if putch is None or readline is None:
        print(f"FAIL: {lbl} has no PUTCH or READLINE")
        return 1

    failures = []
    with tempfile.TemporaryDirectory() as cwd:
        # Ctrl-] stops the running monitor; fetch looks at the ROM; r resumes it.
        s = Session(binary, [rom], cwd)
        check(failures, "ctrl-]: no monitor prompt", MONITOR in s.expect(MONITOR))
        out = s.send(b"\x1d")
        check(failures, "ctrl-]: not halted", b"halted (Ctrl-])" in out and PROMPT in out, text(out))
        out = s.send(b"f FF00 4\n")
        check(failures, "fetch: the reset entry's first bytes", RESET_BYTES in out, text(out))
        out = s.send(b"r\n", until=b"running")
        check(failures, "run: not resumed", b"running" in out, text(out))
        out = s.send(b"A", until=b"A")  # the monitor echoes the key: the machine is running again
        check(failures, "run: machine not running after r", b"A" in out, text(out))
        os.write(s.master, b"\x03")
        rc, lost = s.close()
        check(failures, "ctrl-] session: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")

        # --halt + --symbols + --break by label; labels in the listing; q quits.
        s = Session(binary, ["--symbols", lbl, "--break", "PUTCH", "--halt", rom], cwd)
        out = s.expect(PROMPT)
        check(failures, "--halt: not at the prompt at reset",
              b"halted (--halt)" in out and b"FF00  D8        RESET: cld" in out, text(out))
        out = s.send(b"r\n")
        check(failures, "--break PUTCH: not hit", b"halted (break)" in out and b"PC=%04X" % putch in out
              and b"PUTCH: bit $D012" in out, text(out))
        out = s.send(b"l READLINE 2\n")
        check(failures, "list by label", b"%04X" % readline in out and b"READLINE:" in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "q: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")

        # Ctrl-C while blocked at the prompt (cooked mode: the tty sends SIGINT).
        s = Session(binary, ["--halt", rom], cwd)
        s.expect(PROMPT)
        os.write(s.master, b"\x03")
        rc, lost = s.close()
        check(failures, "ctrl-c at the prompt", rc == 0 and not lost, f"rc={rc} lost={lost} {text(s.log)}")

        # --load: HEX into RAM and over ROM, raw at an address; STP stops into
        # the debugger on the W65C02S machine.
        hexfile = os.path.join(cwd, "prog.hex")
        write_hex(hexfile, [(0x0300, [0xA9, 0x42, 0xDB]),  # LDA #$42; STP
                            (0xFFF0, [0x5A])])             # over ROM: --load is not a CPU store
        raw = os.path.join(cwd, "data.bin")
        with open(raw, "wb") as f:
            f.write(bytes([0x11, 0x22, 0x33]))
        machine = os.path.join(machines, "apple1-65c02.machine")
        s = Session(binary, ["--machine", machine, "--load", hexfile, "--load", raw + "@0280", "--halt", rom], cwd)
        s.expect(PROMPT)
        out = s.send(b"f 0280 3\n")
        check(failures, "--load raw", b"0280  11 22 33" in out, text(out))
        out = s.send(b"f FFF0 1\n")
        check(failures, "--load hex over ROM", b"FFF0  5A" in out, text(out))
        out = s.send(b"x pc=0300\n")
        out = s.send(b"r\n")
        check(failures, "STP: did not halt", b"halted (STP)" in out and b"A=42" in out
              and b"(stopped: STP)" in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "stp session: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")

        # A Console card's HALT, set by the program, stops into the debugger
        # as "panel"; r releases the card, so the program runs on.
        panel = os.path.join(cwd, "panel.machine")
        with open(machine) as f, open(panel, "w") as out_f:
            out_f.write(f.read() + "\nconsole  C700-C77F  name=console\n")
        write_hex(hexfile, [(0x0300, [0xA9, 0x01, 0x8D, 0x06, 0xC7,  # LDA #$01; STA CTRL (HALT)
                                      0x4C, 0x05, 0x03])])         # JMP *
        s = Session(binary, ["--machine", panel, "--load", hexfile, "--halt", rom], cwd)
        s.expect(PROMPT)
        s.send(b"x pc=0300\n")
        out = s.send(b"r\n")
        check(failures, "panel: CTRL HALT did not stop", b"halted (panel)" in out and b"PC=0305" in out, text(out))
        out = s.send(b"r\n", until=b"running")
        out += s.send(b"\x1d")
        check(failures, "panel: r did not release the card",
              b"halted (Ctrl-])" in out and b"halted (panel)" not in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "panel session: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")

        # --screen: a program sets a border colour on a backplane machine's video
        # card; the PPM written on the way out is that colour.
        video = os.path.join(cwd, "video.machine")
        with open(video, "w") as f:
            f.write("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n"
                    "rom 00000-7FFFF space=flash module=4\nserial 300-37F space=io name=serial wait=1\n"
                    "video 480-4FF space=io name=video irq\n")
        write_hex(hexfile, [(0x0300, [0xA9, 0x06, 0x8D, 0xB8, 0xC4,   # LDA #6; STA PADDR: card $000006
                                      0xA9, 0x23, 0x8D, 0xBB, 0xC4,   # palette entry 3 = $123, by the port
                                      0xA9, 0x01, 0x8D, 0xBB, 0xC4,
                                      0xA9, 0x03, 0x8D, 0x81, 0xC4,   # BORDER 3
                                      0xA9, 0x01, 0x8D, 0x80, 0xC4,   # CTRL: display on
                                      0x4C, 0x19, 0x03])])           # JMP *
        screen = os.path.join(cwd, "screen.ppm")
        s = Session(binary, ["--machine", video, "--load", hexfile, "--screen", screen, "--halt", rom], cwd)
        s.expect(PROMPT)
        s.send(b"x pc=0300\n")
        s.send(b"b 0319\n")  # its JMP *: the border set
        s.send(b"r\n", until=b"halted (break)")
        s.expect(PROMPT)
        s.send(b"d all\n")
        s.send(b"wait 50\n", until=b"halted (wait)")  # 50 ms of the machine's time: frames drawn with it
        s.expect(PROMPT)
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "screen session: exit", rc == 0 and not lost, f"rc={rc} lost={lost} {text(s.log)}")
        ppm = open(screen, "rb").read() if os.path.exists(screen) else b""
        head = b"P6\n640 480\n255\n"
        check(failures, "screen: a 640x480 PPM", ppm.startswith(head) and len(ppm) == len(head) + 640 * 480 * 3,
              f"{len(ppm)} bytes")
        check(failures, "screen: the border colour", ppm[len(head):len(head) + 3] == bytes([0x11, 0x22, 0x33])
              and ppm[-3:] == bytes([0x11, 0x22, 0x33]), ppm[len(head):len(head) + 3].hex())
        s = Session(binary, ["--screen", screen, "--halt", rom], cwd)  # the Apple-1: no video card
        s.expect(PROMPT)
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "screen without a video card", rc == 1 and b"has no video card" in s.log and not lost,
              f"rc={rc} {text(s.log)}")

        # vram: the card's own memory at the prompt; the CPU sees the same bytes through the
        # aperture (W1 at $80000, slot 0).
        video2 = os.path.join(cwd, "video2.machine")
        with open(video2, "w") as f:
            f.write("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n"
                    "rom 00000-7FFFF space=flash module=4\nserial 300-37F space=io name=serial wait=1\n"
                    "video 480-4FF space=io name=video irq\naperture E00000-E0FFFF module=9\n")
        s = Session(binary, ["--machine", video2, "--halt", rom], cwd)
        s.expect(PROMPT)
        out = s.send(b"h\n")
        check(failures, "vram: in the help", b"vram ADDR [N]" in out, text(out))
        out = s.send(b"vram 10 = A5 5A\n")
        check(failures, "vram: write", b"000010  A5 5A" in out, text(out))
        s.send(b"st C681 20\n")  # W1: $4000 = $80000, the aperture
        out = s.send(b"f 4010 2\n")
        check(failures, "vram: the aperture shows it", b"4010  A5 5A" in out, text(out))
        out = s.send(b"vram 1FFFFF 2\n")
        check(failures, "vram: past the fitted memory", b"1FFFFF  00 FF" in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "vram session: exit", rc == 0 and not lost, f"rc={rc} lost={lost} {text(s.log)}")

        # Apple II mode paces at its own clock; a hard reset leaves it, and
        # pacing (and the cards) go back to --clock, not stay at 1.02 MHz.
        apple = os.path.join(cwd, "apple.machine")
        with open(apple, "w") as f:
            f.write("cpu w65c02s\nnorthbridge backplane\nram 00000-FFFFF module=0\n"
                    "rom 00000-7FFFF space=flash module=4\nserial 300-37F space=io name=serial wait=1\n")
        write_hex(hexfile, [(0x0300, [0xA9, 0x01, 0x8D, 0x85, 0xC6,   # LDA #$01; STA MODE: Apple II mode
                                      0x4C, 0x05, 0x03])])           # JMP *
        # What the loop paces by is in the log at each change ("clock N Hz"): read there, not timed.
        clocks = os.path.join(cwd, "apple.log")
        s = Session(binary, ["--machine", apple, "--clock", "10000", "--log", clocks, "--load", hexfile, "--halt", rom],
                    cwd)
        s.expect(PROMPT)
        s.send(b"x pc=0300\n")
        s.send(b"s 2\n")  # LDA, STA MODE: in Apple II mode, at 1.02 MHz
        s.send(b"reset\n")
        s.send(b"x pc=0305\n")
        s.send(b"r\n", until=b"running")
        s.send(b"\x1d")
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        paced = re.findall(r"clock (\d+) Hz", open(clocks).read() if os.path.exists(clocks) else "")
        check(failures, "apple mode left: paced at --clock again", paced[-2:] == ["1020484", "10000"],
              f"the clocks paced by: {paced} {text(s.log)}")
        check(failures, "apple session: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")

        # The flash's busy times are real time, counted at --clock: a sector
        # erase (18 ms) is about 18,000 cycles at 1 MHz, not the 128,864 it
        # would be at the 7.16 MHz a chip assumes until it is told the clock.
        # The clock given at start only (the docstring says why, and where a
        # change is checked).
        flash = os.path.join(cwd, "flash.machine")
        with open(flash, "w") as f:
            f.write("cpu w65c02s\nnorthbridge backplane\nram 00000-FFFFF module=0\n"
                    "flash 00000-7FFFF space=flash name=rom_a -\nserial 300-37F space=io name=serial wait=1\n")

        def to_w1(block, addr, value):  # W1 = ROM A's block, then value to addr through it
            return [0xA9, 0x80 | block, 0x8D, 0x81, 0xC6, 0xA9, value, 0x8D, addr & 0xFF, addr >> 8]

        def cycles(text):
            found = re.findall(rb"cycles=(\d+)", text)
            return int(found[-1]) if found else None

        erase = (to_w1(2, 0x6AAA, 0xAA) + to_w1(1, 0x5554, 0x55) + to_w1(2, 0x6AAA, 0x80) +  # the even chip:
                 to_w1(2, 0x6AAA, 0xAA) + to_w1(1, 0x5554, 0x55) + to_w1(3, 0x4000, 0x30))   # $C000's sector
        poll = [0xAD, 0x00, 0x40, 0xCD, 0x00, 0x40, 0xD0, 0xF8, 0xDB]  # LDA/CMP $4000 until they agree; STP
        write_hex(hexfile, [(0x0300, erase + poll)])
        s = Session(binary, ["--machine", flash, "--clock", "1000000", "--load", hexfile, "--halt", rom], cwd)
        s.expect(PROMPT)
        before = cycles(s.send(b"x pc=0300\n"))
        out = s.send(b"r\n", timeout=20)
        after = cycles(out)
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        ran = after - before if before is not None and after is not None else None
        check(failures, "flash: a sector erase at --clock's time", b"halted (STP)" in out and ran is not None
              and 18_000 <= ran < 20_000, f"{ran} cycles for a sector erase at --clock 1000000 {text(out)}")
        check(failures, "flash session: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")

        # --trace: header, reset sequence, one line per cycle; trace_diff agrees
        # with itself and finds a changed byte.
        trace = os.path.join(cwd, "run.trace")
        s = Session(binary, ["--trace", trace, "--halt", rom], cwd)
        s.expect(PROMPT)
        out = s.send(b"s 3\n")  # CLD LDX # TXS: 6 cycles after reset's 7
        out = s.send(b"t\n")
        check(failures, "trace command", b"trace on, 13 cycles written" in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "trace session: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")
        lines = open(trace).read().splitlines() if os.path.exists(trace) else []
        want_head = ["# ooe-bus-trace 1", "# cpu nmos6502", "1 00000 00 R -- -"]
        check(failures, "trace header", lines[:3] == want_head, f"{lines[:3]}")
        check(failures, "trace length", len(lines) == 2 + 13, f"{len(lines)} lines")
        check(failures, "trace: reset vector pull", "6 0FFFC 00 R -V -" in lines and "7 0FFFD FF R -V -" in lines,
              "\n".join(lines[:10]))
        check(failures, "trace: first fetch", "8 0FF00 D8 R S- -" in lines, "\n".join(lines[:10]))

        def diff(*args):
            r = subprocess.run([sys.executable, "-I", trace_diff, *args], capture_output=True, text=True)
            return r.returncode, r.stdout + r.stderr

        rc, out = diff(trace, trace)
        check(failures, "trace_diff: self", rc == 0 and "traces agree: 13 cycles" in out, out)
        changed = os.path.join(cwd, "changed.trace")
        with open(changed, "w") as f:
            f.write("\n".join(l.replace("8 0FF00 D8", "8 0FF00 EA") for l in lines) + "\n")
        rc, out = diff("--symbols", lbl, trace, changed)
        check(failures, "trace_diff: changed byte", rc == 1 and "data D8 vs EA" in out and "RESET" in out, out)

        # Ctrl-C during a long step ends the step, not the app.
        s = Session(binary, ["--halt", rom], cwd)
        s.expect(PROMPT)
        os.write(s.master, b"s 1000000000\n")
        check(failures, "ctrl-c in a step: the terminal raw again for the step", tty.wait_raw(s.slave))
        out = s.send(b"\x03")
        check(failures, "ctrl-c in a step: not cut short", b"interrupted after" in out and PROMPT in out, text(out))
        out = s.send(b"f FF00 4\n")
        check(failures, "ctrl-c in a step: the prompt is gone", RESET_BYTES in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "ctrl-c in a step: exit", rc == 0 and not lost, f"rc={rc} lost={lost} {text(s.log)}")

        # The OO-2's 65816 (Debugger816): --halt at reset, --break at a 24-bit address in the copied system
        # area (the proof ROM's store in emulation mode), its 24-bit status and listing; a bad 24-bit
        # --break stops the app before the terminal is touched.
        oo2 = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "machines", "oo2-proof",
                           "oo2-proof.machine")
        s = Session(binary, ["--machine", oo2, "--break", "00F805", "--halt"], cwd)
        out = s.expect(PROMPT)
        check(failures, "65816 --halt: not at the prompt at reset",
              b"halted (--halt)" in out and b"PC=00:0000" in out and b"E=1" in out, text(out))
        out = s.send(b"r\n", until=b"halted (break)", timeout=20)
        out += s.expect(PROMPT)
        check(failures, "65816 --break 00F805: not hit",
              b"PC=00:F805" in out and b"00:F805  8D 00 F9     sta $F900" in out, text(out))
        out = s.send(b"f F8D003 1\n")
        check(failures, "65816 fetch: NB+$03, free", b"00:F8D003" not in out and b"F8:D003  FF" in out, text(out))
        os.write(s.master, b"q\n")
        rc, lost = s.close()
        check(failures, "65816 q: exit", rc == 0 and not lost, f"rc={rc} lost={lost}")
        rc = subprocess.run([binary, "--machine", oo2, "--break", "1234567"], cwd=cwd, stdin=subprocess.DEVNULL,
                            capture_output=True, text=True, timeout=10)
        check(failures, "65816 --break: a bad address", rc.returncode == 1 and "not a 24-bit hex address" in rc.stderr,
              rc.stderr)

        # Bad arguments stop the app before the terminal is touched.
        half = os.path.join(cwd, "half.rom")
        with open(half, "wb") as f:
            f.write(bytes(0x1000))
        backplane = os.path.join(machines, "backplane.machine")
        for args, needle in ((["--load", raw, rom], "needs a hex load address"),
                             (["--load", os.path.join(cwd, "none.hex"), rom], "none.hex: cannot open"),
                             (["--load", hexfile + "@0300", rom], "drop the @ADDR"),
                             (["--symbols", raw, rom], "data.bin:1:"),
                             (["--break", "NOPE", rom], "--break NOPE"),
                             (["--load", raw + "@", rom], "needs a hex load address"),
                             (["--load", raw + "@0x300", rom], "needs a hex load address"),
                             (["--load", "--halt", rom], "--load needs a value"),
                             (["--clock", "1000", "--clock", "2000", rom], "--clock given twice"),
                             (["--machine", machine, "--machine", machine, rom], "--machine given twice"),
                             ([rom, rom], "rom given twice"),
                             # --apple-rom adds up: two 4 KB parts make 8 KB, not "given twice"
                             (["--machine", backplane, "--apple-rom", half, "--apple-rom", half, rom], "got 8192 bytes"),
                             # [N=]: ROM A's image N (B5); 0= and none are both image 0, in order
                             (["--machine", backplane, "--apple-rom", "2=" + half, rom], "image 2: want 16 KB"),
                             (["--machine", backplane, "--apple-rom", "0=" + half, "--apple-rom", half, rom],
                              "image 0: want 16 KB ($C000-$FFFF, or the CD and EF halves), got 8192 bytes"),
                             (["--machine", backplane, "--apple-rom", "4=" + half, rom], "the images are 0-3"),
                             # one set each, by number: 1= and 2= both taken, so set 2's size is what's refused
                             (["--machine", backplane, "--apple-chars", "1=" + half, "--apple-chars", "2=" + raw, rom],
                              "data.bin: want the 4 or 8 KB IIe character ROM (set 2)"),
                             (["--machine", backplane, "--apple-chars", "1=" + half, "--apple-chars", "1=" + half, rom],
                              "--apple-chars 1= given twice"),
                             # only a leading digit and '=' are N=: this is a path, and it isn't there
                             (["--machine", backplane, "--apple-rom", os.path.join(cwd, "x=y.rom"), rom],
                              "x=y.rom: cannot open")):
            s = Session(binary, args, cwd)
            rc, lost = s.close()
            check(failures, f"{' '.join(args[:2])}: refused", rc not in (None, 0) and needle in text(s.log),
                  f"rc={rc} {text(s.log)}")

    for f in failures:
        print(f"FAIL {f}")
    print(f"{'NOT OK' if failures else 'ok'}: {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
