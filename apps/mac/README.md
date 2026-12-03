# The OO-1 on a Mac (stage 2b)

A SwiftUI app that runs the OO-1 1.0 kit (`oo1/1.0`) on ooe-6502's core: one window with the video card's
screen, the USB keyboard, the sound card, an SD card image from a file, power, reset (START) and the web page's
speeds (1.02, 1.79 and 3.58 MHz, the machine's own, and Max); the serial terminal, a second window on COM1
(Machine ▸ Serial Terminal, ⇧⌘T, or the toolbar's Terminal); the debugger, a third (Machine ▸ Debugger, ⇧⌘D);
the USB mouse and the joysticks; Apple II mode's ROMs and the Disk II; the disk catalog; and the CRT look. The
terminal and the debugger close with the machine's window, and the app quits with it: the machine never runs
on without its screen.

- **The screen** fills the window's content: the picture is the largest 4:3 rectangle that fits, letterboxed in
  black, and the window opens 4:3 (its height set from its width) so the picture fills it exactly. With the power
  off it is dark.
- **The SD card's changes go back to its file** (`Kit/SdFile.swift`): when the card is ejected, when the power
  goes off, when the app quits, by Machine ▸ Save SD Card (⌘S), and while the machine runs once a changed card
  has had no command for two seconds. The web page can only offer a download and ask before a changed card is
  lost; the Mac has the file, so it writes at those same moments, and the quiet-spell save keeps a crash from
  losing more than the last burst of writes. The whole image is written atomically. A file that can't be written
  goes in write-protected; Machine ▸ Write-Protect SD Card is the card's switch. A failed write is an alert, the
  card stays changed, and eject or quit doesn't go ahead without saying so. Raw images only, as the page takes
  them: `.sparse` (the test suites' sector dumps) isn't a card format the core loads.
- **The serial terminal** (`Kit/Terminal.swift`, `OO1/TerminalView.swift`) is the page's (`crt/terminal.ts`):
  80 columns, CR/LF/BS, bit 7 dropped, ANSI's cursor moves and erases as OODOS sends them, with a scrollback of
  5,000 lines. Typed keys and Paste go to COM1 as the page's terminal sends them (Return CR, Delete BS, Control
  with a letter its code; Caps, on by default, types capitals). The frame loop drains the line whether the
  window is open or not.

- **The debugger** (`OO1/DebuggerView.swift`, `Kit/Debugger.swift`) is the page's pane (`debugger/`) for the
  OO-1's 6502: Run, Halt and Step on the panel (the HALT switch and CONT); CPU (the registers, flags and cycle
  count, and the disassembly from the PC with the BIOS's labels, which the page has no tab for yet); Memory (16
  rows from an address or label, through the windows, no bus cycle); Breakpoints (the Console card's comparator:
  a list kept between runs, one armed, 20 bits, bank 8 refused while it is the aperture; the armed one written
  again at power on); Trace (the bus's latest cycles, recorded only while its tab shows). It reads the machine
  ten times a second while open, and not at all while closed. The disassembly is the core's own (C API 0.2.0's
  `ooe_disassemble` and `ooe_symbol_at`, additions only).
- **The mouse** over the picture goes to the USB card as the page sends it (`OO1/Input.swift`): the point on the
  640 x 480 picture, scaled to the card's MAXX/MAXY while a program has it in absolute mode (when the Mac's
  pointer hides over the picture, so one pointer shows), the buttons and the wheel. **The joysticks**: both of the
  page's ways. Game controllers (the GameController framework: each takes the lowest free stick; the left stick
  or the d-pad, any face button fire), and the keys while Machine ▸ Joystick Keys (⇧⌘J) is on: joystick 1 the
  arrows and Space, joystick 2 W A S D and the left Shift (off by default: they would take those keys from the
  USB keyboard).
- **Apple II mode** (`OO1/AppleII.swift`, `Kit/Cartridge.swift`): the app carries no Apple ROM. Apple II ▸ Load
  IIe ROMs… takes the owner's (the 16 KB ROM or its two halves, the character ROM, the Disk II's PROMs, told
  apart by size and contents as `cartridge.ts` does), or the catalog gives its stand-in; they are kept in the
  app's support folder (`~/Library/Application Support/OO-1/Apple II`) for next time and sent nowhere. Start
  Apple IIe, Reset and Reboot are the page's. Two drives each take .woz, .dsk, .do and .po from a file or the
  catalog, with Write-Protect, Save Disk As… (its own format while it fits, else WOZ) and Eject, which asks
  before a changed disk is lost, as quitting does. The picture in the mode is the IIe's 560 x 384, as the page
  shows it.
- **The catalog** (`OO1/CatalogView.swift`, `Kit/Catalog.swift`) is the page's: each folder's `index.json` on
  the assets site, read with a plain HTTPS GET (a generic User-Agent) at most once a minute, an item downloaded,
  checked against its sha256 and unzipped. An SD card from it is kept in the support folder (`Cards/`) and goes
  in from there, so its changes are saved like any card's; one already there asks whether to use that copy or a
  fresh one. Disks go into their drive; ROMs join the cartridge. (`.sid` tunes aren't played here yet.)
- **The CRT look** (`OO1/Crt.swift`; View ▸ CRT Look, ⇧⌘K; off by default, remembered) draws the screen through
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
- **The app** ([`OO1/`](OO1)): the frame loop paced as the page paces it (`Emulator.swift`), the screen as a
  Core Animation layer of Core Graphics images (`ScreenView.swift`), and AVAudioEngine (`Speaker.swift`).
- **Tests** ([`Tests/OOEKitTests`](Tests/OOEKitTests)): Swift Testing, through the C API: the kit boots to the
  BIOS's greeting, a key on the USB keyboard reaches the monitor, the sound card's samples come, the terminal's
  text, and a card's file getting the machine's writes (a small program typed at the monitor writes sector 0).
- **UI tests** ([`Tests/OO1UITests`](Tests/OO1UITests)): XCUITest on the built app, by the apple-xcodebuild
  skill's macOS rules (click, setup in `launchEnvironment`, `-ApplePersistenceIgnoreState YES`): the app starts
  to a lit screen, the power goes off and on, the terminal shows the greeting, takes typing and closes with the
  machine's window (the app quitting), and an SD card's file changes when the card is ejected; the debugger
  halts, steps and runs, a breakpoint at ECHO stops the machine when a key is echoed, the CRT look turns on and
  off with the screen lit, ROMs and a disk show in the Apple II menu, and the catalog lists the site's cards
  (that one reads the site's public index). The app reads `OO1_SD_IMAGE` (a card to put in at the start),
  `OO1_SD_AUTOSAVE` (the quiet seconds before a save; 0 for none), `OO1_SUPPORT_DIR` (the support folder; a run
  with one keeps no breakpoints), `OO1_APPLE_ROMS` (ROM files, colon-separated), `OO1_DISK1` (a disk for drive 1)
  and `OO1_CRT` (1 or 0: the look at the start) for them.

## Building

On a Mac with Xcode (nothing else to install: no CMake, no Homebrew), with the apple-xcodebuild skill's scripts:

    python3 $X/xc-build.py --project-dir apps/mac --platform macos --adhoc
    python3 $X/xc-test.py  --project-dir apps/mac --platform macos --adhoc

or `swift build` / `swift test` at the top of the repository for the package alone. The project
(`project.yml`) is XcodeGen's; the `.xcodeproj` is generated and not committed.

## Keeping the package in step

On Linux, `test_mac_sources` (`tools/check_mac_sources.py`) holds `Package.swift`'s `cxxSources` to the sources
CMake builds for `ooe_capi` and the libraries it links, and the copies in `Core/` to the build's own generated
files: a source added to a `CMakeLists.txt`, or a change to `machines/apple1.machine`, fails there first. Its
message says what to change. `test_capi` holds the C API itself.

## Not yet

The OO-2's 65816 in the debugger (when its frames are in the C API), the panel's lamps and switches, the
debugger's Devices tab, playing `.sid` tunes, and loading another BIOS.
