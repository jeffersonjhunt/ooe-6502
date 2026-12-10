#!/usr/bin/env python3
"""Fetch the OO-2 page's OODOS card for its tests into build/cards/.

The card is published beside the site (docs/plans/oo2-web.md, the owner's decision 3, and question 4): no binary goes
in git. Which card, and its sums, are the page's own, in apps/web/ui/src/oo2-card.json: the page loads and checks the
same card (W5), so a new card is a change to that file alone. This downloads it once, checks the gzip's sha256 and
the image's, and keeps the .img.gz under its published name. A copy already there that matches is kept and nothing
is fetched; one that doesn't is fetched again. The OO-2's e2e (apps/web/ui/e2e/oo2/) reads it from there, and serves
it to the page in place of the published one: its helpers run this.

  python3 -I tools/fetch_oo2_card.py            # build/cards/<the card's name>.img.gz
  python3 -I tools/fetch_oo2_card.py --out DIR  # into DIR instead

The file is written beside its final name and renamed into place once both sums hold, so a failed or interrupted
fetch leaves nothing a test would take for the card. It prints the path; with no network it says so and fails.
"""

from __future__ import annotations  # `str | None` below, on the Python 3.9 macOS ships

import argparse
import gzip
import hashlib
import json
import os
import pathlib
import sys
import tempfile
import urllib.request

REPO = pathlib.Path(__file__).resolve().parent.parent
CARD = json.loads((REPO / "apps" / "web" / "ui" / "src" / "oo2-card.json").read_text())
URL = CARD["url"]
NAME = URL.rsplit("/", 1)[1]
GZ_SHA256 = CARD["gzipSha256"]
IMG_SHA256 = CARD["imageSha256"]
MAX_BYTES = 16 << 20  # the gzip is about 116 KB; anything near this is not the card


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
        print("  (the OO-2 page's e2e needs its OODOS card: run this once with the network)", file=sys.stderr)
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
