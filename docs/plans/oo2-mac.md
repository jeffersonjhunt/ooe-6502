# The real OO-2 in the Mac app: the plan

**Status: DRAFT for the owner (2026-12-06).** Each question below has a recommendation, marked PROPOSED. Nothing is
built until the owner decides; then each unit is its own branch, merged on the owner's word. Written from ooe-6502
main `cb9340a`, oodos main `f0cb684` (`oodos-2.1`), and the app built and run on the build Mac on 2026-12-06.

## The goal (the owner, 2026-12-05)

- The Mac app, One Off Emulator (`apps/mac`, OOE6502.app, `com.oneoffendeavors.ooe6502`), gets the real OO-2: a ROM
  kit and an OODOS card. It replaces the "OO-2 proof machine" that the File menu opens today.
- This comes after OODOS 2.0, in the same step as the website. The website's OO-2 page went live on 2026-12-05,
  with kit `oo2/0.9` and the OODOS 2.0 card, fetched from S3 and checked by its sha256
  ([oo2-web.md](oo2-web.md)).

## What the app does today

- **The OO-2 is the proof machine.** File ▸ OO-2 Proof Machine
  (`apps/mac/OneOffEmulator/OneOffEmulatorApp.swift:70`) opens `MachineChoice.oo2Proof`
  (`apps/mac/OneOffEmulator/Machines.swift:33-38`). That is three files in the bundle (`apps/mac/project.yml:35-40`):
  - `machines/oo2-proof/oo2-proof.machine`;
  - the proof ROM, `test/host/roms/oo2proof.rom`, opened as the file's flash image (the C API's `rom`);
  - its labels, `oo2proof.lbl`.

  The ROM runs milestones M1-M5's checks and prints "OO-2 Proof ROM (ooe-6502, M5)". It has no BIOS, no monitor, no
  boot from the SD card and no OODOS.
- **How a machine is picked:**
  - `MachineChoice.starting` (`Machines.swift:48-54`) is the OO-1 1.0 kit by default;
  - `OOE_MACHINE=oo2-proof` or a machine file's path picks another (the UI tests' seam);
  - File ▸ OO-1 1.0 Kit, OO-2 Proof Machine, and Open Machine File… (⇧⌘O) switch machines.
  - `Emulator.switchMachine` (`Machines.swift:61-72`) writes back the card and the disks first, then
    `Emulator.open` (`apps/mac/OneOffEmulator/Emulator.swift:160-205`) makes a new Session through `ooe_open()`,
    with the power on.
- **What is already 65816-aware** (stage 3 and C API 0.4.0):
  - the debugger's CPU tab: C X Y S D DBR PBR P E, PBR:PC, a disassembly at the CPU's widths with 24-bit labels;
  - Memory by 24-bit addresses;
  - Halt, Step and Run on the Console card's HALT switch.
- **What is still 20-bit or the OO-1's:**
  - The front panel (`apps/mac/OneOffEmulator/Panel.swift:157,173,218`) has 20 switches and lamps. `ooe_lights()`
    gives only `OOE_LIGHTS` = 32 (A0-A19, D0-D7 and four status lamps), so A20-A23 and TOPRAM aren't reachable.
  - The breakpoints are refused above `$FFFFF` (`apps/mac/Kit/Debugger.swift:74,104`). Since
    `Emulator.breakpointsHere` (`Emulator.swift:105`) is `hasPanel && !is65816`, they aren't written to the OO-2's
    card at all.
  - The trace row has no bank byte.
  - The Apple II menu is enabled wherever `ooe_apple_switches()` answers (`apps/mac/OneOffEmulator/AppleII.swift:54`),
    and the real OO-2's `Oo2Bridge` answers it (`components/session/include/session.h:387-392`). On the real OO-2
    the menu would be live, but Apple II mode there is unplanned on the Mac, as on the web (deferred).
  - SD Card from the Catalog… lists the OO-1's cards (`oo-1/catalogs/`), which can't boot the OO-2.
- **The real kit already runs in today's app.** On the build Mac, on 2026-12-06, the app built at `cb9340a` was started with
  `OOE_MACHINE=oo2/0.11/oo-2.machine` and `OOE_SD_IMAGE` set to the 2.1 card. The card was fetched from its public
  URL and both sums checked. The machine booted OODOS 2.1 to `SYSTEM:/>`:
  - "OODOS 2.1 build 19";
  - "ROM: BIOS 0.11";
  - the nine cards (USB `$B2`);
  - "SYSTEM.OOF mounted as SYSTEM:".

  The core, the C API, the screen, COM1 and the SD slot need no change for the OO-2 to run. This plan is the
  choosing, the card, and the 24-bit parts of the window. The one gap seen: Open Machine File… looks only for
  `oo-2.lbl` (`Machines.swift:41-44`), so the kit's labels, `bios.rom.lbl`, weren't loaded, and the window's title
  read "oo-2".
- **Screenshots** were taken on the build Mac (Screen Recording works over SSH there now: `xc-doctor`, 2026-12-06): the
  proof machine as File ▸ opens it today, and kit 0.11 with the 2.1 card at `SYSTEM:/>`. They aren't committed. They
  are the owner's to see on request; a picture for the books or the site is a separate choice.

## Questions for the owner

### 1. Which kit and card

- **(a) The website's:** kit `oo2/0.9` with the OODOS 2.0 card (`apps/web/ui/src/oo2-card.json`).
- **(b) The current:** kit `oo2/0.11` (BIOS 0.11, the USB card `$B2` with firmware 1.1) with the OODOS 2.1 card:
  - `https://assets.oneoffendeavors.com/oo-2/oodos/2.1/oodos2-2.1.img.gz`;
  - the image's sha256 `100935318adabbaf02b866ce83a593a206472af5883aa1ab839fc7a2d4a3850d` (17,237,504 bytes);
  - the gzip's sha256 `1f42c9c2e34eb2969257885205cbca24b8678a2cf93c7fe774280195570d5099` (116,942 bytes).

  Both sums were checked against the public file on 2026-12-06.

PROPOSED: **(b), kit `oo2/0.11` with the 2.1 card.**

- A native app has no reason to wait for the website's re-vendor. 2.1 is OODOS's current release (oodos
  `hw/future/release-2.1.md`).
- 0.11's USB firmware 1.1 has Caps Lock, which the window can show (question 4).
- It is the pair OODOS 2.1's suites run on, and it booted in the app unchanged (above).
- The cost is that the Mac and the website run different kits until the website is re-vendored. That re-vendor is the
  website's own unit (oo2-web.md, question 6: "a later kit is a re-vendor"), not this plan's.
- The Mac's card gets its own JSON file (unit M7), so the website's `oo2-card.json` stays as it is.

### 2. How the card gets in

- **(A) Fetched from S3 the first time the OO-2 opens, and checked.** It is kept in the support folder, and its
  changes are saved there.
- **(B) Bundled in the app.** It works offline from the first run. But the `.img.gz` would either be committed (against
  "binaries in S3"), or fetched by a build step on the Mac, which then needs the network to build. Every rebuild
  also carries an old card forward until someone bumps it.
- **(C) Both:** bundled, with a fresh copy offered from S3.

PROPOSED: **(A), fetched and checked, as the website does and as the app's catalog already does.**

- **Reused:** `Catalog.fetch`, `Catalog.sha256` and `Catalog.ungzip` (`apps/mac/Kit/Catalog.swift`), with a plain
  HTTPS GET and a generic User-Agent.
- **The check:** the gzip's sum is checked before anything is unzipped, then the image's, as `ui/sd-bar.ts`'s
  `fetchPublishedCard` does.
- **Where it goes:** the card is written to `~/Library/Application Support/One Off Emulator/Cards/oodos2-2.1.img`
  (the catalog's folder) and goes in from there, so `SdFile`'s saves work as for any card.
- **Next time:** the OO-2 opens with that file, and its changes, with no fetch.
- **A fresh card:** Machine ▸ Fresh OODOS Card… fetches it again, after asking (as the catalog asks "that copy or a
  fresh one").
- **Offline, or a sum that doesn't match:** the slot stays empty and power-on reaches the ROM's monitor ("boot: SD:
  no card"). The window's subtitle says why, with no modal alert. Fresh OODOS Card… tries again.
- **The size:** 117 KB once. No binary goes in git.

### 3. Whether the proof machine goes or stays

PROPOSED: **it goes from the app, and stays in the repository.**

- **Gone from the app:**
  - File ▸ OO-2 Proof Machine becomes File ▸ OO-2;
  - its three files leave `project.yml`;
  - `OOE_MACHINE=oo2-proof` becomes `OOE_MACHINE=oo2`.

  The proof ROM has nothing for a user: no monitor, no OODOS.
- **Kept:** `machines/oo2-proof/` and `test/host/roms/oo2proof.*` stay where they are. `test_oo2_proof`,
  `test_capi`, `test_dpvideo` and `test_app_debug.py` use them.
- Anyone who wants the proof machine in the app can still open it with Open Machine File…, though the ROM isn't
  beside the file (the bundle supplied it), so that is a developer's path, not a menu item.
- **The tests:** the app's three proof tests (`OO2Tests.swift` and two in `OOEStage3UITests.swift`) move to the kit
  (question 5).

### 4. What the OO-2's window shows

Each part has a recommendation:

- **The screen, COM1, sound, power, Reset (START), the speeds:** as today. They already work (above). The speeds are
  the app's, as on the web: 1.02, 1.79 and 3.58 MHz, Native (10.23 MHz, from the machine file) and Max.
- **The title:** "One Off Emulator — OO-2". The subtitle gives the clock and the card, as now.
- **The front panel:** 24 switches and A0-A23, and the TOPRAM lamp (design.md, "Front Panel"; the web's W4). It needs
  `ooe_lights()`'s A20-A23 and TOPRAM, a C API addition (unit M6).
  - The switch register is already a `uint32_t` (`ooe_set_switches`), and the card's SWR is 24 bits.
  - The OO-1's panel stays at 20.
  - EXAM in the ROM's bank reads `$FF` (the ROM is the CPU card's, not on the backplane: the web's W6 correction),
    so the tests use RAM above the first megabyte.
- **The debugger, for the 65C816:**
  - The CPU and Memory tabs need no change.
  - **Breakpoints:** written to the OO-2's card at 24 bits (BPADDR is 24 bits on the Console card's revision 2,
    `console_card.h`). There is no `$FFFFF` limit and no bank 8 rule on the OO-2, and the OO-1's rules stay the
    OO-1's. `Debugger.swift` already writes three BPADDR bytes. Saved breakpoints are kept per machine (a
    UserDefaults key each).
  - **The trace:** shows `bb:aaaa`. It needs the bank in the trace's row, a C API addition (M6). The I/O is
    `$F80000-$F8FFFF` on the OO-2.
  - **Deferred:** a Devices tab (the web's `devices-oo2.ts`; the Mac has none for either machine yet).
- **The USB keyboard and Caps Lock:**
  - **Typing:** keys reach the USB card as on the OO-1 (`Kit/Keyboard.swift`).
  - **The light:** firmware 1.1 starts with Caps Lock on, so the window shows the machine's Caps Lock light, a small
    "CAPS" lamp in the toolbar beside the power. It is read from the card's lights (`UsbCard::leds()`, Caps Lock's from
    its state under FW_CAPS) through a C API addition, `ooe_usb_leds()` (M6). This is the machine's light, not the
    Mac's.
  - **The Mac's Caps Lock:** it reports a state, not a press (`Keyboard.swift:100-110`), so each change is one press
    and release, a toggle. The two can disagree (the Mac's off, the machine's on at power-up), and the lamp shows the
    machine's.
- **Break:** OODOS 2.x's Break is HID Pause (`0x48`), and a Mac keyboard has none.
  - Machine ▸ Break sends it, with ⌘. (the Mac's interrupt key; free in the app's menus today).
  - F15 sends it too, where a keyboard has F15: Pause on a PC keyboard under macOS.
  - Twice is the ROM's monitor.
- **The SD slot:**
  - The OO-2 opens with its card (question 2). Insert, Save (⌘S), Write-Protect, Eject and the two-second quiet save
    are as on the OO-1 (`Kit/SdFile.swift`).
  - The OO-1's card and the OO-2's are separate: switching machines already writes the card back and ejects it, and
    each machine's card goes back in when it is opened again.
  - **SD Card from the Catalog… is disabled on the OO-2:** the catalog is the OO-1's (`oo-1/catalogs/`), and an OO-1
    card can't boot it. An OO-2 catalog is deferred, as on the web.
- **Apple II mode:** the Apple II menu is disabled on the OO-2 (deferred, as on the web). The core has the mode
  (`Oo2Bridge`, `set_cartridge()` into flash pages 4-5); the Mac would need its own unit, and the owner's IIe ROM
  to test it.
- **Joysticks:** as today. The OO-2 has the VIA's ports. The USB card's four gamepads stay deferred (the README's "Not
  yet").
- **Saving the card elsewhere:** Machine ▸ Save SD Card As… (new, both machines) writes a copy. The web page's
  "Save" is a download; the Mac's card is already a file, so this is for keeping a copy.

### 5. The tests

Proportional and with no mutants: each test guards something a user would see break, and the proof machine's three
tests are replaced rather than added to.

- **Linux, `test_capi`:** the M6 additions.
  - `ooe_lights()` on the OO-2 carries A20-A23 and TOPRAM (an EXAM at `$123456`);
  - `ooe_usb_leds()` shows Caps Lock on after power-up on kit 0.11, and off after a Caps Lock press;
  - the trace's bank is the PBR on a ROM fetch.

  These are the gate's (`components/capi/` chooses `test_capi mac`).
- **Unit tests (OOEKitTests, Swift Testing, `swift test` and `xc-test`):**
  - `OO2Tests.swift`, moved to the kit:
    - kit 0.11 boots to its BIOS's banner on COM1 and a lit frame, with no card;
    - the 24-bit labels from `bios.rom.lbl` (`putc` resolves and is listed);
    - a step is one instruction.
  - `OO2CardTests.swift` (new):
    - the card's check passes on the right bytes;
    - it refuses a wrong gzip sum, a wrong image sum and a non-gzip, each with its words;
    - one case fetches the real card and boots it to `SYSTEM:/>`.

    That case needs the network, as the catalog's UI test does, and fails saying so, never skipping in silence.
  - The breakpoint rules: 24 bits on the OO-2, accepted above `$FFFFF`; the OO-1's unchanged.
- **UI tests (OOEUITests, XCUITest, the skill's macOS rules):** `OOEStage3UITests`' two proof tests become an
  `OOEOO2UITests.swift`:
  - File ▸ OO-2 opens to the title "One Off Emulator — OO-2". The card is fetched into a temporary `OOE_SUPPORT_DIR`,
    and the terminal reaches `SYSTEM:/>`. `VER` says "OODOS 2.1".
  - Break twice (Machine ▸ Break) reaches the monitor's `*`.
  - The debugger halts at a PBR:PC, steps one instruction, and a breakpoint at `putc` halts when a key is echoed.
  - The front panel shows 24 switches and A0-A23. DEP and EXAM at `$123456` are seen by the monitor.
  - The CAPS lamp is on after power-up and off after a Caps Lock key.
  - `MKDIR` on the card, then Eject: the card's file has changed.
  - The screenshot test (`TEST_RUNNER_OOE_SHOTS=1`) keeps the OO-2 at `SYSTEM:/>` and its debugger.
- **The gates:**
  - **On Linux,** `tools/check.sh changed main` for every unit. `apps/mac/` and `Package.swift` choose `mac`
    (`test_mac_sources`); `components/capi/` chooses `test_capi mac`.
  - **On the build Mac,** `xc-build --adhoc` and `xc-test --adhoc` (the whole scheme, about 50 tests), as stage 3 ran. Each
    app launched is stopped (`xc-run --stop`).
- **Measurements:** the OO-2's emulated MHz on the Mac is printed by the screenshot test, never asserted.

### 6. Which machine the app starts with

PROPOSED: **the OO-1, as now.**

- The OO-1 is the app's default (the README: "as ever"), and its UI tests start there.
- The other way is the machine last used (a UserDefaults key). That is a small addition, easily made later, so not
  part of this plan.

### 7. The C API's version

PROPOSED: **0.5.0, additions only** (as 0.2-0.4 were):

- `ooe_lights816()` with `OOE_LIGHTS_816` (37: the 32, then A20-A23 and TOPRAM). `ooe_lights()` itself is unchanged.
- `ooe_usb_leds()` (`UsbCard::leds()`: Num, Caps, Scroll).
- `ooe_trace_long()`, whose rows carry the bank. `ooe_trace()` and its row are unchanged.

`test_capi` holds them, and `tools/check_mac_sources.py` needs no change (no new source).

## The units

Each unit is one branch off main, in its own worktree, with the Linux gate and, for the Swift, the build Mac's build and
tests. Each is merged on the owner's word before the next starts.

### M6: C API 0.5.0 (branch `feat/capi-0.5`)

- **Files:**
  - `components/capi/include/ooe_c.h`, `components/capi/ooe_c.cpp`: the three calls (question 7);
  - `test/host/test_capi.cpp`: their cases;
  - `apps/mac/Kit/Machine.swift`: Swift over them (`lights816()`, `usbLeds`, `traceLong()`).
- **Tests:** `test_capi` on Linux, and a build with `xc-test` on the build Mac (no app change yet).
- **Risk:** low. Additions only, and no call that exists changes.

### M7: the kit and the card (branch `feat/mac-oo2`)

- **Files:**
  - **The bundle:** `apps/mac/project.yml` adds `oo2/0.11` as a folder resource (as `oo1/1.0` is), named `oo2-0.11`
    in the bundle, and the proof machine's three files are dropped.
  - **The card:** `apps/mac/OneOffEmulator/oo2-card.json` (new, in the bundle) has the URL and both sums, in the
    shape of the website's.
  - **The fetch:** `apps/mac/Kit/OO2Card.swift` (new) fetches the card, checks both sums and unzips it, on
    `Catalog`'s calls.
  - **The machines:** `Machines.swift` gets `MachineChoice.oo2` (the kit's file, `bios.rom.lbl` as its symbols, the
    title "OO-2"); `OOE_MACHINE=oo2`; and `.file()` also finds `bios.rom.lbl` beside a machine file.
  - **The emulator:** `Emulator.swift`, `OneOffEmulatorApp.swift`:
    - the card in at open;
    - Fresh OODOS Card…;
    - the subtitle's words when the card can't be had;
    - the catalog's SD item and the Apple II menu disabled on the OO-2.
  - `apps/mac/README.md`.
  - `tools/fetch_oo2_card.py` is not needed: the Swift tests use the app's own fetch. Its `str | None` also needs
    Python 3.10, and the Mac's stock `python3` is 3.9.
- **Tests:**
  - `OO2Tests.swift` moved to the kit;
  - `OO2CardTests.swift`;
  - the File ▸ OO-2 UI test to `SYSTEM:/>` and `VER`;
  - Break isn't here yet (M8).
- **Risk:** low to medium. The first run needs the network; the subtitle and the monitor say so when it isn't there.

### M8: the window's 24-bit parts and the keyboard (branch `feat/mac-oo2-window`)

- **Files:**
  - `Panel.swift`: 24 switches and lamps, and TOPRAM on the OO-2;
  - `Debugger.swift`, `DebuggerView.swift`: 24-bit breakpoints written on the OO-2 (`breakpointsHere` without
    `!is65816`), per-machine saved breakpoints, and the trace's bank;
  - `OneOffEmulatorApp.swift`, `ScreenView.swift`: the CAPS lamp; Machine ▸ Break (⌘.); Save SD Card As…;
  - `Kit/Keyboard.swift`: F15 to Pause;
  - the README.
- **Tests:** the rest of question 5's UI tests (Break, the debugger, the panel, CAPS, the card saved), and the
  breakpoint unit tests.
- **Risk:** medium. The panel and the debugger are shared with the OO-1, so the OO-1's UI tests, unedited, are the
  guard, as on the web.

## Deferred

Each is an addition after this plan, not built:

- **Apple IIe mode on the OO-2.** The core has it; the app would need the menu on the OO-2 and the owner's IIe ROM to
  test.
- **An OO-2 catalog of cards.** It needs `oo-2/catalogs/` on the assets site first.
- **The USB card's four gamepads** to Mac game controllers.
- **A Devices tab** in the debugger, for either machine.
- **The website on kit 0.11 and the 2.1 card.** That is the website's own re-vendor unit, for the owner to call.
- **Starting with the machine last used** (question 6).

## Dropped

- **The proof machine in the app** (question 3). It stays in the repository for its suites.

## The owner's answers (2026-12-06)

"Merge the Mac plan and start M6": questions 1-7 as recommended.

1. Kit `oo2/0.11` with the OODOS 2.1 card, in the Mac app's own card JSON; the website stays on 0.9 until its own
   re-vendor.
2. The card fetched from S3 at first use, both sha256s checked, kept in Application Support; Machine ▸ Fresh OODOS
   Card… fetches it again; offline or a bad sum leaves the slot empty and says why.
3. The proof machine leaves the app and stays in the repository for its tests.
4. The OO-2's window as listed: the 24-bit panel and TOPRAM, 24-bit breakpoints and the trace's bank, the CAPS lamp,
   Break, Save SD Card As…; the catalog's SD cards and the Apple II menu disabled on the OO-2; the Devices tab and
   gamepads deferred.
5. The tests as listed, no mutants; the OO-1's UI tests unedited.
6. The OO-1 at launch, as now.
7. C API 0.5.0, additions only: `ooe_lights816()`, `ooe_usb_leds()`, `ooe_trace_long()`.

Units M6, M7 and M8 in that order, each a branch merged on the owner's word. M6 started 2026-12-06.

## The latest OODOS (the owner, 2026-12-09; branch `feat/mac-oo2-latest`)

After M8, on the owner's word that day:

1. **The latest OODOS 2.x, by a pointer.** `https://assets.oneoffendeavors.com/oo-2/oodos/latest.json`, in the
   shape of `oo2-card.json` with `version` and `kit`, names the newest card. At each open of the OO-2 the app reads
   it: the card it names goes in, kept or fetched and checked as a new file in `Cards/` (old cards stay, with their
   changes). Offline, or a pointer that can't be read or isn't a card's: the newest card kept for the app's kit,
   else the one `oo2-card.json` pins (now OODOS 2.4's). A pointer naming a kit the app hasn't got: the newest card
   for the app's own, and the subtitle says so. `oodos-v2-latest.img.gz` beside the pointer is for people, not the
   app. The pointer is written last in an OODOS release, after its card is uploaded and checked.
2. **The OO-2 at launch** (question 6's answer changed). File ▸ OO-1 1.0 Kit goes to the OO-1. The machine last
   used still isn't kept.
3. **Kit `oo2/0.12`** in the app, in place of 0.11 (which stays in the repository, frozen, for its suites).
4. **The File menu** names each kit's version: OO-2 0.12 Kit, OO-1 1.0 Kit.
