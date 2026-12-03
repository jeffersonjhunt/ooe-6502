# The OO-1 on a Mac (stage 2a)

A SwiftUI app that runs the OO-1 1.0 kit (`oo1/1.0`) on ooe-6502's core: one window with the video card's
screen, the USB keyboard, the sound card, an SD card image from a file, power, reset (START) and the web page's
speeds (1.02, 1.79 and 3.58 MHz, the machine's own, and Max); and the serial terminal, a second window on COM1
(Machine ▸ Serial Terminal, ⇧⌘T, or the toolbar's Terminal).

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
  to a lit screen, the power goes off and on, the terminal shows the greeting and takes typing, and an SD card's
  file changes when the card is ejected. The app reads `OO1_SD_IMAGE` (a card to put in at the start) and
  `OO1_SD_AUTOSAVE` (the quiet seconds before a save; 0 for none) for them.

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

## Not yet (stage 2b)

The debugger's panels, the catalog, joysticks, the mouse, Apple II mode's ROMs and disks, and the CRT look.
