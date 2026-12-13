# The Mac app's release: One Off Emulator 1.0 as a download, and its point releases

## 1.4: Command- and Option-arrows, Option-Shift-arrows for Compare, the pointer on entry, OODOS 2.8's card (the owner, 2026-12-12)

The owner accepted OODOS 2.8 (beta build 55 and the merges after it) on 2026-12-12, with the Mac app 1.4's beta, and
asked for the release to be prepared. The release is prepared on `release/mac-1.4`, from `main` at c736636, as 1.3.1's
was: the version 1.4, no pre-release label (`OOE_PRERELEASE` empty, as on `main`), so the window reads "One Off
Emulator — OO-2" and the About panel "Version 1.4 (<build>)". **It goes with OODOS 2.8**, whose release it
accompanies. Released on the owner's word only, beside OODOS 2.8.

**Released 2026-12-13, on the owner's word, with OODOS 2.8:** `https://assets.oneoffendeavors.com/ooe/mac/1.4/OneOffEmulator-1.4.dmg`
(build 202612130245, Developer ID signed, notarized and stapled; SHA-256
`6ec3915d3735ea846541e4fcd9975b7be19f78484976a08f423b0671e6220b86`, its `.sha256` beside it), fetched back and checked.
Once 2.8's card was in its release folder, the app's own tests ran again on the Mac from this branch: 91 of 93
passed, 2 skipped as before, none failed (the five that fetch the card it falls back on, which had failed only
because that card wasn't uploaded yet, now pass).

- **The card it falls back on is OODOS 2.8's** (`OneOffEmulator/oo2-card.json`: `oo-2/oodos/2.8/oodos2-2.8.img.gz`
  and its two sha256s; 1.2 to 1.3.1 named 2.4's). The app opens with the card `latest.json` names, as before; this
  one goes in only offline, or with a bad pointer, and no card kept for the kit. **That URL is there only once
  OODOS 2.8 is uploaded at its release**: until then a fallback fetch, and the tests that fetch the app's own card
  (`OO2CardTests`' real card, `OOEOO2UITests`' launch and MKDIR cases), fail, saying the card couldn't be fetched.
  The release check (`tools/check-release.sh`) names 2.8's card. The website's card (`apps/web/ui/src/oo2-card.json`)
  isn't changed here: the site follows the release on its own.
- **Command- and Option-arrows as the keys a Mac keyboard lacks** (`feat/mac-arrow-keys`; the owner, 2026-12-11):
  while the machine's screen has the keys, ⌘← goes as Home, ⌘→ as End, ⌘↑ as Page Up, ⌘↓ as Page Down, and ⌥← and
  ⌥→ as Ctrl+← and Ctrl+→ (a word left and right in EDIT); with Shift held, Shift goes too (⇧⌘← is Shift+Home,
  selecting in EDIT). Each is a switch in Settings ▸ Keyboard, all on by default (the owner's choice), whose help
  notes that on a Mac ⌘↑ and ⌘↓ usually mean the top and bottom of a document and fn+↑ and fn+↓ are Page Up and
  Page Down. The real Home, End and Page keys are as before; the debugger keeps its ⌘↓ (Step) in its own window.
  The card's UI tests gain check 9 (below).
- **⌥⇧← and ⌥⇧→ on their own** (`feat/option-shift-arrows`; the owner, 2026-12-12): Settings ▸ Keyboard maps them
  apart from ⌥← and ⌥→: Alt+Shift with the arrow by default, as on a PC keyboard, so EDIT's and Basic's Compare copy
  to the left and right; or Ctrl+Shift with the arrow, to select a word. The card's UI tests gain check 11 (below).
- **The OO-2's pointer follows a single move onto the picture** (`fix/mac-ui-basic-pointer`): the point that brings
  the Mac's pointer onto the machine's picture (its `mouseEntered`) now reaches the USB card, where 1.3.1 waited for
  the next move; this was the Basic pointer test's flake (4 of 10 runs failed before, none of 15 after).
- **The card's UI tests gain check 10** (`test/mac-ui-shell-keys-10`): the OODOS 2.8 shell's history, line editing,
  Esc, Ctrl+L and CLS in the real app; and check 8 (`test/mac-ui-oodos-2.7`): Undo, Redo and Find round the top.
- Nothing else changed from 1.3.1: the kits (`oo1/1.0`, `oo2/0.12`) and the `latest.json` pointer it reads are
  1.3.1's.

## 1.3.1: Caps Lock after a program sets it, and a pre-release's label (the owner, 2026-12-11)

The owner accepted 1.3.1's beta (build 202612111911, from `release/mac-1.3.1-uat` 3bc31df) with OODOS 2.7 beta build
48 on 2026-12-11 ("looks good"). The release is prepared on `release/mac-1.3.1`, from that branch, with the label
taken off: the app is the accepted beta's but for `OOE_PRERELEASE`, empty again. Its window reads "One Off Emulator —
OO-2" and its About panel "Version 1.3.1 (<build>)". **It goes with OODOS 2.7**, whose release it accompanies: 2.7's
Basic turns the card's Caps Lock on as it starts, which 1.3 left out of step with the Mac's. Released on the owner's
word only, beside OODOS 2.7.

- **The OO-2's Caps Lock follows the Mac's at every frame** (`fix/mac-caps-lock`): in 1.3, OOBASIC turning the card's
  Caps Lock on as it starts (Basic's F5, or OOBASIC itself) left the lamp lit and typing in capitals with the Mac's
  off, and the Mac's key then seemed to do nothing. Now whatever turns the machine's is put back to the Mac's at the
  next frame.
- **A pre-release's label** (`feat/mac-prerelease-label`; oocs docs/releases.md, "Pre-release versions"): a build
  handed out before its release sets `OOE_PRERELEASE` in `apps/mac/project.yml` ("beta"), and says so in the window's
  title ("One Off Emulator beta — OO-2") and the About panel ("Version 1.3.1 beta (<build>)"); `main` and a release
  leave it empty and read as before. The audit says which a build is, and the About box's UI test reads its version
  line, "beta" in it exactly when the label is set. 1.3.1's beta was the first build to carry it.
- Nothing else changed from 1.3: the kits (`oo1/1.0`, `oo2/0.12`), the card it falls back on (OODOS 2.4's) and the
  `latest.json` pointer it reads are 1.3's.

## 1.3: the OO-2's mouse, Command shortcuts as Control keys, the trademarks (the owner, 2026-12-10)

The owner approved a 1.3 candidate on 2026-12-10. Built on `release/mac-1.3`, from `main` at 0604587 (with
`fix/mac-oo2-mouse`, `feat/mac-cmd-keys`, `docs/trademarks` and the USB mouse fixes merged). A candidate: it goes to
the owner to try before release, which waits for the owner's word.

- **The OO-2's mouse works** (C API 0.7.0, `ooe_usb_mouse_mode`): 1.2 read the USB card's mouse mode and limits at
  the OO-1's addresses, so on the OO-2 every point went to the picture's corner. Now EDIT's pointer follows the
  Mac's, a click lands where it is, and Alt+F and typed keys work after a click. The core's USB mouse also moves a
  program in relative mode, and holds a button change until the machine has read the last, so quick clicks aren't
  lost.
- **Command shortcuts as Control keys** (Settings ▸ Keyboard, ⌘,): ⌘Z, ⇧⌘Z and ⌘Y, ⌘X, ⌘C, ⌘V, ⌘A, ⌘F and ⌘N reach
  the machine as Ctrl+Z, Ctrl+Y, Ctrl+X and so on (EDIT's and the BASIC IDE's Undo, Redo, Cut, Copy, Paste, Find
  and New), only while the machine's screen has the keys. A master switch, a switch per shortcut and the Control
  key each sends; the app's own shortcuts (⌘S, ⌘O, ⌘E, ⌘., ⌘, and the Mac's) win and aren't offered.
- **The trademarks:** the About box carries the products' statement (oocs docs/licensing.md: the MIT License, and
  the OOCS names and logos as One Off Endeavors, LLC's trademarks), which the audit checks; `TRADEMARKS.md` replaces
  `LOGO-NOTICE.md` in the app and the DMG.
- **The OO-2's Caps Lock follows the Mac's:** its USB card's is on from power-up (the hardware's), and 1.2 and the
  first 1.3 candidate sent each change of the Mac's key as a press, so the two started apart and stayed apart (the
  owner: Caps Lock on in the Mac and off in the emulator). Now one press goes only when the card's light differs
  from the Mac's Caps Lock: at power on and START, when the screen takes the keys and when the Mac's key changes.
  With the Mac's off, the CAPS lamp is dark and typing is lowercase. The OO-1's card has no light to compare: there
  the key turns it over, as before.
- **The About box** is titled One Off Emulator and shows the statement whole, its source a link. The first 1.3
  candidate (build 202612110227), as 1.2, was titled OOE6502 (the bundle name) and cut the statement off after
  "trademarks of One Off Endeavors, LLC,": the standard panel gives its copyright line a fixed space. The panel now
  takes the display name as its title and the statement as its credits, which scroll; the bundle name stays.
- **The menu bar names the app One Off Emulator:** the app menu's title read OOE6502 in 1.2 and the first two 1.3
  candidates (builds 202612110227 and 202612110338), from the bundle name Xcode generates from `PRODUCT_NAME`, which a
  partial Info.plist can't override. `en.lproj/InfoPlist.strings` now gives the localised `CFBundleName` and
  `CFBundleDisplayName`, One Off Emulator, which macOS shows in the menu bar and the Finder. The product, the
  executable and the bundle identifier (the settings' domain) stay as they were, so nothing a person saved moves. The
  audit checks the strings file and allows nothing else in `en.lproj`; a UI test reads the title from the menu bar.
  The third candidate (build 202612110355) shows One Off Emulator there on macOS 27, notarized.
- **Step 6 for an OODOS card** (oocs docs/releases.md): the `OODOSCard` scheme and `OOEOO2CardUITests`, below,
  "An OODOS card in the real app". Not in the app; how a release checks a card in it.

## 1.2: the OO-2 at launch, the latest OODOS, Step on an idle machine, its own icon (the owner, 2026-12-09)

The owner's word, 2026-12-09: "prepare the 1.2 release". Built on `release/mac-1.2`, from `main` with
`feat/mac-oo2-latest` and `feat/livery-icons` merged.

- **The OO-2 at launch**, kit `oo2/0.12` (in place of 0.11), every time: File ▸ OO-1 1.0 Kit opens the OO-1,
  File ▸ OO-2 0.12 Kit goes back (README.md).
- **The latest OODOS 2.x** by the pointer `oo-2/oodos/latest.json` on the assets site (`version`, `kit`, `url` and
  the two sha256s, `oo2-card.json`'s shape): fetched and checked as a new file in `Cards/`, older cards kept as they
  were. Offline, or a bad pointer, or one for another kit: the newest card kept for the kit, else the app's own,
  OODOS 2.4's. Until the pointer is uploaded (a step of its own, on the owner's word) the app runs 2.4.
- **Step on an idle machine:** an idle OODOS 2.3 or later waits in `WAI`, and the debugger's Step used to leave it
  there. A step granted to a waiting CPU now runs until an interrupt ends the wait, then stops on the next
  instruction (the owner's option (a)). The web page runs the same loop.
- **Its own icon:** the OOE-6502 plate from the OOCS livery, in place of macOS's generic icon (all rights reserved:
  `LOGO-NOTICE.md`, now `TRADEMARKS.md`, which the app and the DMG carry). The asset catalog's `Assets.car` and
  `AppIcon.icns` are the only new files in Resources; the audit already allows them as Xcode's own.


The owner's word, 2026-12-07: "do the mac app 1.1, drop 1.79 and 3.58 MHz". Built on `feat/speeds-1.1`.

- **Each machine says its speeds.** A machine file may have a `speeds` line beside its `clock` lines
  (`components/machine/include/machine.h`): `speeds ENTRY...`, at most once, each entry `native` (the machine's
  own clock, its `clock cpu`), `max` (unthrottled) or a fixed clock in whole Hz (1-4294967294), in the order the
  menu shows them; `native` is required and no entry repeats. The loader refuses anything else, naming the line.
- **The default** for a file without the line is **1.02 MHz (1,020,484 Hz, the Apple II's), Native and Max**:
  the owner's decision for today's kits, so the released kits (`oo1/1.0`, `oo2/0.11`) don't change. 1.79 and
  3.58 MHz are dropped. The OO-1 offers 1.02 MHz, Native (8.18 MHz) and Max; the OO-2 1.02 MHz, Native
  (10.23 MHz) and Max.
- **The C API** (0.6.0): `ooe_speeds(m, out, max)`, each entry a clock in Hz, `OOE_SPEED_NATIVE` or
  `OOE_SPEED_MAX`. The page's bindings have `speeds()` (Hz, `"native"`, `"max"`).
- **The Mac app:** Machine ▸ Clock and the toolbar's picker are built from the open machine's list (OOEKit's
  `Speed`). The pick is kept when the machine changes if the new one offers it, else it is Native. (The app has
  never saved its speed between launches: each starts at Native, as 1.0 did.)
- **The WebUI** (not deployed: the site's emulator is a separate step, on the owner's word): the toolbar's clock
  buttons from the same list; a saved speed no longer offered (1.79 or 3.58 MHz) runs at Native.
- **Later kits** may add the line; none needs to while the default is what the owner wants. The OO-1's would be
  `speeds 1020484 native max` in `backplane.machine`, the OO-2's the same in `oo-2.machine` (the oo-2 repository's
  kit, a new kit version).
- **The ROM scan:** 1.0 matched in six regions (44 windows, 13 fixture pairs); 1.1's ad-hoc build in three
  (20 windows, 9 pairs): the Speed list's three regions (`Speed.allCases` and its two outlined copies, 24 windows)
  are gone with the static list, and the other three (`code62()`'s table 4, `CatalogSlot.roms` 6, `__LINKEDIT`
  10) are as they were. Nothing new matches. The three Speed lines are dropped from
  `tools/release/mac-romscan-exempt.txt`, which fails on a symbol it names that a build hasn't.


**Status (2026-12-06):** the tooling, the version, the card and the audit are built on `feat/mac-release`; an ad-hoc
universal build passes the audit's non-signature checks. Nothing is signed with Developer ID, notarized or uploaded:
those steps change the owner's Apple account or publish, and wait for the owner (below, "Waiting for the owner").

## The decisions (the owner, 2026-12-06)

- **Signing:** Developer ID, notarized by Apple, as a DMG. Not the Mac App Store.
- **Version:** 1.0 (`MARKETING_VERSION` in `apps/mac/project.yml`); the build number is the UTC time at archive
  (`yyyymmddHHMM`), as Solitaire's.
- **A pre-release's label** (the owner, 2026-12-11; oocs docs/releases.md, "Pre-release versions"): a build handed
  out before its release sets `OOE_PRERELEASE: "beta"` in `apps/mac/project.yml` (the Info.plist key
  `OOEPrerelease`). The window's title then says "One Off Emulator beta — OO-2" and the About panel "Version 1.3.1
  beta (<build>)"; main and the release leave it empty, and both read as before. The audit says which it is.
- **Architectures:** universal, arm64 and x86_64. macOS 14 or later (the project's deployment target).
- **On the site:** one "Mac app" page, linked from both emulator pages (the next unit).
- **Contents:** the app as it is today, with the OO-2 on the OODOS 2.2 card. The deferred items come in point
  releases (below).
- **The icon:** 1.0 and 1.1 shipped with macOS's generic app icon, by decision (the owner, 2026-12-06). From 1.2 the
  app's icon is the OOE-6502 plate from the OOCS livery (`apps/mac/OneOffEmulator/Assets.xcassets`), all rights
  reserved like the logo (`TRADEMARKS.md`).

## What's bundled

- **The app** (`OOE6502.app`, shown and shipped as `One Off Emulator.app`; `com.oneoffendeavors.ooe6502`): the
  core, OOEKit and the SwiftUI app, one universal executable.
- **The kits:** the OO-1 1.0 kit (`oo1/1.0`, as the folder `1.0`) and the OO-2 0.12 kit (`oo2/0.12`, as `0.12`;
  `oo2/0.11` until 1.1),
  byte for byte as the repository holds them (`tools/check_kit.py` holds them to their MANIFESTs). Nothing else of
  `oo1/`, `oo2/`, `test/` or any fixtures folder; no Apple ROM (Apple II mode takes the owner's own, as ever).
- **The OODOS card isn't bundled:** the app runs the latest OODOS 2.x, which the pointer
  `https://assets.oneoffendeavors.com/oo-2/oodos/latest.json` names (apps/mac/README.md, "The OODOS card"), and
  `oo2-card.json` pins the card it falls back on, OODOS 2.4's for kit `oo2/0.12`
  (`https://assets.oneoffendeavors.com/oo-2/oodos/2.4/oodos2-2.4.img.gz`, gzip sha256 `ed8b3f45…12ebd7d3`, image
  sha256 `7ac44033…5de54487`; both checked against the published file on 2026-12-09). Until 1.1 it pinned OODOS
  2.2's, for kit `oo2/0.11`.
- **The notices,** in the app's Resources and in the DMG: `LICENSE` (MIT), `TRADEMARKS.md` (the names and logos
  are One Off Endeavors, LLC's trademarks; the logo, in the boot splash the app draws, and the icon are all rights
  reserved), `licenses/mos6502_LICENSE` (the CPU core's origin, MIT), `licenses/minimp3_LICENSE` (CC0), and the
  kits' own `LICENSE-CC-BY-SA-4.0.txt` (the font in the ROMs) and `LICENSE-gwbasic.txt`.
- **The About box** (NSHumanReadableCopyright, project.yml) carries the products' statement (oocs
  docs/licensing.md): the third-party components' own licences, the MIT License for the rest, and the trademarks.
  From 1.3 the standard panel shows it whole as its credits (they scroll), under the title One Off Emulator
  (CFBundleDisplayName); the bundle name, `OOE6502`, is the executable's. The support folder (`One Off Emulator`,
  named in the code) and the defaults (the bundle identifier's) don't depend on either name.
- **The DMG** (`OneOffEmulator-1.0.dmg`, HFS+, UDZO, volume "One Off Emulator 1.0"): `One Off Emulator.app`, an
  `Applications` link, `LICENSE.txt`, `TRADEMARKS.md`, and `Third-Party Notices/` (mos6502, minimp3, the font's
  CC BY-SA 4.0, GW-BASIC's MIT).
- **Hardened runtime, no entitlements.** Not sandboxed (Developer ID doesn't need it). The app's network reads
  (the catalog, the OODOS card) need no entitlement outside the sandbox; it records no audio, loads no plug-ins and
  compiles no code but its Metal shader (the GPU's, which the runtime allows).

## The release steps (`apps/mac/Makefile`, on a Mac)

From a clean detached checkout at the release commit (a clone or worktree of its own, removed after), in
`apps/mac`, with the team ID in `.devteam` (gitignored) and the Mac's `~/.config/appstoreconnect/api.env`:

| Step | Target | What it does |
|---|---|---|
| 1 | `archive` | XcodeGen, then `xcodebuild archive`: Release, `generic/platform=macOS`, `ARCHS="arm64 x86_64"`, the hardened runtime, `CURRENT_PROJECT_VERSION` the UTC time; signed with the Developer ID identity (`EXPORT_SIGNING=manual`, the default) or the team (`automatic`). Refuses a checkout that isn't clean. |
| 2 | `export` | `xcodebuild -exportArchive`, `method developer-id`; then the audit on the exported app. |
| 3 | `dmg` | `hdiutil create` from the app, the link and the notices; `codesign --timestamp` the DMG with Developer ID. |
| 4 | `check` | The audit on the DMG and its app (`apps/mac/tools/check-release.sh --dmg`). |
| 5 | `notarize` | `xcrun notarytool submit --wait` with the API key; the notary's log kept beside it. |
| 6 | `staple` | `xcrun stapler staple` on the DMG. |
| 7 | `check-notarized` | `spctl -a -vv -t open --context context:primary-signature` on the DMG, `stapler validate`, and the app run from a quarantined copy (`xattr -w com.apple.quarantine`), then quit. |
| 8 | `sha256` | `OneOffEmulator-1.0.dmg.sha256` beside the DMG. |

`make release` runs 1-8. `make adhoc` runs 1, 3 and 4 ad-hoc signed (`SIGN=adhoc`): no Apple account, every
check but the signature's authority and timestamp.

### The audit (`apps/mac/tools/check-release.sh`)

Fails the release on any of these:

- the version (`1.0`) and the build number archived;
- universal: `lipo -archs` on the executable, and every Mach-O in the bundle, both arm64 and x86_64;
- no path in the bundle naming fixtures; no ROM, card, disk, tune or archive (`.rom .bin .machine .sparse .img .dsk
  .woz .do .po .sid .gz .zip`) outside the two kit folders; Resources holding only the kits, the card's JSON,
  the notices and `en.lproj/InfoPlist.strings` (and Xcode's own);
- the kits: `Resources/1.0` and `Resources/0.12` identical to the checkout's `oo1/1.0` and `oo2/0.12`;
- `oo2-card.json` naming OODOS 2.4's card, for kit `oo2/0.12`;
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
- **The build Mac:** it has no `api.env`, no signing keychain and no identity (checked 2026-12-06): Solitaire
  signs elsewhere. The signed steps run on whichever Mac has them, or the build Mac once it is given them.

## An OODOS card in the real app (oocs docs/releases.md, step 6)

An OODOS release's candidate card is run in the app's window before it goes out: OODOS 2.6 passed every headless
suite and still misbehaved in the app 1.2 (the app read the USB card's mouse registers at the OO-1's addresses, so
on the OO-2 every point went to the picture's corner). `OOEOO2CardUITests` (`apps/mac/Tests/OOEUITests`) boots the
OO-2 on the card and drives EDIT, and BASIC when the card has it, with the Mac's own pointer and keys:

1. the OO-2's pointer follows the Mac's (hovered over three cells, it is drawn at each);
2. a click lands where the Mac's pointer is (on File the menu opens; in the text the cursor goes there);
3. Alt+F opens File, Escape closes it and a typed key lands, after the moves and after the click;
4. a click in the text doesn't redraw the screen (the menu bar and the status line stay as they were);
5. each typed key and cursor move is timed to the first screenshot showing it, against a limit of 2.5 s that only
   catches gross regressions (the times are reported in the result, not pinned);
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
    open behind the machine's window; the screen from its picture); a card whose shell is before 8 skips it.
11. ⌥⇧→ in EDIT's Compare (oodos `main` from ff0a75f, Compare's Copy to the right): two one-line files a word apart,
    made at the shell, compared side by side; with Settings ▸ Keyboard's defaults ⌥⇧→ (Alt+Shift+→) copies the
    left window's line over the right's, the menu bar shut; with ⌥⇧→ set to Ctrl+Shift+→ in the pane, it selects a
    word in the left window and the right one stays as it was. A card whose EDIT has no Compare skips it.

Each failure says its check's number; the screenshots of every step, and each check's findings as text, are the
result bundle's attachments. On the build Mac, awake, unlocked and idle, from a checkout of the app to test
(`main`, or the release's commit), with the candidate's file and its sha256 (the `.sha256` beside it):

    TEST_RUNNER_OOE_UI_CARD=/path/to/oodos2-<v>.img.gz TEST_RUNNER_OOE_UI_CARD_SHA256=<that file's sha256> \
      python3 $X/xc-test.py --project-dir apps/mac --platform macos --adhoc --scheme OODOSCard
    xcrun xcresulttool export attachments --path apps/mac/build/xc/results/<newest>.xcresult --output-path <folder>

- `OOE_UI_CARD` is a path or a URL (`file:` or `https:`) of the card, `.img` or `.img.gz`; the test checks the sum,
  unzips a gzip, and puts a copy in, so the file named is never written. Without it the card is the one the app opens
  with for a person, the published pointer's (the app's own pin, OODOS 2.4, has no EDIT): that run needs the network.
- `TEST_RUNNER_OOE_UI_APP=/path/to/One\ Off\ Emulator.app` drives that app in place of the one built (the release
  people have), with the same tests.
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

## The website page (the next unit)

One "Mac app" page, linked from the OO-1's and the OO-2's emulator pages: what the app is, macOS 14 or later,
universal, the download link and its sha256, the notices, and how it differs from the web page (files, the serial
terminal, the debugger). No screenshot showing the splash or the logo.

## Deferred (point releases, not built)

- The OO-2 catalog of cards, the OO-2's gamepads, the debugger's Devices tab (the owner, 2026-12-06).
- An in-app update check, and Sparkle: deferred. 1.0 has none; a person gets a new version from the page.

## Waiting for the owner

1. A Developer ID Application certificate in the signing keychain of the build Mac (an Apple account change), or the
   word to try `EXPORT_SIGNING=automatic` (which may create a cloud-managed Developer ID certificate).
2. The S3 path.
3. Then `make release` (notarization is a submission to Apple), and the upload.
