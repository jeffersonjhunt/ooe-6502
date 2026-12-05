#!/usr/bin/env python3
"""Fetch the OODOS 2.0 card for the OO-2 page's tests into build/cards/.

The card is published beside the site (docs/plans/oo2-web.md, the owner's decision 3, and question 4): no binary goes
in git. This downloads it once, checks the gzip's sha256 and the image's (both pinned here, as the page pins them),
and keeps the .img.gz. A copy already there that matches is kept and nothing is fetched; one that doesn't is fetched
again. The OO-2's e2e (apps/web/ui/e2e/oo2/) reads it from there: its Playwright set-up runs this.

  python3 -I tools/fetch_oo2_card.py            # build/cards/oodos2-2.0.img.gz
  python3 -I tools/fetch_oo2_card.py --out DIR  # into DIR instead

The file is written beside its final name and renamed into place once both sums hold, so a failed or interrupted
fetch leaves nothing a test would take for the card. It prints the path; with no network it says so and fails.
"""

import argparse
import gzip
import hashlib
import os
import pathlib
import sys
import tempfile
import urllib.request

URL = "https://assets.oneoffendeavors.com/oo-2/oodos/2.0/oodos2-2.0.img.gz"
NAME = "oodos2-2.0.img.gz"
GZ_SHA256 = "455ae1224b549823f0fd0c0c1dcb834ccb81c041c20e9dac6ea61ccce242595c"
IMG_SHA256 = "94abe02bd0647256a9e6ac5bb5e578d0202d3d5d63e4d7b5472aa824d1e72419"
MAX_BYTES = 16 << 20  # the gzip is 116 KB; anything near this is not the card

REPO = pathlib.Path(__file__).resolve().parent.parent


def check(data: bytes) -> str | None:
    """Why `data` is not the card, or None if both sums hold."""
    got = hashlib.sha256(data).hexdigest()
    if got != GZ_SHA256:
        return f"the gzip's sha256 is {got}, not {GZ_SHA256}"
    try:
        img = gzip.decompress(data)
    except (OSError, EOFError) as e:
        return f"not a gzip: {e}"
    got = hashlib.sha256(img).hexdigest()
    if got != IMG_SHA256:
        return f"the image's sha256 is {got}, not {IMG_SHA256}"
    return None


def fetch() -> bytes:
    req = urllib.request.Request(URL, headers={"User-Agent": "ooe-6502 fetch_oo2_card"})
    with urllib.request.urlopen(req, timeout=60) as r:
        data = r.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ValueError(f"more than {MAX_BYTES} bytes: not the card")
    return data


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", type=pathlib.Path, default=REPO / "build" / "cards", help="the directory (build/cards/)")
    args = ap.parse_args()
    out = args.out
    path = out / NAME
    if path.is_file():
        why = check(path.read_bytes())
        if why is None:
            print(path)
            return 0
        print(f"fetch_oo2_card: {path}: {why}; fetching it again", file=sys.stderr)
    try:
        data = fetch()
    except Exception as e:  # the network, a 404, a refused connection: said plainly
        print(f"fetch_oo2_card: could not fetch {URL}: {e}", file=sys.stderr)
        print("  (the OO-2 page's e2e needs the OODOS 2.0 card: run this once with the network)", file=sys.stderr)
        return 1
    why = check(data)
    if why is not None:
        print(f"fetch_oo2_card: {URL}: {why}; not kept", file=sys.stderr)
        return 1
    out.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=f".{NAME}.", dir=out)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
    except BaseException:
        pathlib.Path(tmp).unlink(missing_ok=True)
        raise
    print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
