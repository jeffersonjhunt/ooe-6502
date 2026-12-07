"""Where in the Mac app's executable a ROM-scan hit is accepted (docs/mac-release.md, "The ROM scan").

usage: python3 -I tools/release/mac_regions.py EXE DWARF EXEMPT [AT]

EXE is the app's universal executable (Contents/MacOS/OOE6502), DWARF the archive's dSYM for it
(OOE6502.app.dSYM/Contents/Resources/DWARF/OOE6502: the release binary keeps no local symbols), EXEMPT the
committed list (tools/release/mac-romscan-exempt.txt). Each of its lines names a region, in every slice:

  symbol  <name>   the symbol's bytes (from its address to the next symbol's in its section, or the section's end),
                   and the zero bytes that follow it in the file, to the section's end: zeros carry nothing of a
                   protected file (romscan.py skips their windows), and a window that starts in a small
                   constant runs on into the zeroed slots after it (the runtime's caches, filled at run time)
  segment <name>   the whole segment's bytes in the file

Without AT it prints the regions, as offsets in EXE (the universal file). With AT, romscan.py --offsets' AT
lines for EXE ("AT <offset> <n> <file>"), it checks each matched window's 64 bytes lie wholly inside one region:
it prints the counts by region and the windows outside any, by offset only, and exits 1 if there are any. A
symbol or segment of the list that isn't in a slice is an error: the list no longer matches the build.
"""
import struct
import sys

LC_SEGMENT_64, LC_SYMTAB = 0x19, 0x2
WINDOW = 64


def slices(blob):
    """(cputype, offset, size) of each slice of a universal file, or the one of a thin file."""
    magic = struct.unpack_from(">I", blob)[0]
    if magic in (0xCAFEBABE, 0xCAFEBABF):
        n = struct.unpack_from(">I", blob, 4)[0]
        wide = magic == 0xCAFEBABF
        out, at = [], 8
        for _ in range(n):
            if wide:
                cpu, _, off, size, _, _ = struct.unpack_from(">iiQQII", blob, at)
                at += 32
            else:
                cpu, _, off, size, _ = struct.unpack_from(">iiIII", blob, at)
                at += 20
            out.append((cpu, off, size))
        return out
    return [(struct.unpack_from("<i", blob, 4)[0], 0, len(blob))]


def macho(blob, base):
    """A 64-bit Mach-O at base: its segments, its sections and its symbols."""
    magic, cpu, _, _, ncmds, _, _, _ = struct.unpack_from("<IiiIIIII", blob, base)
    if magic != 0xFEEDFACF:
        sys.exit("not a 64-bit Mach-O slice")
    segs, sects, syms, at = {}, [], [], base + 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<II", blob, at)
        if cmd == LC_SEGMENT_64:
            name = blob[at + 8:at + 24].rstrip(b"\0").decode()
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<QQQQ", blob, at + 24)
            nsects = struct.unpack_from("<I", blob, at + 64)[0]
            segs[name] = (vmaddr, vmsize, fileoff, filesize)
            for s in range(nsects):
                p = at + 72 + s * 80
                sect = blob[p:p + 16].rstrip(b"\0").decode()
                addr, ssize, off = struct.unpack_from("<QQI", blob, p + 32)
                flags = struct.unpack_from("<I", blob, p + 64)[0]
                zerofill = (flags & 0xFF) in (0x1, 0xC, 0x12)
                sects.append((addr, ssize, None if zerofill else off, name + "," + sect))
        elif cmd == LC_SYMTAB:
            symoff, nsyms, stroff, _ = struct.unpack_from("<IIII", blob, at + 8)
            for k in range(nsyms):
                strx, ntype, nsect, _, value = struct.unpack_from("<IBBHQ", blob, base + symoff + k * 16)
                if ntype & 0xE0 or nsect == 0:  # debug entries, undefined
                    continue
                end = blob.index(b"\0", base + stroff + strx)
                syms.append((value, nsect, blob[base + stroff + strx:end].decode(errors="replace")))
        at += size
    return cpu, segs, sects, syms


def regions(exe, dwarf, exempt):  # exe, dwarf: the files' bytes
    """[(start, end, label)] in the universal file, for every slice and every line of the list."""
    want = []
    for line in open(exempt):
        f = line.split()
        if f and not f[0].startswith("#"):
            if f[0] not in ("symbol", "segment") or len(f) < 2:
                sys.exit(f"{exempt}: not a region: {line.strip()}")
            want.append((f[0], f[1]))
    dsym = {cpu: macho(dwarf, off) for cpu, off, _ in slices(dwarf)}
    out = []
    for cpu, off, _ in slices(exe):
        _, segs, sects, _ = macho(exe, off)
        if cpu not in dsym:
            sys.exit(f"the dSYM has no slice for CPU {cpu:#x}")
        _, _, dsects, syms = dsym[cpu]
        starts = sorted({v for v, _, _ in syms})
        for kind, name in want:
            if kind == "segment":
                if name not in segs:
                    sys.exit(f"no segment {name} in the slice for CPU {cpu:#x}")
                _, _, fileoff, filesize = segs[name]
                out.append((off + fileoff, off + fileoff + filesize, name))
                continue
            found = [(v, n) for v, n, s in syms if s == name]
            if not found:
                sys.exit(f"no symbol {name} in the dSYM's slice for CPU {cpu:#x}")
            for value, nsect in found:
                saddr, ssize, _, sname = dsects[nsect - 1]
                nxt = next((v for v in starts if v > value), saddr + ssize)
                end = min(nxt, saddr + ssize)
                # The same section in the executable gives the bytes' place in the file.
                mine = [s for s in sects if s[3] == sname and s[0] <= value < s[0] + s[1]]
                if not mine or mine[0][2] is None:
                    sys.exit(f"{name}: its section {sname} has no bytes in the file")
                a, ssz, foff, _ = mine[0]
                lo, hi, top = off + foff + value - a, off + foff + end - a, off + foff + ssz
                while hi < top and exe[hi] == 0:
                    hi += 1
                out.append((lo, hi, name))
    return out


def main():
    exe, dwarf = open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read()
    regs = regions(exe, dwarf, sys.argv[3])
    if len(sys.argv) < 5:
        for a, b, name in regs:
            print(f"{a:#x}-{b:#x} {b - a:6d} {name}")
        return 0
    counts, outside = {}, []
    for line in open(sys.argv[4]):
        f = line.split(maxsplit=3)
        if len(f) < 4 or f[0] != "AT":
            continue
        k = int(f[1])
        r = next((name for a, b, name in regs if a <= k and k + WINDOW <= b), None)
        if r is None:
            outside.append(k)
        else:
            counts[r] = counts.get(r, 0) + 1
    for name in sorted(counts):
        print(f"accepted {counts[name]} in {name}")
    for k in outside:
        print(f"outside the regions: offset {k:#x}")
    print(f"windows accepted {sum(counts.values())}, outside {len(outside)}")
    return 1 if outside else 0


sys.exit(main())
