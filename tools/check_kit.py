#!/usr/bin/env python3
"""The OO-1 1.0 kit (oo1/1.0/MANIFEST): each file listed is there, with the sha256 the manifest gives, and the
kit's folder holds nothing the manifest doesn't list.

    python3 -I tools/check_kit.py
"""

import hashlib
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KIT = os.path.join(REPO, "oo1", "1.0")


def main():
    listed, bad = set(), 0
    with open(os.path.join(KIT, "MANIFEST"), encoding="utf-8") as f:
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
    for name in sorted(os.listdir(KIT)):
        if name != "MANIFEST" and f"oo1/1.0/{name}" not in listed:
            print(f"oo1/1.0/{name}: not in the manifest")
            bad += 1
    print(f"check_kit: {len(listed)} files, {bad} problem(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
