"""Does any 64-byte run of a protected file appear in a site build?

usage: python3 -I tools/release/romscan.py LIST ROOT [--offsets]
LIST is a file of NUL-separated paths (the protected files, the control last);
ROOT is the build. Every 64-byte window of ROOT is indexed (ROOT is small), then
each protected file's windows at a 16-byte stride are looked up, so any shared
run of 79 bytes or more is found. Windows of four byte values or fewer (fill,
zeros) are skipped, as romscan.py does. Prints one HIT line per (build file,
protected file) pair, and the counts; nothing from the protected files.

One folder is exempt (the owner, 2026-11-28): fixtures/ooamp-card, the owner's
seed for the OO-Amp catalog card, whose files may be on the card and the site.
A path in LIST inside it (by its own path or the one it links to) is left out
and counted; every other fixtures folder stays protected.

--offsets (the Mac app's scan, tools/release/mac-romscan.sh) also prints, after
the HIT lines, one line per place in the build a matched window sits:
"AT <offset> <n> <build file>", n the protected file's place in LIST counted
from 0 (no name). Every matched window, not only a pair's first, and in every
build file that holds it. The control, LIST's last, gets none. Without it the
output is as it always was.

--accept FILE (the web pages' scan, tools/release/web-romscan.sh) names byte runs
the owner accepted: a build window wholly inside a place where one of them sits is
not indexed, so a match there isn't a match. FILE has one run a line, its bytes
in hex, then a tab and why; # starts a comment. A match that reaches past an
accepted run's edges is still found.
"""
import os
import sys

EXEMPT = ("fixtures", "ooamp-card")


def exempt(path):
    """Inside a folder named ooamp-card in a folder named fixtures, as written or as linked."""
    for q in (os.path.abspath(path), os.path.realpath(path)):
        parts = q.split(os.sep)[:-1]
        if any(tuple(parts[i:i + 2]) == EXEMPT for i in range(len(parts) - 1)):
            return True
    return False


lst, root = sys.argv[1], sys.argv[2]
flags = sys.argv[3:]
offsets = "--offsets" in flags
accepted = []
if "--accept" in flags:
    for line in open(flags[flags.index("--accept") + 1]):
        line = line.split("#", 1)[0].strip()
        if line:
            accepted.append(bytes.fromhex(line.split("\t", 1)[0]))
    print("accepted runs", len(accepted))
paths = [p for p in open(lst, "rb").read().decode().split("\0") if p]
kept = [p for p in paths if not exempt(p)]
print("exempt", len(paths) - len(kept))
paths = kept

index = {}
for d, _, fs in os.walk(root):
    for f in fs:
        p = os.path.join(d, f)
        data = open(p, "rb").read()
        skip = set()  # window starts wholly inside an accepted run
        for a in accepted:
            k = data.find(a)
            while k >= 0:
                skip.update(range(k, k + len(a) - 63))
                k = data.find(a, k + 1)
        for i in range(len(data) - 63):
            if i not in skip:
                index.setdefault(hash(data[i:i + 64]), p)
print("build windows", len(index))

hits = set()
at = set()
builds = {}
for n, r in enumerate(paths):
    b = open(r, "rb").read()
    where = offsets and n < len(paths) - 1
    for i in range(0, len(b) - 63, 16):
        c = b[i:i + 64]
        p = index.get(hash(c))
        if p is None or len(set(c)) <= 4:
            continue
        if (p, r) in hits and not where:
            continue
        data = open(p, "rb").read()
        if c not in data:  # a hash match, not confirmed
            continue
        if (p, r) not in hits:
            hits.add((p, r))
            print("HIT", os.path.relpath(p, root), os.path.basename(r))
        if where:
            if not builds:
                for d, _, fs in os.walk(root):
                    for f in fs:
                        q = os.path.join(d, f)
                        builds[q] = open(q, "rb").read()
            for q, qd in builds.items():
                k = qd.find(c)
                while k >= 0:
                    at.add((os.path.relpath(q, root), k, n))
                    k = qd.find(c, k + 1)
for q, k, n in sorted(at):
    print("AT", k, n, q)
print("protected files", len(paths), "hits", len(hits))
