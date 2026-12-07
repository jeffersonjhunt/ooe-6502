# The OO-1 on a Mac (stage 3)

A SwiftUI app that runs the OO-1 1.0 kit (`oo1/1.0`) on ooe-6502's core: one window with the video card's
screen, the USB keyboard, the sound card, an SD card image from a file, power, reset (START) and the web page's
speeds, the machine's own list (its file's `speeds` line, else 1.02 MHz, the machine's own clock and Max: 1.1); the serial terminal, a second window on COM1
(Machine ▸ Serial Terminal, ⇧⌘T, or the toolbar's Terminal); the debugger, a third (Machine ▸ Debugger, ⇧⌘D);
the USB mouse and the joysticks; Apple II mode's ROMs and the Disk II; the disk catalog; the CRT look; the front
panel (Machine ▸ Front Panel, ⇧⌘F); and the OO-2 (File ▸ OO-2: kit `oo2/0.11` with the OODOS 2.2 card). The terminal, the
debugger and the panel close with the machine's window, and the app quits with it: the machine never runs on
without its screen. Closing the machine's window is quitting, and it stays open until the quit is confirmed:
Don't Quit at the unsaved-changes prompt leaves it open and the machine running (`ScreenView.swift`'s
`CloseGuard`).

- **The screen** fills the window's content: the picture is the largest 4:3 rectangle that fits, letterboxed in
  black, and the window opens 4:3 (its height set from its width) so the picture fills it exactly. With the power
  off it is dark.
- **The SD card's changes go back to its file** (`Kit/SdFile.swift`): when the card is ejected, when the power
  goes off, when the app quits, by Machine ▸ Save SD Card (⌘S), and while the machine runs once a changed card
  has had no command for two seconds. Machine ▸ Save SD Card As… (⇧⌘S) keeps a copy: the card's changes written
  to its own file first, then that file copied where the save panel says; the card stays in on its own file. The web page can only offer a download and ask before a changed card is
  lost; the Mac has the file, so it writes at those same moments, and the quiet-spell save keeps a crash from
  losing more than the last burst of writes. The whole image is written atomically. A file that can't be written
  goes in write-protected; Machine ▸ Write-Protect SD Card is the card's switch. A failed write is an alert, the
  card stays changed, and eject or quit doesn't go ahead without saying so. Raw images only, as the page takes
  them: `.sparse` (the test suites' sector dumps) isn't a card format the core loads.
- **The serial terminal** (`Kit/Terminal.swift`, `OneOffEmulator/TerminalView.swift`) is the page's (`crt/terminal.ts`):
  80 columns, CR/LF/BS, bit 7 dropped, ANSI's cursor moves and erases as OODOS sends them, with a scrollback of
  5,000 lines. Typed keys and Paste go to COM1 as the page's terminal sends them (Return CR, Delete BS, Control
  with a letter its code; Caps, on by default, types capitals). The frame loop drains the line whether the
  window is open or not.

- **The debugger** (`OneOffEmulator/DebuggerView.swift`, `Kit/Debugger.swift`) is the page's pane (`debugger/`) for the
  OO-1's 6502: Run, Halt and Step on the panel (the HALT switch and CONT); CPU (the registers, flags and cycle
  count, and the disassembly from the PC with the BIOS's labels, which the page has no tab for yet); Memory (16
  rows from an address or label, through the windows, no bus cycle); Breakpoints (the Console card's comparator:
  a list kept between runs, one armed, 20 bits, bank 8 refused while it is the aperture; the armed one written
  again at power on); Trace (the bus's latest cycles, recorded only while its tab shows). It reads the machine
  ten times a second while open, and not at all while closed. The disassembly is the core's own (C API 0.2.0's
  `ooe_disassemble` and `ooe_symbol_at`, additions only).
- **The mouse** over the picture goes to the USB card as the page sends it (`OneOffEmulator/Input.swift`): the point on the
  640 x 480 picture, scaled to the card's MAXX/MAXY while a program has it in absolute mode (when the Mac's
  pointer hides over the picture, so one pointer shows), the buttons and the wheel. **The joysticks**: both of the
  page's ways. Game controllers (the GameController framework: each takes the lowest free stick; the left stick
  or the d-pad, any face button fire), and the keys while Machine ▸ Joystick Keys (⇧⌘J) is on: joystick 1 the
  arrows and Space, joystick 2 W A S D and the left Shift (off by default: they would take those keys from the
  USB keyboard).
- **Apple II mode** (`OneOffEmulator/AppleII.swift`, `Kit/Cartridge.swift`): the app carries no Apple ROM. Apple II ▸ Load
  IIe ROMs… takes the owner's (the 16 KB ROM or its two halves, the character ROM, the Disk II's PROMs, told
  apart by size and contents as `cartridge.ts` does), or the catalog gives its stand-in; they are kept in the
  app's support folder (`~/Library/Application Support/OO-1/Apple II`) for next time and sent nowhere. Start
  Apple IIe, Reset and Reboot are the page's. Two drives each take .woz, .dsk, .do and .po from a file or the
  catalog, with Write-Protect, Save Disk As… (its own format while it fits, else WOZ) and Eject. The picture in
  the mode is the IIe's 560 x 384, as the page shows it.
- **A changed disk goes back to its own file** (`Kit/DiskFile.swift`), as an SD card does: on eject (or another
  disk going in, or another machine opening), at power off, at quit, and once it has had no write for two
  seconds with its drive stopped. A `.woz` is written as WOZ (WOZ 2: a WOZ 1 file becomes WOZ 2 at its first
  save). A sector image (`.dsk`, `.do`, `.po`) is written as sectors in the order the core read it in, which is
  the file's own: the core reads every track back as 16 plain sectors (`DiskImage::to_sectors`). Where it can't
  (copy protection, a program's own format, a track written over without sectors), nothing is written over the
  sector image: the core has no other way to make sectors of it, and a sector file can't hold it. Eject and quit
  then say why and offer Save Disk As… (WOZ), and the disk's changes go to that file from then on. A file that
  can't be written goes in write-protected. A catalog disk is kept in the support folder (`Disks/`), as its
  cards are, so its changes are kept too.
- **The catalog** (`OneOffEmulator/CatalogView.swift`, `Kit/Catalog.swift`) is the page's: each folder's `index.json` on
  the assets site, read with a plain HTTPS GET (a generic User-Agent) at most once a minute, an item downloaded,
  checked against its sha256 and unzipped. An SD card from it is kept in the support folder (`Cards/`) and goes
  in from there, so its changes are saved like any card's; one already there asks whether to use that copy or a
  fresh one. Disks go into their drive; ROMs join the cartridge. (`.sid` tunes aren't played here yet.)
- **The OO-2** (`OneOffEmulator/Machines.swift`, [docs/plans/oo2-mac.md](../../docs/plans/oo2-mac.md), M7): File ▸
  OO-2 opens the OO-2 0.11 kit (`oo2/0.11`, in the bundle as the folder `0.11`, beside the OO-1's `1.0`: `oo-2.machine`, BIOS 0.11 and
  its labels, `bios.rom.lbl`). File ▸ OO-1 1.0 Kit goes back (the default at launch, as ever), and Open Machine
  File… (⇧⌘O) opens any machine file, its images beside it and its labels if a `.lbl` of its name, or a kit's
  `bios.rom.lbl`, is there. The slot's card and the drives' disks are written back first. The OO-2's frames are
  the C API's video calls (its DpVideo card's), COM1 is the terminal (a console of OODOS's, as the keyboard is),
  and the power and Reset (START) work as the OO-1's. Its USB card (revision 2, firmware 1.1) takes the keyboard
  as the OO-1's does; its four gamepads aren't wired to the app yet. Its Console card (revision 2) has the front
  panel at 24 bits and the debugger's 24-bit breakpoints (below).
- **The OO-2's keyboard** (M8): its USB card's firmware 1.1 keeps its own Caps Lock, on from power-up, and the
  toolbar's **CAPS** lamp, beside the power, is that light (`ooe_usb_leds`): the machine's, not the Mac's. The
  Mac's Caps Lock key turns it over (the Mac reports a state, so each change is a press). **Break** is the USB
  keyboard's Pause, OODOS 2.x's Break, which a Mac's keyboard hasn't got: Machine ▸ Break (⌘.) sends it, and so
  does F15 (a PC keyboard's Pause under macOS). Twice within a second is the ROM's monitor.
- **The OODOS card** (`Kit/OO2Card.swift`, `OneOffEmulator/oo2-card.json`): the OO-2 opens with OODOS 2.2's card in
  the slot. The JSON pins it: `https://assets.oneoffendeavors.com/oo-2/oodos/2.2/oodos2-2.2.img.gz` and two sha256s,
  the gzip's and the image's (the website's own `apps/web/ui/src/oo2-card.json` names its card, for its own kit).
  The first time, the app fetches it (a plain HTTPS GET, the catalog's generic User-Agent), checks the gzip's sum
  before unzipping anything, then the image's, and keeps it in the support folder, `~/Library/Application
  Support/One Off Emulator/Cards/oodos2-2.2.img`; the machine waits at its first cycle meanwhile, so the power-on
  boots it. From then on that file goes in at once, its changes and all, with no fetch, and its changes are
  written back to it as any card's are. No card is in the app or the repository. **Offline, or a sum that
  doesn't match:** the slot stays empty, the machine goes on to the ROM's monitor (`boot: SD: no card`, then
  `*`), and the window's subtitle says why. **Machine ▸ Fresh OODOS Card…** fetches it again (asking first if a
  copy is kept, since its changes go), puts it in once both sums match and restarts the machine on it; a fetch
  that fails leaves the card that was there. The catalog's SD cards are the OO-1's, so SD Card from the
  Catalog… is disabled on the OO-2, as is the Apple II menu (the OO-2's Apple IIe mode isn't offered here yet).
- **The debugger for a 65816** (C API 0.4.0's `ooe_cpu`, `ooe_regs816`, `ooe_peek_long`,
  `ooe_disassemble_long`, `ooe_symbol_at_long`, `ooe_resolve_long`): C X Y S D DBR PBR P E and the PC as
  PBR:PC; the flags as native mode's (M, X) or emulation mode's; the disassembly from the PC at the CPU's
  widths (a REP or SEP on the way changes them for the lines after), with 24-bit labels; Memory by 24-bit
  addresses or labels. Halt, Step and Run work the Console card's HALT switch, S INST and CONT, as on the
  OO-1; a machine file without a Console card has no HALT switch, so there Halt pauses the frame loop, Step runs
  one instruction (a one-cycle budget) and Run goes on. **Breakpoints** go to the OO-2's 24-bit comparator: a
  label or a 24-bit CPU address (`putc`, `FF0790`, `FF:0790`), which is BPADDR as it is (the OO-2's bridge puts
  the CPU's A0-A23 on the backplane unchanged outside Apple II mode), with no address refused. Each kind of
  machine keeps its own list (UserDefaults `breakpoints`, the OO-1's as ever, and `breakpoints.oo2`).
  **The trace** (`ooe_trace_long`) shows the CPU's address as `bb:aaaa` and the physical one in six digits; its
  I/O cycles are those in the OO-2's blocks, `$F80000-$F8FFFF`.
- **The front panel** (`OneOffEmulator/Panel.swift`) is the page's (`panel/panel.ts`, `ui/panel-state.ts`): A0-A19
  (A0-A23 on the OO-2, `ooe_lights816`) and D0-D7 glowing with their lines' duty since the last frame (frozen on the latched cycle when halted), POWER,
  RUN, HALT, SYNC, RWB, VPB, RDY, BE (dark: not modelled), IRQ and AMODE, and on the OO-2 TOPRAM (the cycle is
  for the RAM under the top megabyte: an EXAM or DEP there with the card's CTRL TOPRAM bit); the switch register
  (20 bits, 24 on the OO-2) in orange and gold
  hex digits, LOAD ADRS, EXAM, DEP, CONT, HALT/ENABLE, S INST/S BUS CYCLE and START; the keyswitch (OFF, RUN,
  LOCK); the SWR, ADDR and DATA readouts. The debugger's Run, Halt and Step move the same HALT switch. The card
  counts the lamps only while the panel's window is open.
- **The CRT look** (`OneOffEmulator/Crt.swift`; View ▸ CRT Look, ⇧⌘K; off by default, remembered) draws the screen through
  Metal with a small shader after the page's monitor (`crt.css`): a dark line under each of the picture's rows
  (faded when the window is too small for them), the vignette, the glass's reflection and rounded corners, a
  soft glow and a slight curve. Each frame goes from the card's buffer into a texture and is drawn once; nothing
  is drawn between frames. Off, the screen is the Core Graphics layer, and no Metal is set up. The shader is
  compiled from source at run time, so the build needs no Metal toolchain.

- **The core** is built by Swift Package Manager from [`Package.swift`](../../Package.swift) at the top of the
  repository: the same C++ sources CMake builds for the C API, [`components/capi`](../../components/capi)
  (`ooe_c.h`), which is all Swift sees. `Core/` holds copies of CMake's generated files (the plain variant's
  `emu_build_config.h` and layout symbol, and `apple1_machine.inc`).
- **OOEKit** ([`Kit/`](Kit)) is Swift over the C API: `Machine`, the keyboard's map (`Keyboard.swift`, the
  page's `usb-keyboard.ts` by Mac key code) and the sound's queue (`SampleQueue.swift`, the page's).
  C API 0.5.0's calls are in `Machine` for the OO-2's window
  ([docs/plans/oo2-mac.md](../../docs/plans/oo2-mac.md), M8): `lights816()` (`ooe_lights816`: A20-A23 and TOPRAM
  after the 32 lamps), `usbLeds` (`ooe_usb_leds`: the USB keyboard's lights, Caps Lock among them) and
  `traceLong(max:)` (`ooe_trace_long`: the trace's rows with the CPU address's bank).
- **The app** ([`OneOffEmulator/`](OneOffEmulator)): the frame loop paced as the page paces it (`Emulator.swift`), the screen as a
  Core Animation layer of Core Graphics images (`ScreenView.swift`), and AVAudioEngine (`Speaker.swift`).
- **Tests** ([`Tests/OOEKitTests`](Tests/OOEKitTests)): Swift Testing, through the C API: the kit boots to the
  BIOS's greeting, a key on the USB keyboard reaches the monitor, the sound card's samples come, the terminal's
  text, and a card's file getting the machine's writes (a small program typed at the monitor writes sector 0);
  a disk's file getting them in its own format (`DiskFileTests`: the Disk II's native-mode switches read at the
  monitor write a half track, which a sector image survives, or wipe track 0, which it doesn't; no Apple PROM
  needed); the OO-2 0.11 kit's banner, frame and monitor with no card, its 24-bit labels and one-instruction steps
  (`OO2Tests`); the OODOS card's check (the right bytes taken; a wrong gzip sum, a wrong image sum and a file
  that isn't gzip refused, each saying so), a kept card used as it is and left by a failed fetch, and the real
  card fetched from the site and booted to `SYSTEM:/>` (`OO2CardTests`: that one needs the network, and fails,
  never skips, without it); and the OO-2's window's parts at its monitor (`OO2WindowTests`): `lights816()`'s A20
  after an EXAM at `$123456` (TOPRAM dark) and TOPRAM after one in the top megabyte with CTRL's bit, `usbLeds`'
  Caps Lock on from power-up and turned over by the Mac's key, `traceLong`'s bank on a ROM fetch, a breakpoint at
  `putc` (bank `$FF`) stopping the machine when the monitor echoes, an address above `$FFFFF` taken, and each
  kind of machine's saved list kept apart.
- **UI tests** ([`Tests/OOEUITests`](Tests/OOEUITests)): XCUITest on the built app, by the apple-xcodebuild
  skill's macOS rules (click, setup in `launchEnvironment`, `-ApplePersistenceIgnoreState YES`): the app starts
  to a lit screen, the power goes off and on, the terminal shows the greeting, takes typing and closes with the
  machine's window (the app quitting), and an SD card's file changes when the card is ejected; the debugger
  halts, steps and runs, a breakpoint at ECHO stops the machine when a key is echoed, the CRT look turns on and
  off with the screen lit, ROMs and a disk show in the Apple II menu, and the catalog lists the site's cards
  (that one reads the site's public index); a changed disk's file written back when it is ejected, a quit
  refused at the unsaved-changes prompt leaving the machine's window open and running (⌘Q and the close
  button), the OO-2 opened from the File menu, its card fetched and booted to `SYSTEM:/>` and `VER` answering
  `OODOS 2.2` (`OOEOO2UITests`, which need the network for the card), Break (F15, then ⌘. twice) to the ROM's
  monitor, its 65816 halted, stepped and run in the debugger and stopped by a breakpoint at `putc`, `MKDIR`
  changing the card, which Save SD Card As… copies and Eject writes back; at the OO-2's monitor (a blank card, no
  fetch) the panel's 24 bits with DEP and EXAM at `$123456` seen by the monitor, and the CAPS lamp lit from
  power-up and dark with the power off (XCUITest's Caps Lock never reaches the app, so the key turning it over is
  `OO2WindowTests`'); and the OO-1's front panel's lamps and switches. The app reads
  `OOE_SD_IMAGE` (a card to put in at the start, in place of the OO-2's OODOS card), `OOE_SD_AUTOSAVE` (the quiet seconds before a save; 0 for
  none), `OOE_DISK_AUTOSAVE` (the same for disks), `OOE_SUPPORT_DIR` (the support folder; a run with one keeps no
  breakpoints), `OOE_APPLE_ROMS` (ROM files, colon-separated), `OOE_DISK1` (a disk for drive 1), `OOE_CRT` (1 or
  0: the look at the start) and `OOE_MACHINE` (`oo2`, or a machine file: the one to start with) for them.
  The screenshot tests run only with `TEST_RUNNER_OOE_SHOTS=1`; their pictures are the result bundle's
  attachments.

## Building

On a Mac with Xcode (nothing else to install: no CMake, no Homebrew), with the apple-xcodebuild skill's scripts:

    python3 $X/xc-build.py --project-dir apps/mac --platform macos --adhoc
    python3 $X/xc-test.py  --project-dir apps/mac --platform macos --adhoc

or `swift build` / `swift test` at the top of the repository for the package alone. The project
(`project.yml`) is XcodeGen's; the `.xcodeproj` is generated and not committed.

## Releasing

The download (version 1.1, universal, Developer ID and notarized, as a DMG) is built by `make release` here, on a
Mac, from a clean detached checkout; `make adhoc` is the same build ad-hoc signed, with no Apple account, and
`tools/check-release.sh` is its audit. The plan, the steps and what waits for the owner:
[docs/mac-release.md](../../docs/mac-release.md).

## Keeping the package in step

On Linux, `test_mac_sources` (`tools/check_mac_sources.py`) holds `Package.swift`'s `cxxSources` to the sources
CMake builds for `ooe_capi` and the libraries it links, and the copies in `Core/` to the build's own generated
files: a source added to a `CMakeLists.txt`, or a change to `machines/apple1.machine`, fails there first. Its
message says what to change. `test_capi` holds the C API itself.

## Not yet

The OO-2's gamepads, its Apple IIe mode, an OO-2 catalog of cards, the
"Publishing changes from within view updates" runtime warning in the debugger's UI tests (not from appear() or
the tab's refresh: deferring those left it), the debugger's Devices tab, playing `.sid` tunes, and loading
another BIOS.
