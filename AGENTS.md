# Working on ooe-6502

Read this before changing the emulator, its tests, the web app or the release tools. It is short on purpose:
[README.md](README.md) says what is here and how to build it, [test/host/README.md](test/host/README.md) what each
suite covers, and [docs/testing.md](docs/testing.md) why the tests run as they do.

This repository is the One Off Emulator for 6502, split from the 6502 repository on 2026-12-01 (tag `v1.0`: the
emulator as it ran OODOS 1.0 on the OO-1). The OO-1's hardware and ROM are in the
[oo-1 repository](https://github.com/jeffersonjhunt/oo-1/tree/v1.0), OODOS in the
[oodos repository](https://github.com/jeffersonjhunt/oodos/tree/v1.0); nothing here links to them at build time.

## The rules

- **ooe-6502 stays backward compatible with the OO-1 and OODOS 1.x.** The OO-1 1.0 kit ([`oo1/1.0/`](oo1/1.0/MANIFEST):
  the ROM, the machine file, the cards in `test/host/sd/`) is frozen: `tools/check_kit.py` holds it to its MANIFEST,
  and no change here edits it. Whatever the emulator becomes, the suites that run the kit must pass on it unchanged:
  the BIOS's (`test_bios`, `test_bios_diag`, `test_bios_sd`, `test_iie`), the emulator's own that boot it, OODOS
  1.0's three (`test_oodos_boot`, `test_oodos_e2e`, `test_oodos_card`), and the web app's e2e on the demo card. A
  change that would break one goes to the owner first, named, with why. A newer OO-1 or OODOS comes as a new kit
  folder (`oo1/<version>/`) built from that repository's tag, with its own MANIFEST, beside 1.0's, never over it.
- **The fixtures are protected.** `test/host/fixtures/` holds the CPU test suites `tools/fetch_fixtures.py`
  downloads and the owner's own ROMs, disks and tunes. It is never committed, and its contents are never listed,
  opened or named, in code, tests, logs, commit messages or reports: a suite reads what it needs and says only
  whether it found it. A worktree or a fresh clone gets them as one directory symlink per subfolder (`SIDs`,
  `apple2e`, `disks`, `harte`, `rom_images`) and one per CPU test `.bin`, to the checkout that has them, never file
  by file (a per-file link breaks `test_sid_corpus`'s known-failures list). No page, gallery or screenshot shows
  third-party software or ROMs.
- **The protected-material scan runs in every page build.** The web app's Vite build ends with
  `tools/release/web-romscan.sh`, which looks for any 64-byte run of a protected fixture (`apple2e`, `disks`, `SIDs`,
  `rom_images`) in what it built ([tools/release/README.md](tools/release/README.md)): a match outside the owner's
  accepted runs, or no fixtures to scan against, fails the build. The site only copies a build made here, so it is
  scanned before it ships. `OOE_ROMSCAN=off` builds without the scan, never for publishing. Prod deploys are the
  owner's call, after staging.
- **The house C++ style** (pinled's): `ooe::emu` namespaces, Doxygen file headers with the rationale,
  `snake_case()` methods and `member_` fields, `components/<name>/include`, the full warning set as errors
  (`emu_house_flags`), and tests on `test/host/harness.h`.

## Testing: in proportion to the change

The owner's rule: test in proportion to the change. The testing effort is what limits how fast work moves.

- **Per unit or commit:** only the suites its files map to: `python3 -I tools/test_map.py select --build
  build/fast --out DIR -- PATH...`, then `ctest --preset fast -R ...` with them. Not `check.sh changed` per unit.
- **Per branch:** `tools/check.sh changed main` once, at the branch's end, before asking the owner to merge.
- **Main after merges:** no gate if the branch's gate ran against the main it merged into. Only when two or more
  branches landed since the last gated main: `tools/check.sh changed <that main>`.
- **Before staging:** `tools/check.sh quick`. **`tools/check.sh full`** (the `emu` suites under ASan/UBSan) only for
  a release whose emulator C++ changed; on this shared host always with `--jobs 4`. e2e runs Chromium in full and
  WebKit's smoke set only, best effort.
- **One gate on the host at a time.** Queue a gate behind another; parallel gates cause the flakes.
- **Content** (a README, a doc line, a page's text): edit, run the one suite that reads it or none, no gate.
- **New tests** only for behaviour someone could plausibly break on real use. No mutants by default: one only when
  a guard protects real behaviour and its ability to fail isn't plain from reading it. No tests that pin incidental
  figures (free bytes, counts, a demo's pixels). Cycle-record and measurement tests aren't guards: bring a change in
  one to the owner, plainly, once.
- Every tracked path must be in [`tools/test-map.txt`](tools/test-map.txt) (`test_test_map` fails otherwise), and
  every CTest entry needs a line in the labels table at the end of `test/host/CMakeLists.txt`.

## Releasing to the site

The site (ooe-site) vendors the built page: its `make emulator` builds this repository's web app (`tools/web_build.sh`,
then the page's Vite build, which runs the ROM scan) and records `ooe-6502 <sha>` in `version.txt`. Before staging:
`tools/check.sh quick`, then the e2e smoke set against staging. Pushes go to Gitea's `origin`
(`git.tworivers`), never GitHub, which a daily job mirrors from Gitea.
