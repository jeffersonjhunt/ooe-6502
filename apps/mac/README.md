# The OO-1 on a Mac (stage 1)

A SwiftUI app that runs the OO-1 1.0 kit (`oo1/1.0`) on ooe-6502's core: one window with the video card's
screen, the USB keyboard, the sound card, an SD card image from a file, power, reset (START) and the web page's
speeds (1.02, 1.79 and 3.58 MHz, the machine's own, and Max).

- **The core** is built by Swift Package Manager from [`Package.swift`](../../Package.swift) at the top of the
  repository: the same C++ sources CMake builds for the C API, [`components/capi`](../../components/capi)
  (`ooe_c.h`), which is all Swift sees. `Core/` holds copies of CMake's generated files (the plain variant's
  `emu_build_config.h` and layout symbol, and `apple1_machine.inc`).
- **OOEKit** ([`Kit/`](Kit)) is Swift over the C API: `Machine`, the keyboard's map (`Keyboard.swift`, the
  page's `usb-keyboard.ts` by Mac key code) and the sound's queue (`SampleQueue.swift`, the page's).
- **The app** ([`OO1/`](OO1)): the frame loop paced as the page paces it (`Emulator.swift`), the screen as a
  Core Animation layer of Core Graphics images (`ScreenView.swift`), and AVAudioEngine (`Speaker.swift`).
- **Tests** ([`Tests/OOEKitTests`](Tests/OOEKitTests)): Swift Testing, through the C API: the kit boots to the
  BIOS's greeting, a key on the USB keyboard reaches the monitor, the sound card's samples come.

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

## Not yet (stage 2)

The debugger's panels, the catalog, saving an SD card's changes, `.sparse` card images, the serial terminal,
joysticks, the mouse, Apple II mode's ROMs and disks, and UI tests.
