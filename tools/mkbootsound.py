#!/usr/bin/env python3
"""The boot sound as an object the sound card loads under a handle: the OO-2's flash image for pages 9-10, and the
OO-1's sound card's own flash (components/devices/include/bootsound_image.h).

The samples (wave.bin, the ES5503's wave RAM from address 0) and the sequence (doctables.inc's constants and
tables), both made by the OO-1's backplane/bios/splash docsamples.py and docgen.py, as the sound card's firmware
plays them (sound_fw.cpp, BootSound): the same samples and the same sequence on the firmware's own clock. On the
OO-2 the ROM loads this object by DMA from its flash (oo-2's hw/design.md, "The splash's sound", the owner's option
A of 2026-12-03) with BOOT_LOAD ($63) and plays it with BOOTSOUND ($62) and the handle; on the OO-1 the card's own
flash holds the same bytes.

The object, version 1, little-endian throughout:

    +0   4  magic "OOBS"
    +4   1  version, 1
    +5   1  the header's length, 16
    +6   2  the sequence's length S (28 + 5 x voices + 4 x rows: 490)
    +8   4  the samples' length W (1 to 81,920: the ES5503's lower 80 KB)
    +12  4  CRC-32 of the S + W bytes after the header (the cards' CRC-32, zlib's)
    +16  S  the sequence:
            +0 frames (2), +2 rows, +3 voices (6), +4 oscillators (24), +5 the impact's frame, +6 the whoosh's
            frame, +7 the upshift's row; +8 F_CRACK, +10 F_PUSH, +12 F_THUNK (2 each); +14 CRACK_VL, +15
            CRACK_VR; +16 the table registers (engine, wind, crack, push, thunk left, thunk right), +22 their
            pointers in the same order; +28 per voice: t0[voices], i0[voices], flags[voices], dlo[voices],
            dhi[voices]; then per row: pitch_lo[rows], pitch_hi[rows], vol_l[rows], vol_r[rows].
            A voice's flags: RIGHT 1, BODY 2, WIND 4, MAIN 8.
    +16+S W the samples, wave RAM's image from address 0

Python 3 alone, no other module; the same bytes every run.

    python3 -I tools/mkbootsound.py OUT.bin          # the object (the ROM's flash image for page 9 on)
    python3 -I tools/mkbootsound.py --header         # writes bootsound_image.h
    python3 -I tools/mkbootsound.py --check          # fails if bootsound_image.h isn't what the sources make
    ... --src DIR                                    # wave.bin and doctables.inc from DIR (default tools/sndflash)
"""

import os
import re
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "tools", "sndflash")
HEADER_OUT = os.path.join(ROOT, "components", "devices", "include", "bootsound_image.h")

MAGIC, VERSION, HEADER = b"OOBS", 1, 16
VOICES, OSCS, WAVE_MOST = 6, 24, 0x14000
FLAGS = {"RIGHT": 1, "BODY": 2, "WIND": 4, "MAIN": 8}
TABLES = ("ENGINE", "WIND", "CRACK", "PUSH", "THUNK_L", "THUNK_R")
VOICE_ROWS = ("ent_t0", "ent_i0", "ent_fl", "ent_dlo", "ent_dhi")
ROWS = ("pitch_lo", "pitch_hi", "vol_l", "vol_r")


def die(msg):
    raise SystemExit(f"mkbootsound.py: {msg}")


def tables(path):
    """doctables.inc: its NAME = value constants and its `name: .byte ...` rows."""
    consts, rows = {}, {}
    with open(path, encoding="ascii") as f:
        for line in f:
            line = line.split(";", 1)[0].strip()
            if not line:
                continue
            m = re.match(r"^([A-Z_][A-Z0-9_]*)\s*=\s*(\$?[0-9A-Fa-f]+)$", line)
            if m:
                v = m.group(2)
                consts[m.group(1)] = int(v[1:], 16) if v.startswith("$") else int(v)
                continue
            m = re.match(r"^([a-z_0-9]+):\s*\.byte\s+(.*)$", line)
            if m:
                out = []
                for item in m.group(2).split(","):
                    item = item.strip()
                    lo = re.match(r"^([<>])\((-?\d+)\)$", item)
                    if lo:
                        n = int(lo.group(2)) & 0xFFFF
                        out.append(n & 0xFF if lo.group(1) == "<" else n >> 8)
                    elif item.startswith("$"):
                        out.append(int(item[1:], 16))
                    else:
                        out.append(int(item))
                rows[m.group(1)] = out
                continue
            die(f"{path}: can't read: {line}")
    return consts, rows


def sources(src):
    with open(os.path.join(src, "wave.bin"), "rb") as f:
        wave = f.read()
    consts, rows = tables(os.path.join(src, "doctables.inc"))
    return wave, consts, rows


def build(src=SRC):
    """The object's bytes, and the constants and rows it was made from."""
    wave, c, rows = sources(src)
    if c.get("NVOICES") != VOICES or c.get("OSCS") != OSCS:
        die(f"the player has {VOICES} voices on {OSCS} oscillators")
    for name, bit in FLAGS.items():
        if c.get(name) != bit:
            die(f"{name} is the format's {bit}")
    n = c["LEN"]
    if not 1 <= n <= 255 or any(len(rows[r]) != n for r in ROWS):
        die("the rows' tables want LEN entries, 1-255")
    if any(len(rows[r]) != VOICES for r in VOICE_ROWS):
        die(f"the voices' tables want {VOICES} entries")
    if not 1 <= len(wave) <= WAVE_MOST:
        die(f"wave.bin wants 1 to {WAVE_MOST} bytes")
    seq = struct.pack("<HBBBBBBHHHBB", c["FRAMES"], n, VOICES, OSCS, c["IMPACT"], c["WHOOSH"], c["SHIFT"],
                      c["F_CRACK"], c["F_PUSH"], c["F_THUNK"], c["CRACK_VL"], c["CRACK_VR"])
    seq += bytes(c["T_" + t] for t in TABLES) + bytes(c["P_" + t] for t in TABLES)
    for r in VOICE_ROWS + ROWS:
        seq += bytes(rows[r])
    body = seq + wave
    head = MAGIC + struct.pack("<BBHII", VERSION, HEADER, len(seq), len(wave), zlib.crc32(body) & 0xFFFFFFFF)
    return head + body, c, rows


def header_text(obj, consts, rows):
    wave_at = len(obj) - consts["_WAVE_SIZE"]
    out = [
        "// Generated by tools/mkbootsound.py from tools/sndflash/wave.bin and doctables.inc. Do not edit.",
        "// The boot sound as an object (mkbootsound.py's layout, version 1): what the OO-1's sound card (revision 3)",
        "// keeps in its own flash, and the OO-2's ROM in its flash's pages 9-10 (oo-2's hw/design.md, \"The splash's",
        "// sound\"). The firmware plays it from the object; the constants and tables below are the same values, named,",
        "// for the tests.",
        "#pragma once",
        "#include <cstdint>",
        "namespace ooe::emu::bootsound",
        "{",
        f"    inline constexpr unsigned SIZE = {len(obj)};",
        f"    inline constexpr unsigned WAVE_AT = {wave_at};",
        "    inline constexpr uint8_t IMAGE[SIZE] = {",
    ]
    for i in range(0, len(obj), 16):
        out.append("        " + ", ".join(f"0x{b:02X}" for b in obj[i:i + 16]) + ",")
    out.append("    };")
    for name in sorted(k for k in consts if not k.startswith("_")):
        out.append(f"    inline constexpr unsigned {name} = {consts[name]};")
    for name in sorted(rows):
        vals = ", ".join(str(v) for v in rows[name])
        out.append(f"    inline constexpr uint8_t {name}[{len(rows[name])}] = {{{vals}}};")
    out.append(f"    inline constexpr unsigned WAVE_SIZE = {consts['_WAVE_SIZE']};")
    out.append("    inline constexpr const uint8_t *WAVE = IMAGE + WAVE_AT; ///< the samples, in the object")
    out.append("} // namespace ooe::emu::bootsound")
    return "\n".join(out) + "\n"


def main(argv):
    src = SRC
    if "--src" in argv:
        i = argv.index("--src")
        if i + 1 >= len(argv):
            die("--src wants a directory")
        src = argv[i + 1]
        argv = argv[:i] + argv[i + 2:]
    if len(argv) != 1:
        raise SystemExit(__doc__.split("\n\n")[-1])
    obj, consts, rows = build(src)
    consts = dict(consts, _WAVE_SIZE=len(sources(src)[0]))
    if argv[0] in ("--header", "--check"):
        text = header_text(obj, consts, rows)
        if argv[0] == "--check":
            have = ""
            if os.path.exists(HEADER_OUT):
                with open(HEADER_OUT, encoding="ascii") as f:
                    have = f.read()
            if have != text:
                die("bootsound_image.h is stale: run tools/mkbootsound.py --header")
            return
        with open(HEADER_OUT, "w", encoding="ascii") as f:
            f.write(text)
        return
    if argv[0].startswith("-"):
        raise SystemExit(__doc__.split("\n\n")[-1])
    with open(argv[0], "wb") as f:
        f.write(obj)


if __name__ == "__main__":
    main(sys.argv[1:])
