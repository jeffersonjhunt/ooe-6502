The One Off Emulator for 6502 (ooe-6502)
=========================================

A cycle-accurate emulator of 6502 machines: an NMOS 6502 and W65C02S core, and a W65C816S core, that make every
bus access the chip makes, the devices around them, and machines built from plain-text descriptions. It runs the
**OO-1** (the One Off One, a backplane computer with a W65C02S at 8.18 MHz, its north bridge, video, sound, storage,
USB, serial, DMA, a Disk II and a front panel, and an Apple II mode) and the **OO-2** (its successor, on the
W65C816S, from the kits in `oo2/`), and also the Apple-1 and Ben Eater's breadboard computer. It has a terminal
front end with a bring-up debugger, a `.sid` player, a WebAssembly build with the web app that runs the OO-1 or
the OO-2 in a browser, and a Mac app.

Working on it? Read [AGENTS.md](AGENTS.md) first.

## Building

Needs CMake (3.23 for the presets, 3.19 without them) and a C++20 compiler. Nothing else: the OO-1's ROM comes built, in the kit
([below](#the-oo-1-10-kit)).

```
cmake --preset release && cmake --build --preset release
./build/release/apps/emu/emulator --machine oo1/1.0/backplane.machine oo1/1.0/bios.rom
```

Presets: `dev` (Debug, ASan/UBSan, tests), `fast` (optimised, tests, no sanitizers), `release`, `coverage`, `trace`
(`dev` with `EMU_LOGV` compiled in), and `web` (Emscripten; run through `tools/web_build.sh`).

`--clock HZ` sets the emulated clock; `--clock 0` runs as fast as the host allows. Ctrl-Z suspends it with the terminal put back, as any
program. Input can be a pipe or a file instead of a terminal: keys, Ctrl-] and debugger lines in one stream.
`--log FILE` writes the run to FILE, and `-v` adds per-key detail.

## Testing

```
python3 tools/fetch_fixtures.py          # optional: Dormann's and Harte's CPU tests (the 65816's too)
cmake --preset fast && cmake --build --preset fast && ctest --preset fast
```

The suites, what each covers and the fixtures each needs are in [test/host/README.md](test/host/README.md); the
test tiers, the test map and why they are as they are, in [docs/testing.md](docs/testing.md). In short,
`tools/check.sh` runs them:

- **`tools/check.sh changed [BASE]`**, on each branch before it merges: the paths that differ from BASE (by
  default Gitea's main, origin/main, fetched first), mapped to labels by [`tools/test-map.txt`](tools/test-map.txt), and the suites those labels choose; the
  web steps if the page's core or the page changed; the emulator's own suites (label `emu`) under ASan/UBSan too if
  its C++ changed.
- **`tools/check.sh quick`**, before a build goes to staging: the kit's sums, every native suite in the `fast`
  build, the WebAssembly build and its tests, vitest, the page build and the e2e smoke set.
- **`tools/check.sh full`**, for a release whose emulator C++ changed: `quick`'s steps, the `emu` suites under
  ASan/UBSan, and the whole e2e suite on Chromium with WebKit's smoke set.

The fixtures (`test/host/fixtures/`, never committed) are the CPU test suites `fetch_fixtures.py` downloads and the
owner's own ROMs, disks and tunes; a suite whose fixtures are missing skips, and `check.sh` refuses to run without
them. The Apple-1 and Eater suites (`test_rom_boot`, `test_app_tty`, `test_app_debug`, `test_eater`,
`test_app_eater`) run our own small test ROMs, committed built in [`test/host/roms/`](test/host/roms/Makefile) with
their sums (held by `tools/check_kit.py`), so they need neither cc65 nor a 6502 checkout.

## The test API

A test outside this tree (OODOS's, OO-Amp's) drives a machine through `ooe::test_api` ([its
header](components/test_api/include/ooe/test_api.h), which carries its version: reported, never checked): a `Rig` loads a machine
file or a kit (`load_kit("oo1/1.0")`, its machine file the one its MANIFEST names or the folder's one `.machine`), runs for durations on the machine's own clock (`run_for(ms(500))`,
[ooe/test_time.h](components/test_api/include/ooe/test_time.h)), types on the serial line (`type`) or the USB keyboard
(`type_usb`), reads the serial output (`take_output`, `wait_for`) and the video card's text (`screen_text`), reads
and writes physical memory, puts a card image in the SD slot (`insert_sd`), and stops at a label of an ld65 `-Ln` file
(`add_labels`, `break_at`; a 65816's 24-bit labels and breaks, `label_long` and `break_at_long`), and the OO-2's RAM under
the top megabyte with a /TOPRAM flag (`peek_physical(addr, true)`, `write_physical(addr, bytes, true)`), the OO-2's protocol cards
(`dp_card`, `dp_command`, `dp_events`), its gamepads (`pad`) and its Console card's EXAM and DEP by the external grant
(`exam`, `dep`), waits on a condition, never a guessed time, with a limit in the machine's time that only bounds
a failure (`run_until`, `wait_for_screen`, `wait_frame`, and a protocol card's `dp_ready` and `dp_reply`, which keeps
the other events it reads for `dp_events`), and applies and clears the faults the OO-2's ROM diagnostics are tested against (`fault_bits`,
`fault_address`, `fault_word_lane`, `fault_floating`, the north bridge's, DMA's, the protocol cards' and the SD card's,
`clear_fault`: [ooe/fault_devices.h](components/test_api/include/ooe/fault_devices.h) holds the overlays). It is built
on the libraries' testhooks variant, so a test can use the devices' fault hooks too; take it as a package, never by listing libraries or passing `-DEMU_FAULT_HOOKS`:

```
find_package(ooe-6502 REQUIRED COMPONENTS test_api)    # -Dooe-6502_DIR=<this build tree>
target_link_libraries(my_test PRIVATE ooe::test_api)

CXXFLAGS += $(shell PKG_CONFIG_PATH=<this build tree>/pkgconfig pkg-config --cflags ooe-test-api)
LDLIBS   += $(shell PKG_CONFIG_PATH=<this build tree>/pkgconfig pkg-config --libs ooe-test-api)
```

**The variants** ([cmake/variants.cmake](cmake/variants.cmake)): the libraries whose classes the test-only fault hooks
change (`emu_devices`, `emu_machine`, `emu_session`) are built twice from the same sources, plain (the apps, the web
core) and `*_testhooks` (this repository's suites and the API), in a build with tests; the web build and a build
without tests make only the plain set. Each variant's include path carries a generated `emu_build_config.h`, which
the hooked headers include, and a symbol only that variant defines, so objects and libraries of different variants
fail to link. [test_api_consumer/](test/host/test_api_consumer/) is a consumer of both kinds (`test_test_api`).

## The web app

The same core, as an ES module (`apps/web`): `Session` (`components/session`) behind embind, a module for each
machine with its kit's machine file and ROM built in: the OO-1's from `oo1/1.0`, the OO-2's from the kit
`apps/web/CMakeLists.txt`'s `EMU_OO2_KIT` names. It builds in a pinned emsdk image, so only Docker is needed:

```
tools/web_build.sh          # build/web/apps/web/oo1.mjs + oo1.wasm and oo2.mjs + oo2.wasm, then ctest --preset web
```

The page that runs it is `apps/web/ui` (TypeScript and Vite; its own [README](apps/web/ui/README.md)): `npm ci`
there, then `npm run dev`, `npm test` (vitest), `npm run build` and `npx playwright test` (e2e). It reaches the
machine only through `MachinePort` ([docs/MACHINE_PORT.md](docs/MACHINE_PORT.md)), and puts the OODOS 1.0.1 demo card
(`test/host/sd/demo.sparse`) in the SD slot. The site vendors the built page.
[tools/release/](tools/release/README.md) says where the catalog's cards are built.

## The Mac app

The same core again, for macOS (`apps/mac`, stage 1; its own [README](apps/mac/README.md)): a SwiftUI app that runs
the OO-1 1.0 kit with its screen, keyboard, sound, an SD card from a file, power, reset and the page's speeds, and
the OO-2 0.12 kit with the latest OODOS 2.x card (fetched from the assets site and checked, never bundled). It
reaches the core only through the C API, [`ooe_c.h`](components/capi/include/ooe_c.h) (`components/capi`, which
carries its version: reported, never checked), which is the web page's bindings call for call. Swift Package Manager builds the
core on the Mac from [`Package.swift`](Package.swift); nothing else is installed there. On Linux, `test_capi` holds
the C API and `test_mac_sources` (`tools/check_mac_sources.py`) holds the package's source list to CMake's.

## The OO-1 1.0 kit

The emulator runs the OO-1 and OODOS as released at 1.0, and stays compatible with them. What it needs of them is
committed, built and frozen, in [`oo1/1.0/`](oo1/1.0/MANIFEST): the ROM BIOS (`bios.rom`, its labels
`bios.rom.lbl`, and its two chips' files), `backplane.machine` (the OO-1's device map), the font's and GW-BASIC's
licences, OODOS's `diskdefs` and OOLDR's labels. With them, two OODOS cards: the web app's demo card,
`test/host/sd/demo.sparse`, OODOS 1.0.1's (1.0 with GW-BASIC's two overflow-sign fixes), and the test card,
`test/host/sd/oodos.sparse`, 1.0's. The [MANIFEST](oo1/1.0/MANIFEST) gives each file's sha256 and where it was built
(oo-1 v1.0; 6502 836e0a05, tag `oodos-1.0`; and oodos 89daff77, tag `oodos-1.0.1`, for the demo card), and
`python3 -I tools/check_kit.py` holds the files to it. The build takes the ROM and the machine from there
(`EMU_OO1_KIT`); nothing here builds them, and no cc65 is needed.

The suites that check the compatibility: the BIOS's (`test_bios`, `test_bios_diag`, `test_bios_sd`, `test_iie`),
the emulator's own that boot the kit (`test_session`, `test_sd`, `test_disk2_native` and others), OODOS 1.0's three
(`test_oodos_boot`, `test_oodos_e2e`, `test_oodos_card`, on the frozen cards), and the web app's e2e.

## Where the OO-1 and OODOS live

Until 2026-12-01 this was the `emulator/` folder of one repository, [6502](https://github.com/jeffersonjhunt/6502),
now an archive. It was split four ways, each with the history of its own files:

- **ooe-6502** (here): the emulator, its WebAssembly build and the web app.
- **[oo-1](https://github.com/jeffersonjhunt/oo-1)**: the OO-1 computer: its hardware design, ROM BIOS and the
  Technical Reference. The kit's ROM and machine file are its v1.0's.
- **[oodos](https://github.com/jeffersonjhunt/oodos)**: One Off DOS, the OO-1's operating system: OODOS, OOLIB,
  OOUI, GW-BASIC, and the Programmer's and User's Guides. The kit's cards are its 1.0.
- **[oo-2](https://github.com/jeffersonjhunt/oo-2)**: the One Off Two, the next machine.

The Apple-1 and Eater programs (Woz Monitor, the BASICs, Ben Eater's), and OODOS 1.0's own integration suites,
stay in the 6502 archive; the emulator's suites run test ROMs of our own instead (`test/host/roms/`). A 6502 commit
cited in a message here resolves there; [split/6502-commit-map.txt](split/6502-commit-map.txt) maps each 6502 commit
to its counterpart here (or its nearest kept ancestor). The emulator refactor's baseline is tagged `beta`.

## Running other machines

Without `--machine` the emulator is the built-in Apple-1, and the ROM is the file named on the command line
(`./ibasic.rom` if none is): a 32 KB image for `$8000-$FFFF`, its reset vector at the top. None is shipped but our
test monitor, `test/host/roms/a1mon.rom` (a banner, a `#` prompt, and `M aaaa` to show a byte, `W aaaa xx ...` to
write and `G aaaa` to call); for Woz Monitor and the BASICs, build the 6502 archive's `apple1/src` (`$SIX` a 6502
checkout) and name its ROM:

```
./build/release/apps/emu/emulator test/host/roms/a1mon.rom
make -C $SIX/apple1/src roms
./build/release/apps/emu/emulator $SIX/apple1/src/ibasic.rom
./build/release/apps/emu/emulator --machine machines/apple1-65c02.machine --clock 0 $SIX/apple1/src/applesoft.rom
```

Ctrl-C quits.

## Bring-up tools

Press **Ctrl-]** to stop the machine at a `debug>` prompt (`h` lists the
commands). They follow the OO-1's console panel ([oo-1's hw/console.md](https://github.com/jeffersonjhunt/oo-1/blob/v1.0/hw/console.md)):
`r` run, `s [N]` step, `f ADDR [N]` fetch, `st ADDR BYTE...` store, plus
`x` registers, `l` disassemble, `b`/`d` breakpoints, `t` trace on/off and
`q` quit. Addresses take labels. A step does what running does after each
instruction (interrupts, resets), and Ctrl-C cuts a long one short.

```
./build/release/apps/emu/emulator --symbols test/host/roms/a1mon.lbl \
    --break PUTCH --halt test/host/roms/a1mon.rom
./build/release/apps/emu/emulator --load prog.hex --load data.bin@0280 --trace run.trace ...
python3 tools/trace_diff.py --symbols test/host/roms/a1mon.lbl board.trace run.trace
```

- `--halt` starts at the prompt; `--break ADDR` sets a breakpoint (hex or
  label). STP also stops into the debugger.
- `--symbols FILE` reads ld65 `-Ln` labels. Assemble with `ca65 -g` and every
  label is in it, as in the test monitor's `a1mon.lbl`.
- `--load FILE` loads Intel HEX (`.hex`/`.ihx`) and `--load FILE@ADDR` a raw
  image, before reset and past ROM's write protection.
- `--trace FILE` writes every bus cycle, SYNC and VPB included, in the
  format the ESP32 bus spy is to use (`docs/BUS_TRACE.md`);
  `tools/trace_diff.py` finds the first cycle where two traces differ.
- `--screen FILE` writes the video card's last frame, 640x480, as a PPM when
  the emulator exits (a machine with a `video` line, the OO-1's, or a `dpvideo` line, the OO-2's; see below).
- `--cpu1` fits the dual-816 card's CPU 1: a machine file's second `cpu` line (`cpu w65c816s name=cpu1`, after CPU
  0's, with `northbridge oo2 rev=6`). It is off by default, and then the line is read and checked and CPU 1 left
  out, so RUN1 never sets SEEN. The C API's `ooe_set_cpu1()` and the test API's `set_cpu1()` are the same switch.
  The two CPUs' lock is the card's rule by bytes (oo-2's hw/design.md, "The lock"): a locked instruction holds the
  two bytes its first locked read names, and the other CPU and DMA wait only to write them or lock them. The line may
  end `lock=address`, which names that rule, or `lock=card`, the design's first rule, which held off every write of
  the other CPU's and DMA's for the whole locked instruction.
- `--no-muldiv` switches off the north bridge revision 7's multiplier and divider (oo-2's hw/design.md, "Revision 7:
  the multiplier and divider"): a machine file's `northbridge oo2 rev=7` is then revision 6 exactly, ID `$D6` with the
  unit's block, `$F8D100-$F8D17F`, reading `$FF`. It is on by default. The C API's `ooe_set_muldiv()` and the test
  API's `set_muldiv()` are the same switch.
- `--ooap` fits the OO-AP, the OO-2's optional math card: a machine file's `ooap` line (kit `oo2/0.15`'s, at
  module 5, `$F85000`). It is off by default, and then the line is read and its module left empty, so a machine is
  as it was without the card (the owner, 2026-12-06). The C API's `ooe_set_ooap()` and the test API's `set_ooap()`
  are the same switch. With it on, the card answers at the ROM's monitor (ooap's plan, section 10):

  ```
  emulator --machine oo2/0.15/oo-2.machine --ooap
  *F85006: 06                 (FMT = 6, MBF32)
  *F85008: 00 00 20 82        (OPBUF = 2.5)
  *F85005: 10                 (REGSEL: R1)
  *F85004: 01                 (FLD)
  *F85008: 00 00 40 81        (OPBUF = 1.5)
  *F85004: 0A                 (FMUL: R1 = R1 x 1.5)
  *F85005: 01                 (REGSEL: source R1)
  *F85004: 02                 (FST)
  *F85008.F8500B              00 00 70 82, 3.75
  ```

  The model is ooap's host contract 0.4, the 0.7 card, vendored from ooap-0.7 (`ooap/0.7`). A high-level engine (HLE)
  runs every scalar command, the transcendentals, FTOA and ATOF included, and JOB's built-in vector operations (the
  44-byte JOB: element widths, rows, circular and bit-reversed address units, the typed integers) over the card's
  1 MB, held bit for bit to ooap's vectors (`test_ooap_scalar`, `test_ooap_jobs`); its lane unit to ooap's
  `ref.lanes` (`test_ooap_lanes`); and its direct mode, the sixteen vector registers with DIN, DSEEK, DWIN, DOP and
  prepared programs (PROG_DEF, DRUN), beside the ring (`test_ooap_direct`). The card's microcode engine
  (`ooap_engine.h`: the Am2901 slices, the Am2910 sequencer, the address units and the trace) runs a microcode
  overlay's operations over the vendored bank-0 image (`ap.mc`, compiled in), held to ooap's own simulator microcycle
  by microcycle (`test_ooap_engine`): UCLOAD loads an overlay by DMA, OVINFO names it, and its JOB holds the ring for
  the card's own microcycles; a scalar command written meanwhile is served at the overlay's jnext by the HLE
  (`test_ooap_overlays`; ooe-6502 issue 139).

## Running headless

A program can run the emulator with no one at it, as the OO-2's SDK tests its programs: keys on stdin, COM1's
output on stdout, and an exit status that says how the run ended. Every option here is off unless given, and
without them a run behaves as it always has.

```
emulator --machine oo2/0.15/oo-2.machine --clock 0 --sd card.img --until 'PASS' --exit-on 'FAIL' \
         --timeout 60 --screen end.ppm --screen-text end.txt < keys.txt
```

- `--until TEXT` ends the run when COM1 prints TEXT: status **0**. Give it more than once for any of several.
- `--exit-on TEXT` ends the run when COM1 prints TEXT, a failure: status **3**. Whichever text is complete first
  wins. Both read the bytes as the machine sends them (CR LF, before the terminal's own line ends).
- `--cycles N` ends the run once the CPU has run N cycles since power-on (checked every 64 cycles or so), and
  `--timeout SECONDS` after that much wall-clock time.
- `--end-on-eof` ends the run once stdin has ended, the machine has taken every key it brought, and the USB input
  queued by the debugger (below) has been sent. It is an option, not the default, because a pipe that ends early
  (`printf 'RUN\r' | emulator ...`) has always left the machine running, and scripts rely on that. It can't end
  an interactive session: a terminal in raw mode has no end of input. Use it when a driver holds stdin open for
  the whole run (`oo2-test`), so the emulator ends with its driver; with a short pipe, use `--until` and a limit
  instead, since the input ends long before the machine has answered it.
- The status when the run ends any other way (a limit, end of input, `q`, Ctrl-C): **254** if an `--until` was
  given and never met, else 0. 1 is an error (a file that can't be read or written), 2 a usage error.
- `--screen-text FILE` writes the OO-2's text layer as the emulator exits: a heading, its 30 rows of 80
  characters, or 40 for a 40-column layer (any code outside `$20`-`$7E` as `.`), then the same rows as cells,
  `CCAA` each (the code and its attribute in hex), so a test can check the screen without comparing images.

TEXT takes escapes: `\r` Return, `\n`, `\t`, `\e` Esc, `\\` a backslash, `\xHH` any byte.

**The debugger, scripted.** With `--halt`, stdin's lines go to the `debug>` prompt first, and these commands
(listed by `h` where the machine has the card they need) drive the machine from one script:

| Command | What it does |
|---|---|
| `until TEXT` | run until COM1 prints TEXT (escapes as above; its spaces kept), then stop at the prompt again |
| `wait MS` | run MS milliseconds of machine time, then stop again |
| `key [down\|up] SPEC...` | the USB keyboard: press and release each key (or only press, or only release) |
| `type TEXT` | type TEXT on the USB keyboard, US layout (`\r` is Return), exactly as given whatever Caps Lock is |
| `mouse move DX DY`, `mouse to X Y` | the USB mouse: move it, or put the host's pointer at X, Y (in absolute mode the position, clamped to the card's limits; in relative mode the move from the last `to`) |
| `mouse down [B]`, `mouse up [B]`, `mouse click [B]`, `mouse wheel N` | its buttons, 1-5 (1, the left, by default), and its wheel |
| `screen FILE` | write the video card's last frame as a PPM |
| `text [FILE]` | show the OO-2's text layer's characters, or write the whole dump, as `--screen-text` |

While `until` or `wait` runs, what comes on stdin waits for the next prompt: it isn't typed. Anything that stops
the machine (a breakpoint, Ctrl-], the panel) ends the wait. After `r`, stdin is the machine's keys on COM1 again,
until a Ctrl-].

A key SPEC is `MOD+...+KEY`: a MOD is `ctrl`, `shift`, `alt`, `gui` (the left ones) or `rctrl`, `rshift`, `ralt`,
`rgui`; a KEY is a name (`a`-`z`, `0`-`9`, `enter`, `esc`, `backspace`, `tab`, `space`, `capslock`, `f1`-`f12`,
`printscreen`, `scrolllock`, `pause`, `insert`, `home`, `pgup`, `delete`, `end`, `pgdn`, `right`, `left`, `down`,
`up`, `numlock`, or a modifier's name), one printable character (shifted where the US layout needs it: `key A` is
Shift and A), or a HID usage in hex, `$HH`. So `key ctrl+c`, `key shift+tab`, `key down shift`, `key $29`.

`type` gives each letter in the case it is written in, whatever the USB card's Caps Lock is (the OO-2's card starts
with it on): as each letter's turn comes, it goes with Shift or without by the keyboard's Caps Lock light, so
`type ECHO MixedCase\r` prints `MixedCase`. `key capslock` still turns Caps Lock over, for a program that reads it,
and text typed after it is still exact. `key` presses the keys it names, as they are.

The USB input goes as the keyboard and mouse would send it, in machine time: one key change each 8 ms poll, a
character held back until the program has taken the last one, and each mouse change 8 ms after the one before, so
a click's press and release are two reports a program sees. It is sent as the machine runs, not while it is
stopped. This is what a program reading OODOS's input events (`IN_READ`) sees; COM1's keys are the console's.

```
printf '%s\n' 'until monitor: ? for its commands\r\n*' 'type 1000.100F\r' 'until 001000:' \
    'key ctrl+c' 'mouse click' 'wait 100' 'text screen.txt' 'screen screen.ppm' 'q' |
  emulator --machine oo2/0.15/oo-2.machine --clock 0 --halt
```

## Ben Eater's board

`machines/eater.machine` is the breadboard computer as it ends his series:
6522, 6551, a 16x2 LCD and a PS/2 keyboard; `machines/eater-lcd8.machine` is his first LCD wiring. Our test ROMs
run on them; Ben Eater's own programs are in the 6502 archive's `eater/src` (`make -C $SIX/eater`, with vasm), and
any 32 KB image for `$8000-$FFFF` can be named instead:

```
./build/release/apps/emu/emulator --machine machines/eater.machine test/host/roms/sermon.rom   # serial
./build/release/apps/emu/emulator --machine machines/eater.machine test/host/roms/kbd.rom      # LCD + keyboard
./build/release/apps/emu/emulator --machine machines/eater-lcd8.machine test/host/roms/lcd8.rom
```

The LCD is drawn as a box under the text. Keys go to whatever the program
is listening on: the serial port once it turns DTR on, the keyboard once
it enables CA1 interrupts.

## The OO-1

`oo1/1.0/backplane.machine` is the OO-1's design ([oo-1's hw/design.md](https://github.com/jeffersonjhunt/oo-1/blob/v1.0/hw/design.md))
as far as it is modelled: the W65C02S and north bridge (with the DS3231
real-time clock, set from the host's clock at start-up; `rtc` at the
`debug>` prompt shows it), 1 MB of RAM in four
modules, the 512 KB flash, the DMA controller, the video card ($C480: VGA
640x480 from 2 MB of its own memory, through an aperture at `$E00000`
(and bank 8 while the north bridge's AP8 is set) and a port on DMA
channel 1: text, bitmaps, tiles and sprites; `vram` at the
`debug>` prompt shows and writes that memory), the USB card
($C580: keyboard, mouse, game port; the WebUI types on it), the mass storage
card ($C380: an SD card behind an RP2350; `--sd FILE` puts a card image in its
slot, written through) and the Console card (the front
panel at $C700: its breakpoint and HALT stop at the debugger as "panel"), and
the serial card ($C300: a TL16C552A, COM1 the terminal, COM2 and the LPT;
`--lpt FILE` puts a printer on the LPT, its bytes appended to the file). The
serial card's W65C22S VIA is at $C340 (IRQL bit 6), with its two digital joysticks:
`LDA $C341` reads joystick 1, `LDA $C340` joystick 2, bits 0-4 up, down, left,
right and fire, 0 while pressed. The terminal app has no joystick of its own:
`joy 1 uf` at the `debug>` prompt holds joystick 1 up with fire pressed, `joy 1 -`
lets go, `joy` shows both. The WebUI drives them from gamepads, or keys. At reset the north bridge maps the top 16 KB of the flash at
$C000-$FFFF, read-only, so the ROM image is the whole flash with the BIOS in
its last 16 KB ($C800-$FFFF is visible; $C000-$C7FF is the I/O hole):

```
./build/release/apps/emu/emulator --machine oo1/1.0/backplane.machine oo1/1.0/bios.rom
```

The BIOS (oo-1's `backplane/bios`, here as the kit's `bios.rom`) copies itself into RAM block 63, switches W3
to the copy, turns on the video card's 80x30 text screen (IBM VGA font,
CGA colours) and starts the Woz Monitor on COM1; everything the monitor
prints goes to the screen as well (`--screen FILE` to see it). Its font is
CC BY-SA 4.0, not MIT: `oo1/1.0/LICENSE-CC-BY-SA-4.0.txt`.
`--apple-rom [N=]FILE` writes your own Apple IIe ROM into ROM A's image N (0-3,
0 if no number; hw/design.md, "ROM A's layout"): one 16 KB file of
`$C000-$FFFF`, or the two 8 KB halves as `CD,EF` (or two `--apple-rom`s);
`--apple-chars [N=]FILE` writes its 4 or 8 KB character ROM into set N.
`C806R` at the monitor copies the first good image into bank E and enters Apple II mode
([docs/EMULATOR_PLAN.md](https://github.com/jeffersonjhunt/ooe-6502/blob/9988ad11016dd514b0fee089e4198679e795c83b/docs/EMULATOR_PLAN.md)). Apple's ROMs are copyrighted: nothing here ships them.

`--sd FILE` puts a card image in the mass storage card's slot, written through
to the file. `C809R` at the monitor lists the card (a FAT card's root directory),
and `C80CR` loads its `/BOOT.BIN` at `$1000` by DMA and calls it. A program
booted this way prints through `$C80F` (ECHO) and can return to the monitor with
RTS. Make a card with `mkfs.fat -C card.img 32768` and `mcopy`.

`C803R` at the monitor runs the video demo from flash (oo-1's `backplane/bios/demo.s`):
a scrolling tile landscape, twelve bouncing sprites whose table is copied by DMA
every vertical blank, a caption layer and a palette fade. Any key goes back to
the monitor, with its screen as it was. `C680.C684` shows the
north bridge's windows (`00 01 02 7F 7F` after boot). Add
`--symbols oo1/1.0/bios.rom.lbl` for its labels in the debugger.

A machine is one line per chip; see `machines/apple1.machine` and
`components/machine/include/machine.h` for the format. Each chip or card a line
names is a registered device type (`components/machine/include/device_registry.h`,
the emulator's own in `builtin_devices.cpp`), so a new machine is a new file
and needs no emulator code: `machines/clock-proof/` is one, a CPU at 10.23 MHz
by its `clock cpu` line, RAM, an ACIA and a ROM of a few bytes. A relative ROM
image path in a description is looked for beside the description first, then
in the working directory, so a kit's file finds its images (`--machine
oo1/1.0/backplane.machine` needs no ROM argument); a ROM on the command line
replaces the first one.

## `.sid` files

`sidcheck` plays C64 `.sid` tunes (PSID and RSID) on the sound card, headless,
the way hw/design.md (".sid playback") has a host program do it: the tune
loaded through RAMDATA, a stub standing in for the C64's KERNAL, the clock
from the file, then CTRL RUN. There is no sound yet, so it reports what each
tune did to the SIDs: OK, PARTIAL (it wants a third SID, or a second one
where the card has none), SILENT, STALLED or JAM, with the frames played, the
voices that sounded, and the C64 I/O the tune reached that the card lacks:

```
./build/release/apps/sidcheck/sidcheck [--seconds N] [--song N] [--dump] tune.sid...
./build/release/apps/sidcheck/sidcheck --wav out.wav [--model 6581|8580] [--mute 23] tune.sid
```

`--dump` prints the SIDs' registers after each play call, for comparing with
a reference player. `--wav` writes the card's sound (sid.h's output stage:
the waveform DACs, envelopes, filter and mixer), 16-bit stereo at 48 kHz;
`--model` overrides the chip the file asks for, and `--mute` leaves voices out. Tunes are their composers' copyright: keep them in the
gitignored `test/host/fixtures/SIDs/`, where `test_sid_corpus` plays them all.

## Layout

```
components/
  emu_log/     TAG-scoped printf logging (EMU_LOGE/W/I/D; EMU_LOGV with EMU_TRACE)
  bus/         Bus (read/write for the CPU, poke for devices); Device; Decoder + NorthBridge
  cpu6502/     Cpu6502: NMOS 6502 / W65C02S, bus-cycle accurate
  cpu65816/    Cpu65816: the W65C816S (the OO-2's CPU), native and emulation modes, bus-cycle accurate
  devices/     Ram, Rom, Pia6821, Via6522, Acia6551 (W65C51N, Eater's), Tl16c552a and the SerialCard, BackplaneBridge and its Ds3231, the OO-2's Oo2Bridge (M2: vectored IRQs, revision 4's timebase, RTC and random source), the cards (M3: the DmaController's revision 4 with ASPACE, DSPACE and /TOPRAM, the SdCard's revision 2 with DATAW; M5: the UsbCard's revision 2 with four gamepads, the ConsoleCard's revision 2 with 24-bit EXAM and DEP by the external grant); Hd44780 and Ps2Keyboard on a 6522's pins
  machine/     Machine (built from a description), the device registry, Console, apple1::Io, load_image, load_hex
  debug/       Debugger and Debugger816 (the 65816's), disassembler (6502, 65C02, 65816), ld65 symbols (24-bit), BusTrace
  session/     Session: a machine run a budget of cycles at a time (the web app's core)
  capi/        ooe_c.h: a C API over Session (the Mac app's way in), ooe_capi
  test_api/    ooe::test_api's Rig and ooe/test_time.h, with the build tree's CMake package and ooe-test-api.pc
  timebase/    timebase.h: the master tick and the clock domains that count in it
machines/      plain-text machine descriptions (apple1.machine is the built-in default; eater*.machine; clock-proof/;
               w65c816-proof/, a W65C816S's; oo2-proof/, the OO-2's M1-M5 with its test ROM, test/host/roms/oo2proof.s)
oo1/1.0/       the OO-1 1.0 kit: bios.rom and its files, backplane.machine, the licences, MANIFEST
oo2/           the OO-2's kits, one folder a BIOS version (oo2/0.16 the newest, the dual-816 card's), each with its MANIFEST
ooap/          an ooap release, vendored (its MANIFEST; ooap.pin): the OO-AP's headers, bank 0's image, test vectors, GW-BASIC's data
apps/emu/      terminal keyboard/display, run loop, main
apps/sidcheck/ the .sid player
apps/trace_probe/ fixed OO-1 runs with every bus cycle digested, to compare a change's before and after
apps/web/      the WebAssembly module (embind over Session), its Dockerfile and node test
apps/web/ui/   the web app: TypeScript + Vite, MachinePort (its own README)
apps/mac/      the Mac app: SwiftUI over OOEKit over the C API, its XcodeGen project (its own README)
Package.swift  the core for the Mac app, built by Swift Package Manager
cmake/         roms.cmake: the kit (EMU_OO1_KIT); variants.cmake: the plain and testhooks libraries
test/host/     tests (test/host/README.md), the frozen cards in sd/
tools/         check.sh and the test map, fetch_fixtures.py, trace_diff.py, web_build.sh, release/, check_kit.py
docs/          testing.md, BUS_TRACE.md, MACHINE_PORT.md, PROFILE.md, mac-releasing.md
split/         6502-commit-map.txt
```

## The core

`ooe::emu::Cpu6502` works through a `Bus`:

```cpp
class Bus
{
public:
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t data) = 0; // CPU stores
    virtual void poke(uint16_t addr, uint8_t data);      // devices, loaders
    virtual uint8_t peek(uint16_t addr) const = 0;       // debugger: no side effects
};

Cpu6502 cpu(bus, Cpu6502::Model::W65C02S);   // or Model::Nmos6502
cpu.reset();          // the 7-cycle reset sequence; PC from $FFFC
unsigned n = cpu.step();  // one instruction; returns its cycles
cpu.irq();            // taken unless I is set; also ends WAI
cpu.nmi();
cpu.regs();           // pc, s, a, x, y, p
cpu.cycles();         // since construction
cpu.state();          // Running, Waiting (WAI), Stopped (STP)
cpu.set_observer(&o); // every access as a BusCycle, with SYNC and VPB
```

Every cycle is the one bus access the chip makes, dummy reads and NMOS
write-backs included, so a cycle count is just the number of accesses and
the traffic can be compared with a logic analyser. Both models pass Harte's
per-cycle tests and Dormann's functional tests (`test/host`). The NMOS
model runs the undocumented opcodes as the die does (LAX, SAX, DCP, the
unstable ANE and SHA with Harte's constants), for the sound card's 6510;
its twelve jams stop the CPU until reset. The W65C02S's undefined opcodes
are WDC's NOPs.


## Licence

MIT ([LICENSE](LICENSE)). The CPU core is derived from [gianlucag/mos6502](https://github.com/gianlucag/mos6502)
(MIT, `licenses/mos6502_LICENSE`). The sound card's MP3 codec is [lieff/minimp3](https://github.com/lieff/minimp3),
vendored unchanged in `third_party/minimp3` (CC0, `licenses/minimp3_LICENSE`). The OO-AP's MBF
arithmetic and its STR$ and VAL (`components/devices/ooap_math.cpp`, `ooap_text.cpp`) are derived from Microsoft GW-BASIC (1983; MIT, `licenses/gwbasic_LICENSE`). The kit's `bios.rom` holds the IBM
VGA 8x16 font from VileR's Ultimate Oldschool PC Font Pack, under CC BY-SA 4.0
([oo1/1.0/LICENSE-CC-BY-SA-4.0.txt](oo1/1.0/LICENSE-CC-BY-SA-4.0.txt)); the demo card carries GW-BASIC, under
Microsoft's MIT License ([oo1/1.0/LICENSE-gwbasic.txt](oo1/1.0/LICENSE-gwbasic.txt)). The One Off Endeavors
logo, in the video card's splash (`splash_rom.h`) and the OO-2 kits' flash page 8, is not MIT: all rights reserved
([TRADEMARKS.md](TRADEMARKS.md)).

[THIRD-PARTY.md](THIRD-PARTY.md) lists the third-party material here: what, from where, under which licence, in which
folder.

The One Off names and logos (One Off Emulator and the rest) are trademarks of One Off Endeavors, LLC, not under the
licence: [TRADEMARKS.md](TRADEMARKS.md).

## Links

http://en.wikipedia.org/wiki/MOS_Technology_6502

http://www.6502.org/documents/datasheets/mos/

http://www.mdawson.net/vic20chrome/cpu/mos_6500_mpu_preliminary_may_1976.pdf

http://rubbermallet.org/fake6502.c
