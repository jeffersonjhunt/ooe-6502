#!/usr/bin/env python3
"""The committed images' sums: every machine's kit (oo1/1.0/MANIFEST, oo2/0.1/MANIFEST: each folder oo<n>/<version>/
with a MANIFEST) and the emulator's test ROMs (test/host/roms/MANIFEST). Each file listed is there, with the sha256
its manifest gives; a kit's folder holds nothing its manifest doesn't list, and the test ROMs' folder no image
(.rom) or label file (.lbl) it doesn't. And ooap's release, vendored: ooap/<version>/, whose MANIFEST is ooap's own
form (its tools/make_vendor.py), names the release and the commit ooap/ooap.pin does. With OOAP_TREE set to a checkout
of ooap at the pin, its tools/check_pin.py is run too.

    python3 -I tools/check_kit.py
"""

import glob
import hashlib
import os
import subprocess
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


def check_ooap():
    """The vendored ooap release against its MANIFEST and the pin (ooap's docs/plan.md, section 4)."""
    with open(os.path.join(REPO, "ooap", "ooap.pin"), encoding="utf-8") as f:
        lines = [line.split("#", 1)[0].split() for line in f]
    pin = {"commit": lines[0][0], **{p[0]: p[1] for p in lines[1:] if p}}
    folder = os.path.join(REPO, "ooap", pin["release"].removeprefix("ooap-"))
    sums, bad = {}, 0
    with open(os.path.join(folder, "MANIFEST"), encoding="utf-8") as f:
        for line in f:
            parts = line.split("#", 1)[0].split()
            if len(parts) == 3 and parts[0] == "sha256":
                sums[parts[2]] = parts[1]
            elif parts and parts[0] in ("commit", "release") and parts[1] != pin[parts[0]]:
                print(f"ooap/ooap.pin: {parts[0]} {pin[parts[0]]}, the vendored MANIFEST says {parts[1]}")
                bad += 1
    have = {os.path.relpath(os.path.join(d, n), folder) for d, _, names in os.walk(folder) for n in names}
    for path in sorted((have - {"MANIFEST"}) ^ set(sums)):
        print(f"{os.path.relpath(folder, REPO)}/{path}: {'missing' if path in sums else 'not in the manifest'}")
        bad += 1
    for path in sorted(have & set(sums)):
        with open(os.path.join(folder, path), "rb") as g:
            if hashlib.sha256(g.read()).hexdigest() != sums[path]:
                print(f"{os.path.relpath(folder, REPO)}/{path}: changed since its manifest")
                bad += 1
    tree = os.environ.get("OOAP_TREE")
    if tree and subprocess.run([sys.executable, "-I", "-B", os.path.join(tree, "tools", "check_pin.py"),
                                os.path.join(REPO, "ooap", "ooap.pin"), tree, folder], check=False).returncode:
        bad += 1
    return len(sums), bad


def main():
    files, bad = check_ooap()
    for folder, kinds in MANIFESTS:
        n, b = check(folder, kinds)
        files, bad = files + n, bad + b
    print(f"check_kit: {files} files, {bad} problem(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
