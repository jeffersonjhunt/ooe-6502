# Working on ooe-6502

Read this before changing the emulator, its tests, the web app or the release tools. It is short on purpose:
[README.md](README.md) says what is here and how to build it, [test/host/README.md](test/host/README.md) what each
suite covers, and [docs/testing.md](docs/testing.md) why the tests run as they do.

This repository is the One Off Emulator for 6502, split from the 6502 repository on 2026-12-01 (tag `v1.0`: the
emulator as it ran OODOS 1.0 on the OO-1). The OO-1's hardware and ROM are in the
[oo-1 repository](https://github.com/jeffersonjhunt/oo-1/tree/v1.0), OODOS in the
[oodos repository](https://github.com/jeffersonjhunt/oodos/tree/v1.0); nothing here links to them at build time.

## How work is run

- This repository follows the rules across the OOCS repositories in the oocs repository's `AGENTS.md`, and the
  **sdlc skill** (code-monkeys, 1.14.0 or later) with these settings:

  <!-- sdlc:begin -->
  tracker: gitea
  release.model: train
  roles.coordinator: claude-coord
  roles.builder: claude-builder
  skill.min_version: 1.14.0
  setup.roles: coordinated
  setup.hub: oocs
  setup.model: none
  setup.accepted: 2026-12-25
  <!-- sdlc:end -->

  `setup.hub: oocs`: what OOCS is, how its work reaches the owner and what it uses of the machine are in the
  oocs repository's `AGENTS.md`, and are not repeated here.

- **Work is tracked on the OOCS project board in Gitea:** each piece of work is an issue in the repository whose
  code it changes, a long design is a page in the oocs wiki, and the owner's decisions are quoted on the issue.
  `main` is protected: the owner merges pull requests.
- **This repository keeps what belongs with the code:** the code and its tests, the README and CHANGELOG, the
  guides and references, the specs and frozen interfaces, and this file.
- New issues use the templates in `.gitea/ISSUE_TEMPLATE/`.
- **The plans that left the tree** (2026-12-13): code and test comments still cite `docs/plans/oo2-web.md`,
  `docs/plans/oo2-mac.md` and `docs/EMULATOR_PLAN.md` by path and section; they are on the GitHub mirror at
  [the last commit that had them](https://github.com/jeffersonjhunt/ooe-6502/tree/459cbe900a2285f0886fc9ff50f3a824bbf7a6a8/docs).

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
  `apple2e`, `disks`, `harte`, `harte65816`) and one per CPU test `.bin`, to the checkout that has them, never file
  by file (a per-file link breaks `test_sid_corpus`'s known-failures list). No page, gallery or screenshot shows
  third-party software or ROMs. The gate's builder image holds them too: the owner's own are fetched into it from
  the private bucket when it is built, silently ([tools/builder/gate-data.sh](tools/builder/gate-data.sh)), and the
  same rule holds for that image, its build's log and a job's.
- **Prod deploys are the owner's call**, after staging.
- **The house C++ style** (pinled's): `ooe::emu` namespaces, Doxygen file headers with the rationale,
  `snake_case()` methods and `member_` fields, `components/<name>/include`, the full warning set as errors
  (`emu_house_flags`), and tests on `test/host/harness.h`.

## Testing: in proportion to the change

The owner's rule: test in proportion to the change. The testing effort is what limits how fast work moves.

- **Per unit or commit:** only the suites its files map to: `python3 -I tools/test_map.py select --build
  build/fast --out DIR -- PATH...`, then `ctest --preset fast -R ...` with them. Not `check.sh changed` per unit.
- **Per branch, once, at its end, the gate:** what `tools/check.sh changed` chooses, before asking the owner to
  merge. It compares with Gitea's main (origin/main, fetched first), not the local `main`, which is often far
  behind; `--list` shows the paths, the base and what they choose, as names, without building or running anything.
- **The gate of record is a run on the fleet's Actions runner** (ooe-6502 issue 132): `tools/check.sh` with those
  names, on a fresh clone of the pushed commit, in this repository's own builder image
  ([tools/builder/](tools/builder/README.md): its Dockerfile is where a tool the gate needs goes), on a build host.
  **The job does not work out what changed; whoever starts the run names what it tests** (the owner, 2026-12-28).
  At a desk, with everything committed and pushed, then with the sdlc skill's `forge.py`:

      tools/check.sh changed --list     # its last line, `names: ...`, is the names; it runs nothing
      forge.py gate start ooe-6502 --ref BRANCH --sha "$(git rev-parse HEAD)" --args "NAME..."    # prints the run
      forge.py gate wait ooe-6502 RUN --limit 1500     # 0 passed, 1 ended and did not pass, 4 still going: wait again

  `--args` is what follows `sh tools/check.sh` in the job: a label a suite carries, a suite (`test_NAME`), or a
  word: `native` (every suite), `sanitize` (the named suites that are the emulator's own, under ASan/UBSan too),
  `web` (the WebAssembly build and its tests, vitest, the page builds, e2e), `slow` (the slow shares), `none` (the
  kit's sums alone), `all` (`native sanitize web`: what a change to the core chooses). With no `--args` it is
  `all`. A name that is none of these fails the run before anything runs. The mark `gate` on the commit, with the
  arguments in it, and the run's page are the record. A run can wait many minutes for the build host's lock before
  it starts. There is no other gate: when the runner is out of reach, the gate waits for it.
  - **Every step runs there,** the WebAssembly build and the e2e steps too: a job has no Docker, so Emscripten,
    node, the page's packages, Playwright's browsers and the fixtures are the builder image's own
    ([tools/builder/Dockerfile](tools/builder/Dockerfile) says what, and how each download is pinned). One file is
    fetched in a run: the OODOS card for the web steps (`tools/fetch_oo2_card.py`), from the assets site, checked
    by its SHA-256. A change to
    `apps/web/ui`'s lock file, to `tools/fetch_fixtures.py` or to the Dockerfile is a new image, built by the run
    that first needs it (some minutes more: 7 at a desk, not measured on a build host).
  - **Not run in a job,** and the run's output says so: working out what changed (a job's clone is one commit).
  - **`quick` and `full` in a job** are a run with a command of its own (`gate start ... --cmd 'sh tools/check.sh
    quick'`): a try, which leaves no mark. The release check as gate runs, each under the job's 90 minutes: one
    with `--args all`, one with `--args slow`.
  - **A timed run asks for a quiet host** (gate scaffold 4): an ordinary job shares its build host with one other,
    so a figure taken beside it means nothing. The speed script is a whole run on a quiet host: `gate start
    ooe-6502 --ref BRANCH --sha SHA --cmd 'tools/bench/speed.sh' --quiet-host` (its log says "quiet: the gate lock
    is held exclusive"); one timed step inside a command is `/gate/gate-quiet CMD` (the runbook's "A quiet host
    for a timed step"). A quiet job is still capped at 12 cores and 14 GB; `tools/check.sh` sizes its builds and
    test runs by the cores the job's cgroup allows, not by `nproc`, which still says 24. Cycle counts, the perf
    ledger and the cycle profiler are emulated time, not the host's, and need no quiet host.
  - **What stays off the runner:** the Mac app (built and tested on a Mac: [apps/mac/README.md](apps/mac/README.md)),
    and the e2e smoke set against a published page (`--url`: a desk's, at a deploy). If the runner is down, tell
    the owner.
- **What the gate takes today:** `tools/check.sh changed` took 10 minutes at the median of its 8 recent passing runs
  in the gate logs on 2026-12-25 (under 1 to 51, lock waits included). Reported, not pinned. Those were on the
  fleet's gate tool, with the builds kept on the host; a job on the runner builds from nothing each time. `quick`
  and `full` have not been measured.
- **Main after merges:** no gate if the branch's gate ran against the main it merged into. Only when two or more
  branches landed since the last gated main: `tools/check.sh changed <that main>`.
- **Before staging:** `tools/check.sh quick`. **`tools/check.sh full`** (the `emu` suites under ASan/UBSan) only for
  a release whose emulator C++ changed; on this shared host always with `--jobs 4`. e2e runs Chromium in full and
  WebKit's smoke set only, best effort.
- **A gate shares its build host with one other job** (the host's gate lock held shared; a timed run holds it
  exclusive, above). A run on the runner waits for the lock by itself; at a desk, queue a check behind another:
  parallel ones cause the flakes.
- **Content** (a README, a doc line, a page's text): edit, run the one suite that reads it or none, no gate.
- **New tests** only for behaviour someone could plausibly break on real use. No mutants by default: one only when
  a guard protects real behaviour and its ability to fail isn't plain from reading it. No tests that pin incidental
  figures (free bytes, counts, a demo's pixels). Cycle-record and measurement tests aren't guards: bring a change in
  one to the owner, plainly, once.
- Every tracked path must be in [`tools/test-map.txt`](tools/test-map.txt) (`test_test_map` fails otherwise), and
  every CTest entry needs a line in the labels table at the end of `test/host/CMakeLists.txt`.

## Releasing to the site

The website publishes this repository's web build, made from a commit on `main`: `tools/web_build.sh`, then the
page's Vite build. The published page's `version.txt` names that commit. Before staging: `tools/check.sh quick`, then
the e2e smoke set against staging. Production follows staging, and only on the owner's word. Pushes go to Gitea's
`origin`, never GitHub, which a daily job mirrors from Gitea.
