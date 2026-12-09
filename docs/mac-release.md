# The Mac app's release: One Off Emulator 1.0 as a download, and its point releases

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
  `LOGO-NOTICE.md`, which the app and the DMG carry). The asset catalog's `Assets.car` and `AppIcon.icns` are the
  only new files in Resources; the audit already allows them as Xcode's own.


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
- **Architectures:** universal, arm64 and x86_64. macOS 14 or later (the project's deployment target).
- **On the site:** one "Mac app" page, linked from both emulator pages (ooe-site, the next unit).
- **Contents:** the app as it is today, with the OO-2 on the OODOS 2.2 card. The deferred items come in point
  releases (below).
- **The icon:** 1.0 and 1.1 shipped with macOS's generic app icon, by decision (the owner, 2026-12-06). From 1.2 the
  app's icon is the OOE-6502 plate from the OOCS livery (`apps/mac/OneOffEmulator/Assets.xcassets`), all rights
  reserved like the logo (`LOGO-NOTICE.md`).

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
- **The notices,** in the app's Resources and in the DMG: `LICENSE` (MIT), `LOGO-NOTICE.md` (the logo, all rights
  reserved: the boot splash the app draws), `licenses/mos6502_LICENSE` (the CPU core's origin, MIT),
  `licenses/minimp3_LICENSE` (CC0), and the kits' own `LICENSE-CC-BY-SA-4.0.txt` (the font in the ROMs) and
  `LICENSE-gwbasic.txt`.
- **The DMG** (`OneOffEmulator-1.0.dmg`, HFS+, UDZO, volume "One Off Emulator 1.0"): `One Off Emulator.app`, an
  `Applications` link, `LICENSE.txt`, `LOGO-NOTICE.md`, and `Third-Party Notices/` (mos6502, minimp3, the font's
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
check but the signature's authority and timestamp. Then, where the fixtures are (not on the build Mac), the ROM
scan on the app, with the archive's dSYM (`OOE6502.xcarchive/dSYMs/OOE6502.app.dSYM/Contents/Resources/DWARF/OOE6502`)
copied beside it: `tools/release/mac-romscan.sh <folder holding OOE6502.app> <that DWARF file> test/host/fixtures`.

### The audit (`apps/mac/tools/check-release.sh`)

Fails the release on any of these:

- the version (`1.0`) and the build number archived;
- universal: `lipo -archs` on the executable, and every Mach-O in the bundle, both arm64 and x86_64;
- no path in the bundle naming fixtures; no ROM, card, disk, tune or archive (`.rom .bin .machine .sparse .img .dsk
  .woz .do .po .sid .gz .zip`) outside the two kit folders; Resources holding only the kits, the card's JSON and
  the notices (and Xcode's own);
- the kits: `Resources/1.0` and `Resources/0.12` identical to the checkout's `oo1/1.0` and `oo2/0.12`;
- `oo2-card.json` naming OODOS 2.4's card, for kit `oo2/0.12`;
- the notices in the app, and the DMG's exact contents, its LICENSE and LOGO-NOTICE as the checkout's;
- the signature: `codesign --verify --deep --strict`, the hardened runtime flag, no `get-task-allow`; for a release
  the authority "Developer ID Application: … (TEAM)" and a secure timestamp, on the app and on the DMG.

**The ROM scan** (`tools/release/mac-romscan.sh`): `tools/release/romscan.py --offsets` over the app against the
fixtures the web pages' scan takes (apple2e, disks, SIDs, rom_images), with the OO-2 kit's `bios.rom` as the control,
which must be found; it prints counts only. The first build (2026-12-06) matched at four kinds of place in the
executable, each a 64-80 byte run and none a ROM's code: computed tables and small constants. **The owner accepted
them on 2026-12-06**, as the site's `oo1.wasm` hit was accepted:

- `DiskImage::code62()`'s table, the Disk II's 6-and-2 disk bytes `$96-$FF`, which our code computes from the
  encoding's rules: the same hit the site's scan has always found in `oo1.wasm`;
- `Speed.allCases`, the speed menu's cases, and `Catalog`'s `roms`, its ROM slots: Swift constants of small integers
  among zeros;
- runs in `__LINKEDIT`, the linker's own tables (symbols, fixups, the signature).

They are accepted **by where they are, not by count**. `tools/release/mac-romscan-exempt.txt` lists the regions, each
with the decision and its date; `tools/release/mac_regions.py` finds them in each slice from the dSYM's symbol table
(a symbol runs to the next symbol in its section, and on over the zero bytes after it: zeros carry nothing, and a
window that starts in a small constant runs on into the zeroed slots after it, the runtime's caches) and from the
segment's place in the file. A match is accepted only when all 64 of its bytes lie inside one region; a match
anywhere else, in any file of the app, fails the scan. (1.0's; 1.1 has no static Speed list, and its lines are gone.) The Speed list is also outlined, byte for byte, in two more
places, the toolbar's speed picker (`ContentView`) and Machine ▸ Speed (`MachineCommands`); the list names them too,
as "the `Speed.allCases` constants" (confirmed by the owner, 2026-12-06). A symbol of the list missing
from a build fails the scan: the list follows the code, and a rename means looking again.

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
- **The build Mac:** macdev has no `api.env`, no signing keychain and no identity (checked 2026-12-06): Solitaire
  signs elsewhere. The signed steps run on whichever Mac has them, or macdev once it is given them.

## The S3 path (needs the owner's word)

`s3://assets.oneoffendeavors.com/ooe/mac/<version>/OneOffEmulator-<version>.dmg`, with
`OneOffEmulator-<version>.dmg.sha256` beside it (plain path, outside `oo-1/catalogs/`, as release binaries go).
Nothing is uploaded until the owner says so.

## The website page (ooe-site, the next unit)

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
