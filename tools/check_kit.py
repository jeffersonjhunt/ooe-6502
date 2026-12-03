#!/usr/bin/env python3
"""The committed images' sums: every machine's kit (oo1/1.0/MANIFEST, oo2/0.1/MANIFEST: each folder oo<n>/<version>/
with a MANIFEST) and the emulator's test ROMs (test/host/roms/MANIFEST). Each file listed is there, with the sha256
its manifest gives; a kit's folder holds nothing its manifest doesn't list, and the test ROMs' folder no image
(.rom) or label file (.lbl) it doesn't.

    python3 -I tools/check_kit.py
"""

import glob
import hashlib
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# (folder, the files in it the manifest must list: None for every one): the kits, found, then the test ROMs
KITS = sorted(os.path.relpath(os.path.dirname(m), REPO)
              for m in glob.glob(os.path.join(REPO, "oo[0-9]", "*", "MANIFEST")))
MANIFESTS = tuple((kit, None) for kit in KITS) + (("test/host/roms", (".rom", ".lbl")),)


def check(folder, kinds):
    listed, bad = set(), 0
    with open(os.path.join(REPO, folder, "MANIFEST"), encoding="utf-8") as f:
        for line in f:
            if not line.strip() or line.startswith("#"):
                continue
            want, path = line.split()
            listed.add(path)
            try:
                with open(os.path.join(REPO, path), "rb") as g:
                    got = hashlib.sha256(g.read()).hexdigest()
            except OSError as e:
                print(f"{path}: {e.strerror}")
                bad += 1
                continue
            if got != want:
                print(f"{path}: sha256 {got}, the manifest says {want}")
                bad += 1
    for name in sorted(os.listdir(os.path.join(REPO, folder))):
        if name == "MANIFEST" or (kinds is not None and not name.endswith(kinds)):
            continue
        if f"{folder}/{name}" not in listed:
            print(f"{folder}/{name}: not in the manifest")
            bad += 1
    return len(listed), bad


def main():
    files = bad = 0
    for folder, kinds in MANIFESTS:
        n, b = check(folder, kinds)
        files, bad = files + n, bad + b
    print(f"check_kit: {files} files, {bad} problem(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
