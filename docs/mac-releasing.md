# Releasing the Mac app

How the Mac app, One Off Emulator, is released: a universal, Developer ID-signed, notarized DMG on the assets site.
Each version's notes are on its Gitea release (tags `mac-<version>`) and in [CHANGELOG.md](../CHANGELOG.md); what is
still to come is on the OOCS board.

## The decisions (the owner, 2026-12-06)

- **Signing:** Developer ID, notarized by Apple, as a DMG. Not the Mac App Store.
- **Version:** 1.0 (`MARKETING_VERSION` in `apps/mac/project.yml`); the build number is the UTC time at archive
  (`yyyymmddHHMM`), as Solitaire's.
- **A pre-release's label** (the owner, 2026-12-11; oocs docs/releases.md, "Pre-release versions"): a build handed
  out before its release sets `OOE_PRERELEASE: "beta"` in `apps/mac/project.yml` (the Info.plist key
  `OOEPrerelease`). The window's title then says "One Off Emulator beta — OO-2" and the About panel "Version 1.3.1
  beta (<build>)"; main and the release leave it empty, and both read as before. The audit says which it is.
- **Architectures:** universal, arm64 and x86_64. macOS 14 or later (the project's deployment target).
- **On the site:** one "Mac app" page, linked from both emulator pages.
- **Contents (1.0):** the app as it was, with the OO-2 on the OODOS 2.2 card; what was deferred came in point
  releases or is on the OOCS board.
- **The icon:** 1.0 and 1.1 shipped with macOS's generic app icon, by decision (the owner, 2026-12-06). From 1.2 the
  app's icon is the OOE-6502 plate from the OOCS livery (`apps/mac/OneOffEmulator/Assets.xcassets`), all rights
  reserved like the logo (`TRADEMARKS.md`).

## What's bundled

- **The app** (`OOE6502.app`, shown and shipped as `One Off Emulator.app`; `com.oneoffendeavors.ooe6502`): the
  core, OOEKit and the SwiftUI app, one universal executable.
- **The kits:** the OO-1 1.0 kit (`oo1/1.0`, as the folder `1.0`) and the OO-2 0.17 kit (`oo2/0.17`, as `0.17`, from 1.8: the north bridge's revision 7, its multiply and divide unit; `oo2/0.16` in 1.7:
  bitmap 256's WIDE and BANK, and the dual-816 card's CPU 1, ooe-6502 issue 127; `oo2/0.14` in 1.6, `oo2/0.12` in 1.2
  to 1.5, `oo2/0.11` until 1.1),
  byte for byte as the repository holds them (`tools/check_kit.py` holds them to their MANIFESTs). Nothing else of
  `oo1/`, `oo2/`, `test/` or any fixtures folder; no Apple ROM (Apple II mode takes the owner's own, as ever).
- **The OODOS card isn't bundled:** the app runs the latest OODOS 2.x, which the pointer
  `https://assets.oneoffendeavors.com/oo-2/oodos/latest.json` names (apps/mac/README.md, "The OODOS card"), and
  `oo2-card.json` pins the card it falls back on, for the kit the app carries: from 1.8 OODOS 2.18's for kit `oo2/0.17`
  (`https://assets.oneoffendeavors.com/oo-2/oodos/2.18/oodos2-2.18.img.gz`); 1.7 pinned OODOS 2.16's for kit
  `oo2/0.16` (`https://assets.oneoffendeavors.com/oo-2/oodos/2.16/oodos2-2.16.img.gz`; 2.16 was never published,
  and since 2026-12-31 `latest.json` names OODOS 2.17 for kit `oo2/0.16`, which the app runs); 1.6 pinned OODOS 2.14's
  for kit `oo2/0.14` (oodos issue 183); 1.5 pinned OODOS 2.12's for kit `oo2/0.12`
  (`https://assets.oneoffendeavors.com/oo-2/oodos/2.12/oodos2-2.12.img.gz`, its gzip's and image's sha256s in the
  file). 1.4 pinned OODOS 2.8's, 1.2 to 1.3.1 OODOS 2.4's, and until 1.1 OODOS 2.2's, for kit `oo2/0.11`.
- **The notices,** in the app's Resources and in the DMG: `LICENSE` (MIT), `TRADEMARKS.md` (the names and logos
  are One Off Endeavors, LLC's trademarks; the logo, in the boot splash the app draws, and the icon are all rights
  reserved), `licenses/mos6502_LICENSE` (the CPU core's origin, MIT), `licenses/minimp3_LICENSE` (CC0), and the
  kits' own `LICENSE-CC-BY-SA-4.0.txt` (the font in the ROMs) and `LICENSE-gwbasic.txt`.
- **The About box** (NSHumanReadableCopyright, project.yml) carries the products' statement (oocs
  docs/licensing.md): the third-party components' own licences, the MIT License for the rest, and the trademarks.
  From 1.3 the standard panel shows it whole as its credits (they scroll), under the title One Off Emulator
  (CFBundleDisplayName); the bundle name, `OOE6502`, is the executable's. The support folder (`One Off Emulator`,
  named in the code) and the defaults (the bundle identifier's) don't depend on either name.
- **The DMG** (`OneOffEmulator-<version>.dmg`, HFS+, UDZO, volume "One Off Emulator <version>"): `One Off Emulator.app`, an
  `Applications` link, `LICENSE.txt`, `TRADEMARKS.md`, and `Third-Party Notices/` (mos6502, minimp3, the font's
  CC BY-SA 4.0, GW-BASIC's MIT).
- **Hardened runtime, no entitlements.** Not sandboxed (Developer ID doesn't need it). The app's network reads
  (the catalog, the OODOS card) need no entitlement outside the sandbox; it records no audio, loads no plug-ins and
  compiles no code but its Metal shader (the GPU's, which the runtime allows).

## Where it is built and tested (ooe-6502 issue 160)

- **The tests run on the fleet's Mac runner,** in a fresh macOS guest for each job: the workflow
  `.gitea/workflows/mac.yaml`, started with `forge.py gate start ooe-6502 --workflow mac.yaml` (apps/mac/README.md,
  "Testing"). Its default, `make -C apps/mac gate`, runs the app's tests and the OODOS card's checks, ad hoc. A
  guest has no signing identity and no secret, and is deleted after its job: nothing signed is made there.
- **The signed build is made on the Mac build host,** the Mac whose signing keychain holds the Developer ID
  identity and whose settings file holds the App Store Connect key: through the apple-xcodebuild skill's
  `xc-remote.py`, which sends the pushed release commit to a worktree beside the host's clone and runs the command
  there, under the host's lock. The fleet's environment sheet names the host and the tool's settings (`XC_HOST`,
  `XC_HOST_USER`, `XC_REMOTE_ROOT`, `XC_WHO`); nothing here does. A signed build is run on the owner's word.

      python3 $X/xc-remote.py --committed --fetch apps/mac/build/release/OneOffEmulator-<v>.dmg \
        --fetch apps/mac/build/release/OneOffEmulator-<v>.dmg.sha256 -- make -C apps/mac release
      python3 $X/xc-remote.py --clean       # when the branch is done: no worktree is left on the host

  The host's clone needs the team file, `.devteam`, at its root before its first signed build: that is the owner's
  to give. `xc-remote.py` links a clone's `.devteam` into the root of each run's worktree, not into `apps/mac`, and
  the Makefile reads `apps/mac/.devteam`, else the root's, so the command above needs no step of its own for it
  (ooe-6502 issue 171). That was chosen over a link made in the command because there is then nothing to remember
  at each release, and the same file serves a desk's `apps/mac/.devteam`; the root's signing files are gitignored,
  so the link leaves the checkout clean for `need-clean`. A UI test is not run on the host itself (it would take
  over its screen): the release's DMG, once uploaded as a candidate, is tested on the runner (below).
- **A beta's or a release's DMG in the runner** (oocs docs/releases.md, step 6): once it is on the assets site, a
  run with a command of its own fetches it by URL, checks its sum, and drives the app in it with the OODOS card's
  checks (`TEST_RUNNER_OOE_UI_APP`, below):

      forge.py gate start ooe-6502 --ref BRANCH --sha SHA --workflow mac.yaml \
        --cmd 'make -C apps/mac test-candidate DMG_URL=<the DMG on the assets site> DMG_SHA256=<its .sha256>'

  BRANCH and SHA are the commit the DMG was built from (a beta's `release/mac-<v>-uat`), so the checks are the ones
  that app was made with: main's checks can ask an older app for what it does not have yet (the 1.6 DMG under main's
  checks, 2026-12-31, failed each check it reached: the app 1.6 has no test state, `OOE_TEST_STATE`, which main's
  checks wait on). `CARD=` and `CARD_SHA256=` added to that command name a candidate card in place of the published
  pointer's. A run with `--cmd` is a try: it marks nothing, and its result is the run's.

## The release steps (`apps/mac/Makefile`, on the Mac build host)

From a clean detached checkout at the release commit (`xc-remote.py`'s worktree, removed after with `--clean`), in
`apps/mac`, with the team ID in `.devteam` (gitignored; `apps/mac/.devteam`, else the root's, where `xc-remote.py`
links the host clone's) and the Mac's `~/.config/appstoreconnect/api.env`. **The team ID stays out of every log**
(ooe-6502 issue 171): a recipe takes it from the environment, never in its text, so neither make's echo of a line
nor `make -n` shows it; the archive's and export's logs (xcodebuild prints its settings and the signing identity),
the audit's lines and `test-candidate`'s codesign lines go through `apps/mac/tools/hide-team.sh`, which writes
`<team>` in its place:

| Step | Target | What it does |
|---|---|---|
| 1 | `archive` | XcodeGen, then `xcodebuild archive`: Release, `generic/platform=macOS`, `ARCHS="arm64 x86_64"`, the hardened runtime, `CURRENT_PROJECT_VERSION` the UTC time; signed with the Developer ID identity (`EXPORT_SIGNING=manual`, the default) or the team (`automatic`). Refuses a checkout that isn't clean. |
| 2 | `export` | `xcodebuild -exportArchive`, `method developer-id`; then the audit on the exported app. |
| 3 | `dmg` | `hdiutil create` from the app, the link and the notices; `codesign --timestamp` the DMG with Developer ID. |
| 4 | `check` | The audit on the DMG and its app (`apps/mac/tools/check-release.sh --dmg`). |
| 5 | `notarize` | `xcrun notarytool submit --wait` with the API key; the notary's log kept beside it. |
| 6 | `staple` | `xcrun stapler staple` on the DMG. |
| 7 | `check-notarized` | `spctl -a -vv -t open --context context:primary-signature` on the DMG, `stapler validate`, and the app run from a quarantined copy (`xattr -w com.apple.quarantine`), then quit. |
| 8 | `sha256` | `OneOffEmulator-<version>.dmg.sha256` beside the DMG. |

`make release` runs 1-8. `make adhoc` runs 1, 3 and 4 ad-hoc signed (`SIGN=adhoc`): no Apple account, every
check but the signature's authority and timestamp.

### The audit (`apps/mac/tools/check-release.sh`)

Fails the release on any of these:

- the version (`project.yml`'s `MARKETING_VERSION`) and the build number archived;
- universal: `lipo -archs` on the executable, and every Mach-O in the bundle, both arm64 and x86_64;
- no path in the bundle naming fixtures; no ROM, card, disk, tune or archive (`.rom .bin .machine .sparse .img .dsk
  .woz .do .po .sid .gz .zip`) outside the two kit folders; Resources holding only the kits, the card's JSON,
  the notices and `en.lproj/InfoPlist.strings` (and Xcode's own);
- the kits: `Resources/1.0` and `Resources/0.17` identical to the checkout's `oo1/1.0` and `oo2/0.17`;
- `oo2-card.json` naming a card for kit `oo2/0.17`;
- the About box's statement (NSHumanReadableCopyright) naming the MIT License and One Off Endeavors, LLC's trademarks,
  and ending with its source; its title, CFBundleDisplayName, One Off Emulator; the menu bar's name, the localised
  CFBundleName and CFBundleDisplayName in `en.lproj/InfoPlist.strings`, One Off Emulator;
- the notices in the app, and the DMG's exact contents, its LICENSE and TRADEMARKS.md as the checkout's;
- the signature: `codesign --verify --deep --strict`, the hardened runtime flag, no `get-task-allow`; for a release
  the authority "Developer ID Application: … (TEAM)" and a secure timestamp, on the app and on the DMG.

**The ROM scan** (1.0 to 1.1: the app against the owner's ROMs, disks and tunes) was dropped on 2026-12-09, with the
web pages' (the owner: it protected against nothing, and only caused problems). The audit above is the release's check.

## Signing (what carries over from Solitaire, and what doesn't)

- **Carries over:** `api.env` (the key's ID, issuer and path; the signing keychain and its password file), the
  `UNLOCK` of the signing keychain in the build's own SSH session, `-allowProvisioningUpdates` with the key for
  automatic signing, the UTC build number, `archive`/`export` and a check script.
- **Doesn't:** Solitaire exports `app-store-connect` and signs "Apple Distribution"; this exports `developer-id`.
  An App Store Connect API key **can't use a cloud-managed Developer ID certificate** from `xcodebuild` (Apple DTS
  on the developer forums calls it a known bug; an Admin key's cloud Developer ID access is off), and `codesign`
  can't sign the DMG with one in any case. So the default is a **Developer ID Application certificate held in the
  signing keychain** (made from a CSR, as the skill's Apple Development identity was; only the Account Holder can
  create one), used for the app (`EXPORT_SIGNING=manual`: no provisioning profile, none needed without restricted
  entitlements) and the DMG. `notarytool` takes the same API key.
- **The Mac build host** holds `api.env`, the signing keychain and the Developer ID Application identity (the owner,
  2026-12-30); the signed steps run there through `xc-remote.py` ("Where it is built and tested", above). Its
  clone's `.devteam`, at its root, is the owner's to give before the first signed build. A Mac runner's guest never
  signs.

## An OODOS card in the real app (oocs docs/releases.md, step 6)

An OODOS release's candidate card is run in the app's window before it goes out: OODOS 2.6 passed every headless
suite and still misbehaved in the app 1.2 (the app read the USB card's mouse registers at the OO-1's addresses, so
on the OO-2 every point went to the picture's corner). `OOEOO2CardUITests` (`apps/mac/Tests/OOEUITests`) boots the
OO-2 on the card and drives EDIT, and BASIC when the card has it, with the Mac's own pointer and keys:

1. the OO-2's pointer follows the Mac's (hovered over three cells, it is drawn at each);
2. a click lands where the Mac's pointer is (on File the menu opens; in the text the cursor goes there);
3. Alt+F opens File, Escape closes it and a typed key lands, after the moves and after the click;
4. a click in the text doesn't redraw the screen (the menu bar and the status line stay as they were);
5. each typed key and cursor move is timed to the first screenshot showing it (the times are reported in the result,
   never held to a figure; a key that never shows fails);
6. with `BASIC.APP` on the card (OODOS 2.7 on): two lines typed, F5, a key back, then 1 to 4 again in BASIC;
7. ⌘F opens EDIT's Find (Settings ▸ Keyboard's Ctrl+F), and Escape closes it;
8. from OODOS 2.7, in EDIT and BASIC: two words typed, ⌘Z twice takes them back and ⇧⌘Z twice makes them again
   (Undo and Redo), and ⌘F finds the first line's word from the end, round the top, the status line saying so;
9. from the app 1.4, in EDIT: on a line of text ⌘→ and ⌘← move the cursor as End and Home do, ⌥→ and ⌥← a word
   right and back without lighting the menu bar, ⇧⌘→ selects as Shift+End does, and in a text longer than the
   window ⌘↑ and ⌘↓ move as Page Up and Page Down (each compared with the real key by the status line's Line and
   Col).
10. from the shell 8 (OODOS 2.8), at the shell's prompt on the OO-2's own keyboard: two commands typed, Up twice and
    Return runs the first again, Down at a half-typed line runs nothing, Left, Home, Right and End edit a line, Esc
    takes one back, and ^L and CLS leave the screen blank below its top row (what ran read from COM1's terminal, left
    open behind the machine's window; the screen from its picture); a card whose shell is before 8 skips it (the
    shell's version from VER: "the shell N" in its one line, from OODOS 2.9 its own line, "OOShell N").
11. ⌥⇧→ in EDIT's Compare (oodos `main` from ff0a75f, Compare's Copy to the right): two one-line files a word apart,
    made at the shell, compared side by side; with Settings ▸ Keyboard's defaults ⌥⇧→ (Alt+Shift+→) copies the
    left window's line over the right's, the menu bar shut; with ⌥⇧→ set to Ctrl+Shift+→ in the pane, it selects a
    word in the left window and the right one stays as it was. A card whose EDIT has no Compare skips it.
12. Shift with the arrows marks text in EDIT (ooe-6502 issue 19): Shift held over three presses of → and of ←, and
    Shift with a single →, each mark typed over (it is replaced, and the rest of the line stays where it was);
    Shift+Home from a line's end selects it as ⇧⌘← does.
13. From OODOS 2.14, a program's debug lines in the Debug window, not in COM1's (ooe-6502 issue 63): on a card with
    DBGT (oodos's test card `dbgcard.img`), `dbgt levels` at COM1's shell puts a line at each level in the Debug
    window, and none, nor a marker, in COM1's terminal. A card without DBGT skips it.
14. From OODOS 2.14, the COM1 Terminal (ooe-6502 issue 64): MODE on COM1 gives the window's size (its title's) and
    UTF-8; the status bar says UTF-8, 16 colours and the mouse off; EDIT on COM1 takes the second screen (the status
    bar: the program, by the name OODOS gives it, or else a full-screen program, has COM1, the mouse on); Send Break
    (⌘.) ends it, the shell saying so and the first screen back; ⌘. at the prompt gives a new prompt. A card whose
    MODE gives no size skips it.
15. At 800 x 600 (ooe-6502 issue 175): MODE 1 typed at the shell's prompt on the picture, then EDIT; the Mac's pointer
    hovered at the picture's middle, near each corner and at two more pixels (the picture where the Integer scaling
    puts it) is given the USB card at that pixel, in the card's units (the pixel scaled to MAXX and MAXY), exactly.

Each failure says its check's number; the screenshots of every step, and each check's findings as text, are the
result bundle's attachments. On the Mac runner, from a pushed branch of the app to test (`main`, or the release's
commit), with the candidate's URL and its sha256 (the `.sha256` beside it):

    forge.py gate start ooe-6502 --ref BRANCH --sha SHA --workflow mac.yaml \
      --cmd 'make -C apps/mac test-card CARD=<the candidate card URL> CARD_SHA256=<its sha256>'

The Mac workflow's default command runs the same checks on the card the published pointer names. Each check's
findings are printed to the job's log too; the screenshots stay in the guest's result bundle, which is deleted
with the guest. At a desk with a Mac of one's own, the same `make test-card CARD=... CARD_SHA256=...` in
`apps/mac` keeps them (`apps/mac/build/test/card.xcresult`; `xcrun xcresulttool export attachments`).

- `OOE_UI_CARD` (`CARD=` of the Makefile) is a path or a URL (`file:` or `https:`) of the card, `.img` or `.img.gz`; the test checks the sum,
  unzips a gzip, and puts a copy in, so the file named is never written. Without it the card is the one the app opens
  with for a person, the published pointer's (else the app's own pin, OODOS 2.18's from 1.8): that run needs the network.
- `TEST_RUNNER_OOE_UI_APP=/path/to/One\ Off\ Emulator.app` (`UI_APP=` of the Makefile; `make test-candidate` sets
  it to the app of the DMG it fetched) drives that app in place of the one built (the release people have), with
  the same tests.
- The scheme `OODOSCard` runs only these tests, on a Release build, as people have the app: under a Debug core the
  OO-2 runs too slowly for them (keys lag by seconds and some are lost), so the app's own scheme leaves them out.
- Run against the app 1.2 (which read the USB card's mouse registers at the OO-1's addresses), the checks fail and
  say so. With OODOS 2.6.1's candidate card (2026-12-10): 1 (the OO-2's pointer stays where it was), 2 (a click on
  File opens nothing, and a key typed after a click in the text lands at the old cursor), 4 (a click in the text
  redraws the menu bar and the status line) and 7 (1.2 has no Settings ▸ Keyboard); 3 passed there (Alt+F, Escape
  and a typed key worked after the click) and 5 within its limit. The 1.3 candidate passed 1 to 5 and 7 on the same
  card (6 skipped: 2.6.1 has no BASIC.APP).
- The Mac app is stopped when the tests end (XCUITest terminates it).

## The S3 path (needs the owner's word)

`s3://assets.oneoffendeavors.com/ooe/mac/<version>/OneOffEmulator-<version>.dmg`, with
`OneOffEmulator-<version>.dmg.sha256` beside it (plain path, outside `oo-1/catalogs/`, as release binaries go).
Nothing is uploaded until the owner says so.
