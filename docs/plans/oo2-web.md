# The OO-2 on the website: the plan

**Status: APPROVED by the owner (2026-12-05), with the eight questions decided as recommended.** Built unit by unit,
each merged on the owner's word; nothing is deployed or uploaded until the owner says so. Written from ooe-6502 main
`449fbbe`, oo-2's `hw/` and the live site as of 2026-12-05.

**Now (2026-12-13):** the page embeds kit `oo2/0.12` (BIOS 0.12: the monitor's dump of a range ending at `FFFFFF`
stops there) and boots the OODOS 2.8 card ([S10](#s10-the-oodos-28-card)). The kit's move from `oo2/0.11` touched what S2 lists below, and nothing else: the
labels the tests pin are 0.11's. The units before it record what was built on kit `oo2/0.9` and the OODOS 2.0 card,
as it was then.

## The owner's decisions (2026-12-05)

1. **A new OO-2 project page** on the website, with the emulator at
   `/projects/oo-2/emulator/`, as the OO-1 has. The page's text is the owner's to write or approve: a short draft is
   [below](#the-draft-project-page). It follows the OO-1's page's shape, but short. No logo or splash screenshots (the
   logo is all rights reserved).
2. **One WebUI source, one build per machine.** The machine is chosen at build time, so each page loads one WASM with
   one kit and shows only that machine's panels. **The OO-1's page stays exactly as it is.**
3. **The first cut boots the OODOS 2.0 card in the SD slot**, with the screen, the keyboard, sound, COM1 and the
   debugger. Apple IIe mode on the OO-2 is deferred. The card is published at
   `https://assets.oneoffendeavors.com/oo-2/oodos/2.0/oodos2-2.0.img.gz`, with `oodos2-2.0.sha256` beside it, outside
   `oo-1/catalogs/` (the only prefix the catalog Lambda watches).

## What is there already

The emulator core is most of the way there, and the page isn't:

- **The core runs the OO-2.** `Session` (`components/session/include/session.h`, 0.6.0) builds a machine from any
  machine file. It drives a `Cpu65816` when the file says `cpu w65c816s`, and gives `regs816()`, `peek_long()`,
  `physical_long()`, `resolve_long()` and the trace's bank byte. The screen is either card's: `video_frame()` is the
  OO-1's `VideoCard` or the OO-2's `DpVideo`, both 640x480 RGBA. The sound is either card's: `sound_engine()` is the
  OO-1's card's engine or `DpSound`'s, so `take_audio()` and `.sid` playback (`play_sid()`, through the firmware's
  `host_tune`) work on both. It also has the OO-2's DS3231 (inside `Oo2Bridge`), the USB card's revision 2 gamepads
  (`set_pad()`) and the Console card's revision 2 (24-bit, `Lights::addr_top` for A20-A23).
- **The bindings mostly don't reach it.** `apps/web/bindings.cpp` already shows either card's frame and has the
  gamepad calls. Everything else assumes the OO-1:
  - `regs()` is a 6502's;
  - `peek()`, `physical()` and `resolve()` take 16-bit addresses;
  - `lights()` is 32 floats (A0-A19);
  - the trace packs no bank;
  - `vram*()` and the video registers (`CTRL`, `SPLASH`) read only `VideoCard`.
- **One build, one machine.** `apps/web/CMakeLists.txt` makes one target, `oo1` (`oo1.mjs`, `oo1.wasm`,
  `createOO1`), embedding `EMU_OO1_KIT`'s `backplane.machine`, `bios.rom` and `bios.rom.lbl`. `cmake/roms.cmake`
  knows only the OO-1 kit. The OO-2 kits (`oo2/0.1`-`oo2/0.9`) are read only by the host suites.
- **The page is the OO-1's throughout.** Every place it assumes the OO-1:

| Where | The OO-1 assumption | On the OO-2 |
|---|---|---|
| `main.ts` | one page, every panel; the Apple bar, two Disk II rows, the BIOS row, the cartridge; "Turn the key to RUN … the OO-1" | the machine's own panels only |
| `port/wasm-port.ts` | `createOO1`, `oo1.mjs`, `/machines/backplane.machine`; `readMemory("cpu")` masks to `$FFFF`, `"io"` to `$FFF`; the trace's CPU address 16 bits; `MAX_BIOS` 512 KB; `caps` fixed | `oo2.mjs`, `/machines/oo-2.machine`; 24-bit reads; I/O `$0000-$FFFF` (`$F80000` up) |
| `port/machine-port.ts` | `Registers` is PC A X Y S P; `Lights.addr` A0-A19; `CARD` offsets 8-bit-address | 65816 registers; A0-A23 |
| `panel/panel.ts`, `ui/panel-state.ts` | 20 switches, 20 address lamps, `swr &= 0xFFFFF` | 24 switches and lamps, the TOPRAM lamp (design.md, "Front Panel") |
| `debugger/registers.ts` | PC(4) A X Y S P(2), NV-BDIZC | PC with PBR, C, X, Y, S, D, DBR at their widths, E, NVMXDIZC |
| `debugger/breakpoints.ts` | BPADDR 20 bits, refuses above `$FFFFF`; `NB_ID $C6FF`, `NB_MAP $C6A5` for bank 8 | BPADDR 24 bits (Console card revision 2), no bank 8 rule |
| `debugger/trace.ts` | CPU address 4 digits; I/O is `$C000-$C7FF` | the bank; I/O is `$F80000-$F8FFFF` |
| `debugger/devices.ts` | video `$C480`, USB `$C580`, sound `$C500` (SIDs, 6510), SD `$C380`, the IIe's switches, the Disk II | protocol cards at `$F89000` (video) and `$F8A000` (sound), SD `$F87000`, USB `$F8B000`, the bridge `$F8D000` |
| `debugger/vram.ts` | `VideoCard`'s 2 MB | `DpVideo`'s 8 MB (`DpCard::memory()`) |
| `ui/screen.ts` | Display follows the OO-1 video card's `CTRL`/`SPLASH` (read by the bindings from `VideoCard` only) | the same bits are `DpVideo`'s (`CTRL` bit 0, `SPLASH` bit 0): a bindings change, no UI change |
| `ui/apple-bar.ts`, `ui/cartridge.ts`, `ui/disk-bar.ts` | Apple II mode, the IIe ROM, two Disk II drives | hidden (deferred) |
| `ui/sid-bar.ts` | Play .sid on the sound card | works as it is (the engine is shared) |
| `ui/sd-bar.ts` | the demo card from `core/demo-card.img.gz`, OODOS 1.0.1's | the OODOS 2.0 card from S3, checked by its sha256 |
| `ui/catalog.ts` | `VITE_CATALOG_BASE` = `oo-1/catalogs/` | none (deferred) |
| `ui/bios.ts` | your own BIOS, up to 512 KB, base64 in localStorage | hidden (deferred): 2 MB is 2.8 MB of base64, half of an origin's localStorage |
| `ui/dom.ts` `prefs`, `ui/disk-store.ts` | localStorage `oo1.*`, IndexedDB `oo1` | per machine (question 2) |
| `ui/toolbar.ts`, `index.html` | "OO-1 / One Off One", "OO-1 Workbench", the OO-1 project page link | "OO-2 / One Off Two" |
| `crt/key-strip.ts` | F1-F10, Ins | and Break (Pause): OODOS 2.x's Break, which a Mac keyboard has no key for |
| `ui/joysticks.ts` | gamepads to the serial card's VIA ports | the same: the OO-2 has the ports (`joyports`); its USB gamepads deferred |
| `scripts/copy-core.mjs` | `oo1.*`, the OO-1's licences, the demo card from `test/host/sd/demo.sparse` | `oo2.*`, the OO-2's licences, no card |
| `vite.config.ts` | the core's hash over `oo1.*` and the demo card | over that machine's core |
| `playwright.config.ts`, `e2e/` | one page at `:4173`, `OO1_BASE_URL` | a second page and its own specs |

**The WebUI has no disassembler.** The 65C02/65C816 split there is the registers, the trace and the breakpoints
only. The emu app's `Debugger816` is the terminal debugger's and isn't in the page.

## How the machine is chosen

**One source, one build per machine.** The choice is made in three places:

- **CMake:** two targets in `apps/web/CMakeLists.txt`.
  - `oo1`, unchanged: the same flags and embedded files, so `oo1.mjs` and `oo1.wasm` are built as now.
  - `oo2`: `oo2.mjs`, `oo2.wasm` and `createOO2`, embedding `oo2/0.9`'s `oo-2.machine` as `/machines/oo-2.machine`,
    and its `bios.rom` and `bios.rom.lbl`.
  - Both link the same `emu_session`, so the second costs a link, not a second compile.
- **The page:** `VITE_MACHINE=oo1|oo2` (default `oo1`), read once, in a new `src/machine.ts`, into a **profile**:
  - its name and wordmark;
  - its core's file names and factory;
  - its machine file;
  - the storage prefix;
  - the panel's width (20 or 24) and lamps;
  - which Settings rows and bars it has: BIOS, IIe ROM, Disk II, SD, .sid, joysticks, catalog;
  - its card: the URL and sha256, or the built-in demo card;
  - whether it starts on.

  `main.ts` builds only what the profile names. The profile is a compile-time constant (Vite's `define`), so the
  other machine's branches fold away. The OO-1 build is the same code with the OO-1's profile, which says what
  `main.ts` does today.
- **The build:** `copy-core.mjs` and the Vite build take `VITE_MACHINE`. Each machine builds into its own `dist`, so
  both can be served side by side for e2e.

**The OO-1's page stays as it is.** Its profile is today's behaviour written as data. The guard is the OO-1's e2e
suite and vitest, **unchanged and unedited**, passing on the OO-1 build in every unit. No existing spec file is
edited by this plan. A spec that needed an edit to pass would mean the OO-1's page changed, and that unit stops
there. Also checked in every unit: the OO-1 build's `version.txt`-relevant outputs (`oo1.mjs`, `oo1.wasm`) still
come from the same CMake flags. Their bytes change only where `bindings.cpp` itself changes.

## The units

Each unit is one branch off main, in its own worktree, checked on its own with `tools/check.sh changed main`, and
merged on the owner's word before the next starts. Every unit touches `apps/web/` (label `web`), so the gate's
`web` steps run in each:

- `wasm` (both targets, from W1);
- `vitest`;
- `page-build`;
- `e2e` (Chromium, whole);
- `e2e-webkit-smoke`.

From W2 on, `tools/check.sh` gains the OO-2 page's steps beside them:

- `page-build-oo2`;
- `e2e-oo2` (Chromium, whole);
- `e2e-oo2-webkit-smoke`.

`check.sh` is changed once, in W2, so that change is paid once.

### W1: the WASM build per machine, with the OO-2 kit embedded

- **Files:**
  - `apps/web/CMakeLists.txt`: the `oo2` target. `EMU_OO2_KIT` (`oo2/0.9`) is set here, not in `cmake/roms.cmake`:
    a change under `cmake/` chooses every suite (`all`), and only the web build reads it.
  - `apps/web/bindings.cpp`, as built: what the page needs to run the OO-2:
    - `cpu()`, the machine's CPU name;
    - `regs816()`, the 65C816's registers, and `peekLong()`, a 24-bit read;
    - `videoCtrl()` and `videoSplash()` from `DpVideo` too, so Display follows the OO-2;
    - `lights()` 36 long on the OO-2, A20-A23 after the 32; still 32 on the OO-1;
    - `peekIo()` over `$0000-$FFFF` on the OO-2 (`$F80000` up), `$000-$FFF` on the OO-1 as before.
  - `apps/web/test/boot-oo2.mjs`: the OO-2's node test, as `boot.mjs` is the OO-1's. It boots the embedded BIOS in
    one-frame budgets to "OO-2 BIOS 0.9" and the monitor's `*` on COM1, with no card. It checks:
    - an examine at a 24-bit address;
    - that `videoFrames()` moves and the frame isn't blank;
    - that `takeAudio()` gives samples while the splash's sound plays;
    - the panel's lights carry A20-A23;
    - the emulated MHz, printed (not asserted: a measurement, see the risks).
  - `tools/web_build.sh`: its comment names both outputs (the build already builds every target).
  - `tools/test-map.txt`: `oo2/0.9/` gains `web` (the page now embeds it). As built, the kit's map line is what
    chooses the web steps for a change to the kit.
- **Tests:** `web_boot` (unchanged) and a new `web_boot_oo2` ctest under node, both in `ctest --preset web`.
- **Gate:** the `web` steps; and `oo2/0.9`'s suites, if the map line is counted as touching it. As built, the kit's
  map line chooses the web steps.
- **Risk:** low. The `oo1` target's flags don't change. The one real unknown is **speed**: no one has measured the
  65C816 core with the protocol cards under WASM. The OO-1 asks for 8.18 MHz, and WebKit was
  measured running it at about 4.8 MHz (2026-10-27). The OO-2 asks for 10.23 MHz. W1 prints the figure under node; if it is far below the clock, that goes to
  the owner before W2, not into a fix loop.

### W2: the UI's machine profile: which panels for which machine

- **Files:**
  - **The profile:** `src/machine.ts` (new) and its test.
  - **The page:** `main.ts` builds from the profile.
  - **The port:** `port/wasm-port.ts` takes the profile's core, machine file and caps. Its masks follow the profile:
    `"cpu"` reads go through `peekLong` on the OO-2, `"io"` covers `$0000-$FFFF` (both W1's bindings).
  - **Storage:** `ui/dom.ts` and `ui/disk-store.ts` take the prefix (question 2).
  - **The front panel:** `panel/panel.ts` and `ui/panel-state.ts` take 24 switches and lamps, and the TOPRAM lamp.
  - **The name:** `ui/toolbar.ts` and `index.html` show it. The title and meta come from a Vite HTML transform.
  - **The power hint:** its words name the machine.
  - **The build:** `scripts/copy-core.mjs` copies `VITE_MACHINE`'s core and its licences:
    - the OO-2's: MIT, the CC BY-SA font from `oo2/0.9/LICENSE-CC-BY-SA-4.0.txt`, minimp3, mos6502 (the 6502 core is
      still linked) and the page fonts;
    - no GW-BASIC, no demo card.
  - **The build config:** `vite.config.ts` hashes that machine's core.
  - **The e2e config:** `playwright.config.ts` serves the OO-2's `dist` on a second port, with its own projects
    (`oo2-chromium`, `oo2-webkit`) over `e2e/oo2/`, and `OO2_BASE_URL` for a published page. The OO-1's projects and
    specs stay as they are.
  - **The gate:** `tools/check.sh` gets the OO-2 steps (above), and `tools/test-map.txt` gets rules for the new
    files.
- **What the OO-2 page shows** (first cut):
  - the toolbar;
  - the monitor (Terminal and Display);
  - the status strip;
  - the 24-bit front panel;
  - Settings with SD, Play .sid, Joysticks, Phosphor and About;
  - the debugger.

  Not shown: the Apple bar, the Disk II rows, the BIOS row, the IIe ROM rows and Catalog….
- **Tests:**
  - vitest for the profile (each machine's rows and caps), for the panel at 24 bits, and for the prefs prefix;
  - `e2e/oo2/boot.spec.ts` (`@smoke`): the key to RUN, the banner and `*` on Terminal, no OO-1-only panel in the
    page, the 24 switches. On WebKit it prints the OO-2's emulated speed: a printed measurement, never an assertion.
- **Gate:** the `web` steps and the new OO-2 steps.
- **Risk:** medium. `main.ts` is the one file both pages share most, and the profile has to say exactly what the
  OO-1 page does today. The unedited OO-1 suite is the guard.

### W3: the OO-2's screen, keyboard and sound

- **Files:**
  - `crt/key-strip.ts`: a Break key (HID Pause, `0x48`) on the OO-2's strip. OODOS 2.x's Break, twice for the
    monitor, needs it on a Mac.
  - `main.ts`: the OO-2's monitor labels, "DISPLAY · VGA 640×480" as on the OO-1.
  - `ui/screen.ts`: unchanged; W1's bindings give it the OO-2's `CTRL` and `SPLASH`.
  - The Caps Lock note: the OO-2's keyboard starts with Caps Lock on (the User's Guide, chapter 1).
- **What should need no change**, checked by tests rather than assumed:
  - the VGA scene (the same 640x480 frame);
  - the speaker and the sound button (`takeAudio()` from `DpSound`'s engine);
  - Play .sid;
  - COM1 on the Terminal (the serial card, TL16C552A, as on the OO-1);
  - the USB mouse (the OO-2's USB card is revision 2 of the same card).
- **Tests:** `e2e/oo2/screen.spec.ts`, `sound.spec.ts` and `keys.spec.ts`:
  - **The screen:** after power-on, Display shows the splash and then the BIOS's text layer (pixels not blank; the
    screen switch follows). The specs wait for `SPLASH` to clear before expecting the BIOS's screen: the OO-2's `*`
    prompt comes at about frame 17, under a 5-second splash.
  - **Sound:** the audio graph receives non-silent samples while the splash's sound plays; a `.sid` plays.
  - **Keys:** a key typed on Display reaches the monitor through the USB card.
- **Gate:** the `web` steps and the OO-2 steps.
- **Risk:** low to medium. If the protocol card's splash timing differs from the OO-1's, Display may come up before
  the first frame (the same accepted race as the OO-1's demo, `webui-decisions`). The tests wait on the frame, not on
  a time.
- **As built** (2026-12-05), with what the owner approved from W1 and W2 folded in:
  - **The profile** (`src/machine.ts`) gained `usbIo`, `breakKey` and `keyboardNote`.
  - **The mouse:** `sendMouse` and `mouseAbsolute` read the USB card's MCTRL, MAXX and MAXY at the profile's
    `usbIo`: `$580` (`$C580`) on the OO-1, `$B000` (`$F8B000`) on the OO-2. Before, they read the OO-1's offsets on
    both, which on the OO-2 land at `$F80590`. A vitest on the OO-2's real core
    (`port/wasm-port-oo2.test.ts`) puts the card in absolute mode with a MAXX of its own and reads MX back.
  - **Break:** the key strip's Break (HID Pause) comes after Ins on the OO-2 only. The OO-1's strip is as it was.
  - **Caps Lock:** Display's label says, on the OO-2, that Caps Lock is on from power-up (kit 0.9's USB card,
    revision 2). The specs are written knowing it: `ver` typed comes as `VER`, and Shift gives small letters.
  - **The splash:** the page puts SPLASH's bit 0 on the screen as `data-splash` (`on`/`off`), on both pages. The
    specs wait for it to go on and then off before they look for the BIOS's screen. The OO-2's `*` prompt (or OODOS's)
    comes on COM1 at about frame 17, under a 5-second splash.
  - **The card for the tests:** W3's specs boot OODOS 2.0, so `tools/fetch_oo2_card.py` is built here, not in W5
    (W5's other parts are unchanged). The specs run it and put the card in the slot as a visitor's card; W5 gives the
    page the card itself.
  - **The specs:** `e2e/oo2/keys.spec.ts` (typing at OODOS's shell; Break once restarts the shell, twice is the
    ROM's monitor), `screen.spec.ts` (the splash, then OODOS's text on Display, and VER's answer lighting rows that
    were dark) and `sound.spec.ts` (the splash's sound heard; a `.sid` played and stopped). Their helpers are in
    `e2e/oo2/oodos.ts`. No COM1 or mouse e2e: COM1 is the Terminal every OO-2 spec reads, and the mouse is the
    vitest above.
  - **The TOPRAM lamp** stays dark until W4's change to the core and the bindings.

### W4: the debugger for the 65C816

- **Files:**
  - **The bindings**, for the debugger (`regs816()`, `peekLong()` and the 64 KB `peekIo` came in W1):
    - `physicalLong`;
    - `resolveLong`;
    - the trace's bank (a fifth word a row, so the OO-1's four stay as they are);
    - `vramSize`, `vramPeek` and `vramPoke` reaching `DpVideo`'s memory (`DpCard::memory()`, 8 MB);
    - with the core, the TOPRAM lamp's state, so the lamp W2 drew lights: it stays dark until this change.
  - **The port:** `port/machine-port.ts` gets a `Registers816` (PC, PBR, C, X, Y, S, D, DBR, P, E) beside
    `Registers`, and `FrameState.regs816`, plus `TraceRow.bank`. `port/wasm-port.ts` and `port/fake-port.ts` follow.
  - **The CPU tab:** `debugger/registers.ts` shows the 65C816's set when the profile says so. The widths follow E,
    M and X; the flags are NVMXDIZC, or NV-BDIZC with E set.
  - **The trace:** `debugger/trace.ts` shows `bb:aaaa`, and treats `$F80000-$F8FFFF` as I/O on the OO-2.
  - **Breakpoints:** `debugger/breakpoints.ts` holds them to 24 bits on the Console card's revision 2. The OO-1's
    20-bit rule and its bank 8 rule stay for the OO-1. Saved breakpoints are per machine by the prefix.
  - **The Devices tab:** `debugger/devices.ts`, for the OO-2 only:
    - the device protocol's header for the video and sound cards (ID, DP_MAGIC, class, firmware, memory, READY, the
      rings' heads and tails);
    - the SD card's registers at `$F87000`;
    - the USB card's;
    - the clock, the timebase and the random source (the bindings already read the OO-2's DS3231);
    - VRAM over `DpVideo`'s memory.

    The OO-1's sections stay the OO-1's. The decoded command and event records are deferred.
- **Tests:**
  - vitest for registers (both CPUs; E/M/X widths), the 24-bit breakpoint rules, and the trace's bank;
  - `e2e/oo2/debugger.spec.ts`:
    - Halt shows a PBR-qualified PC;
    - a breakpoint at a 24-bit ROM address fires, with the panel lamps matching;
    - Step goes one instruction;
    - the Devices tab names both protocol cards.
- **Gate:** the `web` steps and the OO-2 steps.
- **Risk:** medium. The trace's row grows for both machines, so the OO-1's trace must read the same: its unedited
  `debugger.spec.ts` is the guard.
- **As built** (2026-12-05):
  - **The core:** `ConsoleCard::Lights::topram` (console_card.h 0.3.0): revision 2's TOPRAM lamp, the share of
    cycles with /TOPRAM low, or halted, whether the cycle shown had it. `test_console_card`'s
    `revision_2s_topram_lamp` holds it (an EXAM with CTRL's TOPRAM; a DMA copy into the RAM under the top megabyte).
  - **The bindings:** `lights()` is 37 long on the OO-2 (A20-A23, then TOPRAM); `physicalLong()` and
    `resolveLong()`; `vramSize()`, `vramPeek()` and `vramPoke()` reach `DpVideo`'s 8 MB. The trace's fifth word
    (the bank) is the OO-2's only: the OO-1's rows stay four words, byte for byte, so `boot.mjs` is unchanged.
  - **A correction:** the plan said the bindings already read the OO-2's DS3231. They didn't: `rtc()`,
    `timebase()` and `random()` read `Session::bridge()`, which is null on the OO-2 (its clock is revision 4's model
    inside `Oo2Bridge`). They now read that model there too, so the Devices tab's clock works on the OO-2.
  - **The port:** no new calls. `physical()` and `resolve()` go to `physicalLong`/`resolveLong` on the OO-2;
    `FrameState.regs816`, `TraceRow.bank` and `Lights.topram` are optional fields, present on the OO-2 only.
  - **The debugger:** `debuggerPane(port, { wide })`, from the profile's `cpuBits`. The CPU tab shows PBR:PC, C (A
    while M is set, B in its title), X, Y, S, D, DBR and P, an E lamp, and NVMXDIZC or NV-BDIZC. Breakpoints on
    the OO-2 are always a CPU address or label, resolved and turned into A0-A23; none is refused (`describe24`).
    Devices is `devices-oo2.ts`: the protocol header of both protocol cards, the video card's CTRL and SPLASH, its
    8 MB, the SD card, the USB card (with its pads) and the clock. The OO-1's view shares only extracted row
    helpers (`usbCardRows`, `sdCardRows`, `clockStateRows`).
  - **The TOPRAM lamp** now lights from the core.
  - **Tests:** `test_console_card`; `boot-oo2.mjs` (the trace's bank, physicalLong, resolveLong, TOPRAM, 8 MB of
    vram, the clock, and a fetch breakpoint at a ROM address halting on PBR:PC with the lamps matching);
    `debugger/oo2.test.ts` and a real-core case in `port/wasm-port-oo2.test.ts`; `e2e/oo2/debugger.spec.ts` (Halt
    and Step, a breakpoint at `putc`, $FF0786, the trace, Devices).

### W5: the SD slot loads the OODOS 2.0 card from S3, checked by its sha256

- **Files:**
  - **The card:** `src/machine.ts`'s OO-2 profile names the card:
    - the URL `https://assets.oneoffendeavors.com/oo-2/oodos/2.0/oodos2-2.0.img.gz`;
    - the gzip's sha256, pinned in the source: `455ae1224b549823f0fd0c0c1dcb834ccb81c041c20e9dac6ea61ccce242595c`;
    - the image's sha256: `94abe02bd0647256a9e6ac5bb5e578d0202d3d5d63e4d7b5472aa824d1e72419`.
  - **Fetching it:** `ui/sd-bar.ts`'s `fetchDemoCard` gains a check. SubtleCrypto's SHA-256 over the downloaded bytes
    must match the pinned sum before `ungzip`. A mismatch, or a failed fetch, says so in the SD row, and the slot
    stays empty, so power-on is the ROM's monitor ("boot: SD: no card"). The OO-1's card path is unchanged (no
    check, same file).
  - **The order:** `main.ts` loads the card as the OO-1's demo card is loaded. It isn't waited for. A card the
    visitor inserts first stays in. `?sd=empty` leaves the slot empty.
  - **A local copy for tests:** `tools/fetch_oo2_card.py` (question 4; built in W3, whose specs need it) fetches
    the `.img.gz` once into `build/cards/` and checks the pinned sums. The OO-2 e2e routes the S3 URL to it (Playwright `page.route`), so no
    test depends on the network or on CORS.
- **Tests:**
  - vitest: a matching sum loads; a wrong sum, a 404 and a non-gzip each refuse with their words.
  - `e2e/oo2/oodos.spec.ts` (`@smoke` for the first case):
    - power-on boots to `SYSTEM:/> ` (the User's Guide, chapter 1);
    - `VER` names OODOS 2.0;
    - `DIR` lists the system volume;
    - Break twice reaches the monitor's `*`;
    - Save gives the card back with the machine's writes;
    - with `?sd=empty`, power-on says "boot: SD: no card".
- **Gate:** the `web` steps and the OO-2 steps.
- **Risks:**
  - The card is OODOS 2.0's, made for BIOS 0.9 (the kit). A later kit is a re-vendor with its own check.
  - CORS on the assets site allows the site, www, staging and local origins (checked 2026-12-05:
    `access-control-allow-origin: https://oneoffendeavors.com` on the card), so the published page can fetch it.
  - Local e2e never fetches it.
  - The image is 17,237,504 bytes unzipped (the gzip's trailer), about half the OO-1's 32 MB demo card.
- **As built** (2026-12-05):
  - **The card, in one place:** `apps/web/ui/src/oo2-card.json` (the URL and both sha256s: OODOS 2.0's on kit
    `oo2/0.9` here, 2.2's on `oo2/0.11` since S2). `src/machine.ts`'s `OO2_CARD` and `tools/fetch_oo2_card.py` both read it, so a new card is a change
    to that file (and the specs' version texts). The slot's name is the URL's, without `.gz`.
  - **Fetching it:** `ui/sd-bar.ts`'s `fetchPublishedCard`, beside the OO-1's `fetchDemoCard` (unchanged). SubtleCrypto
    checks the gzip's sum before anything is unzipped, then the image's. A server that sent it unzipped is checked by
    the image's alone. A failed fetch (offline, or refused by CORS) says "assets.oneoffendeavors.com didn't answer".
    SubtleCrypto needs a secure context: https or localhost. `demo()` takes the card's name and words, which are the
    OO-1's when not given.
  - **The order:** `main.ts`, as for the OO-1's demo card: not waited for, `?sd=empty` leaves the slot empty, and a
    visitor's card put in first stays in.
  - **The specs:** `e2e/oo2/oodos.ts`'s `test` answers the page's requests to the assets site, on a page served from
    this computer. The card's request gets the copy in `build/cards/`, and any other is refused. A published page
    fetches the real card. `oodos.spec.ts`:
    - the card in by itself (`@smoke`): `VER` and `DIR` (`SYSTEM/` and the count line);
    - Save after `MKDIR W5`;
    - a gzip that isn't the card, refused with the row's words, power-on then at the monitor.

    "Break twice reaches the monitor" is `keys.spec.ts`'s (W3), and `?sd=empty`'s "SD: no card" is `boot.spec.ts`'s,
    which now also checks that the card isn't fetched. W2's and W4's specs that expect the monitor (`boot`,
    `debugger`, `sound`) go to `?sd=empty`. W3's `keys` and `screen` boot the page's own card, not a file input.
  - **A correction:** the assets bucket's CORS lists seven origins: the site, www,
    staging, and `localhost`/`127.0.0.1` on 5173 and 4173. The OO-2's e2e page is on 4174 and astro's dev server on
    4321, which aren't listed. The e2e doesn't need them (the route), but a local preview of the OO-2 page on 4174
    can't fetch the card. Adding them is a change to the assets bucket, for the owner.

### W6: the OO-2 page's e2e suite rounded out

The units above each bring their own specs. W6 makes the OO-2's suite whole for staging:

- `e2e/oo2/layout.spec.ts`: the page fits at 1280x860 and on a Retina Mac, the drawer, no horizontal scroll.
- `e2e/oo2/panel.spec.ts`: LOAD ADRS, EXAM and DEP at a 24-bit address, the keyswitch's LOCK, START.
- `e2e/oo2/publish.spec.ts`: against `OO2_BASE_URL` only. The back link goes to `/projects/oo-2/`, `version.txt`
  names the kit and the card, and there is no Catalog….
- The `@smoke` set is chosen for WebKit.
- The OO-1's specs are left as they are.

- **Files:** `e2e/oo2/*.spec.ts`, `e2e/oo2/ui.ts` (the OO-2's helpers: `powerOn`, `atPrompt`, `typeLine`).
- **Gate:** the `web` steps and the OO-2 steps. Expect the OO-1's counts unchanged from main's, and the OO-2's own.
- **Risk:** low. The flakiness budget is the OO-1's: one retry, counted.
- **As built** (2026-12-05):
  - **The helpers:** `e2e/oo2/ui.ts` has the monitor's: `atMonitor` (`?sd=empty`, the key to RUN, the `*`),
    `atPrompt`, `typeLine` (on Terminal), `lamp`, and `powerOn` from the OO-1's `e2e/ui.ts`. OODOS's stay in
    `oodos.ts`, whose `test` every OO-2 spec uses. W2's and W4's specs keep their own copies of `atMonitor`.
  - **`layout.spec.ts`:** at the project's window (1280x860; WebKit's Retina Mac, 1440x800 at 2x) the 24 switches,
    A0-A23 and TOPRAM all inside the window, in order and not overlapping, no sideways scroll, the keyswitch in view;
    the drawer beside the page (Settings to About's last line; the 65C816's registers inside it); the strip's "Load in
    Settings" going to the SD card (the OO-2 has no ROMs section); and at 1024, 768 and 390 px the panel scaled to
    fit, the phone's keyswitch still touch-sized.
  - **`panel.spec.ts`:** HALT latching a 24-bit address, CONT stepping through the ROM's code with A23 held; LOAD
    ADRS, DEP and EXAM at `$123456` (A20 set), seen by the monitor; the keyswitch: LOCK ignoring HALT and START, OFF
    dark (A20, A23, TOPRAM), RUN a cold start, and START at RUN restarting the BIOS.
  - **`publish.spec.ts`:** `oo2.mjs` and `oo2.wasm` fetched with the build's `?v=`, nothing of the OO-1's core; the
    back link `/projects/oo-2/` and no Catalog…; About's card line; the page served without its trailing slash. With
    `OO2_BASE_URL` only (defined only then, so a local run neither runs nor skips it): `version.txt` names the
    ooe-6502 commit (40 hex digits), the kit (`oo2/x.y`) and the card's file and gzip sha256.
  - **About:** one line on the OO-2's page only, from the profile's card: "OODOS's card is fetched from
    assets.oneoffendeavors.com, and its sha256 is checked before it goes in the slot." A vitest holds it, and holds
    the OO-1's About without it.
  - **Corrections:** a panel EXAM in the ROM's bank reads `$FF`: the ROM is the CPU card's own, not on the backplane
    the panel's cycles take (`console_card.h`), so the panel's 24-bit case is RAM above the first megabyte. On the
    Retina Mac the keyswitch is partly below the fold (the OO-1's page is the same, lower still), so only 1280x860
    asks for it wholly in view.
  - **WebKit's smoke set** (`@smoke`): W2-W5's eight, and three from W6: the layout at the Retina Mac's size, the
    keyswitch, and the core's version (and, published, `version.txt`).

### S1: the site

The website's own unit, made outside this repository: the OO-2 project page (the draft below, once the owner has
edited it), a line on the OO-1's page that links it, the privacy page's emulator section naming both emulators, and
this repository's OO-2 build published at `/projects/oo-2/emulator/`, built with `VITE_MACHINE=oo2`,
`VITE_HOME_URL=/projects/oo-2/` and no catalog. Its `version.txt` names the ooe-6502 commit, the kit and the card with
its sha256. The OO-1's page stays as it is. The OO-2 e2e runs against the built site (`OO2_BASE_URL`).

### S2: kit oo2/0.11 and the OODOS 2.2 card

The owner's call (2026-12-06): the page moves to the kit and card the Mac app's M7 moved to, with OODOS 2.2's
release (Tab completion in the shell). Branch `feat/web-oo2-2.2`, then the site's unit.

- **Files:**
  - `apps/web/CMakeLists.txt`'s `EMU_OO2_KIT` and `ui/scripts/copy-core.mjs`'s `OO2_KIT`: `oo2/0.11`.
  - `apps/web/ui/src/oo2-card.json`: `https://assets.oneoffendeavors.com/oo-2/oodos/2.2/oodos2-2.2.img.gz`, the
    gzip's sha256 `3de91a5466f1a61a31a741e6db248a927e1eaf14762f97ce70a413510c2ff63e`, the image's
    `8ec37b30a699aceac8bc430d7eaf122d27c7805313d179341e240a60bfc94671`.
  - `tools/test-map.txt`: `web` moves from `oo2/0.9/` to `oo2/0.11/` (and its LICENSE).
  - The website's build reads the kit from the checkout's `EMU_OO2_KIT`, so the two can't drift.
- **What the tests see change:**
  - the banner, "OO-2 BIOS 0.11";
  - `VER`, "OODOS 2.2 build 21; ROM BIOS 0.11; the shell 4";
  - the ROM's labels, which moved with its build: `putc` is `$FF0790` (was `$FF0786`), `monitor_entry` `$FF04B8`
    (was `$FF04B5`) in `e2e/oo2/debugger.spec.ts`, `test/boot-oo2.mjs` and `port/wasm-port-oo2.test.ts`.

  Nothing else: the monitor's prompt, "SD: no card", Caps Lock on from power-up (now the USB card's firmware 1.1's,
  as BIOS 0.11 and OODOS 2.1 on have it), Break and Break twice behave as on 0.9.
- **Gate:** the `web` steps and the OO-2 steps, as in each unit.
- **Risk:** low. `EMU_OO2_KIT` is a cache variable: a build directory configured before S2 keeps `oo2/0.9` until
  it is reconfigured with `-DEMU_OO2_KIT=` or made afresh.

### S3: the OODOS 2.3 card

The owner's call (2026-12-08): the page boots OODOS 2.3's release (jobs, redirection, OOBASIC). The kit stays
`oo2/0.12`, and the Mac app stays on 2.2's card. Branch `feat/web-oo2-2.3`, then the site's unit.

- **Files:** `apps/web/ui/src/oo2-card.json`: `https://assets.oneoffendeavors.com/oo-2/oodos/2.3/oodos2-2.3.img.gz`,
  the gzip's sha256 `3e7ffe53c5ee652968b599dd2d100826d2e5b3245d91ff29cdfa936b2f2ff6ac`, the image's
  `63221d30df7c76528bf6e40bbeea60318c5cfa86a691c7049730b0d425402e85`.
- **What the tests see change:** `VER`, "OODOS 2.3 build 39; ROM BIOS 0.12; the shell 5" (`e2e/oo2/keys.spec.ts`,
  `screen.spec.ts`). Nothing else.
- **A returning visitor** gets the new card at their next load of the page: no card is kept in the browser, so
  there is nothing to move over. A card they saved is a file of their own, which Insert… takes as before.

### S4: the OODOS 2.3.1 card

The owner's call (2026-12-08): the page boots OODOS 2.3.1, whose programs load fast (OOBASIC in 0.4 s, not 5). As S3:
only the card and the words change, and the core's bytes don't. Branch `feat/web-oo2-2.3.1`, then the site's
unit.

- **Files:** `apps/web/ui/src/oo2-card.json`:
  `https://assets.oneoffendeavors.com/oo-2/oodos/2.3.1/oodos2-2.3.1.img.gz`, the gzip's sha256
  `5a4dfaf8ba748a50fa16ad6d45b9131ee6e7ca0c9e3163ed651746dfdbf9f235`, the image's
  `fff061b92068d63d1c89873077b8b12355dd5221753f782329460d40caaef1ad`.
- **What the tests see change:** `VER`, "OODOS 2.3.1 build 41; ROM BIOS 0.12; the shell 5".

### S5: the OODOS 2.4 card

The owner's call (2026-12-09): the page boots OODOS 2.4 (a `&` job that wants the screen or keys waits for `FG`;
OOBASIC's faster file writes). As S4: only the card and the words change, and the core's bytes don't. Branch
`feat/web-oo2-2.4`, then the site's unit.

- **Files:** `apps/web/ui/src/oo2-card.json`: `https://assets.oneoffendeavors.com/oo-2/oodos/2.4/oodos2-2.4.img.gz`,
  the gzip's sha256 `ed8b3f458835372631c8e1540aa2b262df21e37fc21768770ad349d212ebd7d3`, the image's
  `7ac44033816a31baa1160c5315c9c48ba5de54487ba1b1f17d54469bfd2df1de`.
- **What the tests see change:** `VER`, "OODOS 2.4 build 43; ROM BIOS 0.12; the shell 5". No test reads OOBASIC's
  bytes free.

### S6: the OODOS 2.5.1 card

The owner's call (2026-12-10): the page boots OODOS 2.5.1. 2.5 brought EDIT, a full-screen text editor (`-` switches
the rule, MOUNT's and OOBASIC's `/` switches deprecated); 2.5.1 puts the mouse in absolute mode, so the host's pointer
moves EDIT's, shows D-Flat's busy signal as an hourglass pointer and a status message, makes the text cursor blink in
the text's colour, and loads files over twice as fast. The page's production deploy waited for it. As S4: only the
card and the words change, and the core's bytes are main's (with main's USB mouse fix, merged in). Branch
`feat/web-oodos-2.5`, then the site's unit. The kit stays `oo2/0.12`.

- **Files:** `apps/web/ui/src/oo2-card.json`:
  `https://assets.oneoffendeavors.com/oo-2/oodos/2.5.1/oodos2-2.5.1.img.gz`, the gzip's sha256
  `2806505d40e5287638de56f5e910022b31c56e8f6192cb96786c7f03ee10e66b`, the image's
  `a6f17ec7758448f6d2c173cab9bfd7b6569c93ece3d3c5df27713119ebd4437b`.
- **What the tests see change:** `VER`, "OODOS 2.5.1 build 45; ROM BIOS 0.12; the shell 5".
- **The mouse in a program:** `e2e/oo2/mouse.spec.ts` opens EDIT and moves the host's pointer: EDIT's pointer follows
  it, and a click on File opens the menu. Chromium only: at WebKit's slower speed a quick click can fall between two of
  D-Flat's polls of the buttons, which it reads as state.

### S7: the OODOS 2.6 card

The owner's call (2026-12-10): the page boots OODOS 2.6. 2.6 gives MOUNT and OOBASIC `-` switches beside their `/`
ones (removed in 2.7), writes files faster, has room for 12 programs at once where 2.5.1 had 10, and fixes two of
D-Flat's, so EDIT's: a click on a dialog's button no longer holds the program, and a program that hands over the
console and comes back shows the cursor and the pointer at once. As S4: only the card and the words change, and the
core's bytes are main's (with the USB card's click pacing, merged in at `456d258`). Branch `feat/web-oodos-2.6`, then
the site's unit. The kit stays `oo2/0.12`.

- **Files:** `apps/web/ui/src/oo2-card.json`:
  `https://assets.oneoffendeavors.com/oo-2/oodos/2.6/oodos2-2.6.img.gz`, the gzip's sha256
  `a863fd88dbdff35afbafb83e9e3e943f9499bfa89fdfc512561919dff0924e1c`, the image's
  `1786b8f8e378957afc751934da0f95becad9ff2b8fdcee3bc3c15b31b8157454`.
- **What the tests see change:** `VER`, "OODOS 2.6 build 46; ROM BIOS 0.12; the shell 6".
- **No new browser test.** What 2.6 changes is OODOS's own behaviour, and oodos's suites test it (`test_oo2_dflat`
  clicks a dialog's button through the USB card); the page passes the mouse to the card as before, which
  `e2e/oo2/mouse.spec.ts` already checks.

### S8: the OODOS 2.6.1 card

The owner's call (2026-12-10): the page boots OODOS 2.6.1, the patch release after 2.6. New in 2.6.1, all in EDIT and
D-Flat: EDIT acts on a key about four times sooner, a held key stops when it is let go, the keys work again after the
resize corner is clicked (the focus goes back to the top document window), and Ctrl+Down no longer opens the Window
menu. The kernel, the shell and the interfaces are 2.6's, so the shell is still 6. S7 was not merged on its own: branch
`feat/web-oodos-2.6.1` is main (with the Mac app's mouse fix, C API 0.7.0, and the USB card's relative mode and click
pacing) with S7 merged in, then the card moved on. As S4: only the card and the words change. The kit stays `oo2/0.12`.

- **Files:** `apps/web/ui/src/oo2-card.json`:
  `https://assets.oneoffendeavors.com/oo-2/oodos/2.6.1/oodos2-2.6.1.img.gz`, the gzip's sha256
  `0d1629e845e055c8a87f3a7a6d312251b342969f9131f78004bcde15224ce899`, the image's
  `35b49c7afa8f326953529f831252e69617e9bd48cf92de0ed7dad86729553978` (both checked against the published `.sha256`).
- **What the tests see change:** `VER`, "OODOS 2.6.1 build 47; ROM BIOS 0.12; the shell 6".
- **No new browser test.** What 2.6.1 changes is EDIT's own behaviour, which oodos's suites test; the page passes keys
  and the mouse to the card as before, which `e2e/oo2/keys.spec.ts` and `e2e/oo2/mouse.spec.ts` already check.

### S9: the OODOS 2.7 card

The owner's call (2026-12-11): the page boots OODOS 2.7, with the Mac app 1.3.1. New in 2.7: Basic 1.0 on the card
(`BASIC`, OOBASIC's IDE, F5 to run, help on F1), Undo and Redo in EDIT and Basic, Find and Replace that wrap around,
EDIT and Basic leaving the CPU idle while they wait (D-Flat sleeps in the input group's `IN_WAIT`), faster saves and
returns, and MOUNT's and OOBASIC's `/` switches removed (the shell 7). As S4: only the card and the words change, and
the core is main's. The kit stays `oo2/0.12`. Branch `feat/web-oodos-2.7`.

- **Files:** `apps/web/ui/src/oo2-card.json`:
  `https://assets.oneoffendeavors.com/oo-2/oodos/2.7/oodos2-2.7.img.gz`, the gzip's sha256
  `d0a8da3f78d0a5ba6cfa72161e730b88820bf71e9f41ede6fa5cbdf163bc33ae`, the image's
  `12b122036d8b556e9046bf3dfbdca949c8f8a21cd9a0a87dcdd4bbf5b2e53b99` (both checked against the downloaded card and
  the assets site's `oo-2/oodos/latest.json`).
- **What the tests see change:** `VER`, "OODOS 2.7 build 49; ROM BIOS 0.12; the shell 7".
- **No new browser test.** What 2.7 changes is OODOS's own behaviour, which oodos's and oobasic's suites test; the page
  passes keys and the mouse to the card as before, which `e2e/oo2/keys.spec.ts` and `e2e/oo2/mouse.spec.ts` already
  check, now with EDIT sleeping between events.

### S10: the OODOS 2.8 card

The owner's call (2026-12-13): the page boots OODOS 2.8, with the Mac app 1.4. New in 2.8: the shell's line edited in
place with a history of 10, `CLS` and `CLEAR`; most commands as programs in `/System/Commands`, with patterns, whole
folders, `DIR`'s switches, `MOVE` and `TREE`; `ZIP` and `UNZIP`; `HELP` as a program, in text with a pager; Compare
and its copying in EDIT; Basic 2.0 on the card; OO Term 8x16 as the console's font (the shell 11). As S4: only the
card and the words change, and the core is main's. The kit stays `oo2/0.12`. Branch `feat/web-oodos-2.8`.

- **Files:** `apps/web/ui/src/oo2-card.json`:
  `https://assets.oneoffendeavors.com/oo-2/oodos/2.8/oodos2-2.8.img.gz`, the gzip's sha256
  `1c20e5a68b15a78224fb169198c506089fca2a6cf534277508d02a911f0633af`, the image's
  `44ca905cfc045ed295f979ad5950c6f670f61b5e7d2068d302a9a3fdca38c562` (both checked against the downloaded card and
  the assets site's `oo-2/oodos/latest.json`).
- **What the tests see change:** `VER`, "OODOS 2.8 build 56; ROM BIOS 0.12; the shell 11".
- **No new browser test.** What 2.8 changes is OODOS's own behaviour, which oodos's and oobasic's suites test; the page
  passes keys and the mouse to the card as before, which `e2e/oo2/keys.spec.ts` (with the arrow keys the shell now
  edits with, and Alt+Shift with the arrows that Compare copies with) and `e2e/oo2/mouse.spec.ts` already check.

### Staging and prod (on the owner's word)

As the OO-1's releases went: the website publishes both machines from the merged ooe-6502 commit (the OO-1's only if
its core's bytes changed), to staging first. On staging, the OO-1's whole suite (`OO1_BASE_URL`) and the OO-2's
(`OO2_BASE_URL`), Chromium whole and WebKit smoke, and a rollback drill. Production only on the owner's "deploy to
prod", then the same e2e against production.

## Deferred and dropped

**Deferred** (each an addition after the first cut):

- **Apple IIe mode on the OO-2.** Deferred: an addition after; not built. The core has it: `Oo2Bridge`'s Apple IIe
  mode, the Disk II in `oo-2.machine`, and `set_cartridge()` into the OO-2's flash pages 4-5. The page would need:
  - the profile's Apple bar and Disk II rows on;
  - the IIe ROM written to the OO-2's pages;
  - the monitor's `I` and switch 20 in the page's words;
  - its e2e (which needs the owner's IIe ROM, so the fixtures, as `iie.spec.ts` does).
- **The catalog for OO-2 cards.** Deferred: an addition after. Blocked by two things:
  - the catalog Lambda watches only `oo-1/catalogs/`, so it needs an `oo-2/catalogs/` prefix (a change to the assets
    bucket's setup and the Lambda's trigger);
  - the WebUI needs a catalog base per machine.

  An OO-1 card can't boot the OO-2, so the OO-2 page can't share the OO-1's catalog. The `.sid` catalog could be
  shared, but is held with the rest so the page has one rule.
- **The Mac app for the OO-2.** Deferred: an addition after; not built. `apps/mac` builds the OO-1 through the C
  API, and the OO-2 would need its own kit and panels there.
- **Your own BIOS on the OO-2** (the BIOS row). Deferred: an addition after; blocked by storage. The OO-2's flash is
  2 MB, which as base64 in localStorage is 2.8 MB of an origin's 5 MB, and the OO-1's page shares the origin. It
  needs IndexedDB, as the disks use.
- **The USB card's gamepads** (revision 2, four pads). Deferred: an addition after; not built. The bindings have
  `setPad`, but the page maps gamepads to the VIA's two joystick ports, as on the OO-1. Those ports are on the OO-2
  too, so joysticks work in the first cut.
- **The protocol cards' decoded records in Devices** (the command and event rings' contents, the handles table, the
  surfaces). Deferred: an addition after; not built. The first cut shows the protocol header and VRAM.
- **A disassembler in the debugger**, for either CPU. Deferred: an addition after; not built. The page has none
  today. The emu app's is the terminal debugger's.

**Dropped:**

- **Re-using the OO-1's demo card on the OO-2.** OODOS 1.x doesn't run on the OO-2 (design.md, "No OO-1 software",
  the owner, 2026-12-04).
- **One page that switches machines at run time.** The owner's decision 2: one build per machine.

## Questions for the owner

Each had a recommendation, marked PROPOSED; all eight were decided as recommended (the owner, 2026-12-05).

1. **Does the OO-2 page start ON or OFF?**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **OFF**, as the OO-1's does. The key to RUN is the cold
     start, and its click is what lets the browser play the splash's sound.
   - The two pages then behave alike, and the e2e helpers are the same.
2. **Do saved settings and media persist per machine?**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **yes, all of it per machine**: localStorage `oo2.*`
     and IndexedDB `oo2`, nothing shared with `oo1.*`.
   - Both pages are on one origin. A shared key would carry the OO-1's 20-bit switches, its breakpoints, its BIOS
     and its IIe ROM into the OO-2.
   - The cost is choosing the phosphor and sound twice.
3. **Download size: embed the 2 MB ROM in the WASM?**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **embed it** (the OO-1's way: the page boots with no
     fetch but its card), and, as a separate site change for the owner to decide, **turn on CloudFront's
     compression**.
   - The live site sends `oo1.wasm` uncompressed today (1,260,741 bytes, no `content-encoding`). Gzip would make it
     about 0.33 MB, and the OO-2's about 0.37 MB.
   - The other way, fetching `bios.rom.gz` (70 KB) beside the WASM, saves the same but adds a fetch to fail.
   - Compression doesn't change any byte of the OO-1's page, but it does change how that page is delivered, so it
     is the owner's call.
4. **Where do the tests get the OODOS 2.0 card?**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **a fetch tool** (`tools/fetch_oo2_card.py`) that
     downloads it once into `build/cards/` and checks the pinned sha256. No binary goes in git, which keeps to
     "binaries in S3".
   - The gate then needs the network once per checkout, and says so plainly if it can't fetch.
   - The other way: commit the 116 KB `.img.gz` beside the kit, held by `check_kit.py`, as the OO-1's demo card is
     committed (as a sparse dump). It works offline.
5. **The launch image on the project page** (its launch block needs one).
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **a screenshot of OODOS 2.0 at `SYSTEM:/> `** on
     Display, after `VER` and `DIR`, with the panel and no splash or logo, taken on staging.
   - The other way is a launch block with no image (a small change on the website). The project card's image is
     optional, so it could be left off or use the same shot.
6. **The kit the page embeds.**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **`oo2/0.9`**, the current one. A later kit is a
     re-vendor: its own unit, with a node test and the OO-2 suite.
7. **Where the OO-1's page links the OO-2.**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **one sentence at the end of "The Idea"**, "Its
     successor, the OO-2, a 65C816 with 16 MB, has a page of its own", linking `/projects/oo-2/`.
   - Only the project page's text changes. The OO-1's emulator page doesn't.
8. **The toolbar's speeds on the OO-2.**
   - PROPOSED, decided as recommended (the owner, 2026-12-05): **as on the OO-1**: 1.02, 1.79 and 3.58 MHz, Native
     (10.23 MHz, from the machine file) and Max.
   - They are the page's, not the machine's.

## The draft project page

The OO-2 project page's text was drafted here for the owner to edit, from oo-2's `README.md`, `hw/kickoff.md`,
`hw/design.md` and `hw/bios.md`, and oodos's OODOS 2.x User's Guide. It now lives on the website, at
[oneoffendeavors.com/projects/oo-2/](https://oneoffendeavors.com/projects/oo-2/).

## Sizes

**The OO-1, measured** (2026-12-05: the live site by HEAD, and the published build, ooe-6502
`dc813e5`):

| File | Bytes | gzip -9 |
|---|---|---|
| `core/oo1.wasm` | 1,260,741 (served as is: no `content-encoding`) | 327,503 |
| `core/oo1.mjs` | 103,467 | 27,807 |
| `core/demo-card.img.gz` | 264,916 (32 MB unzipped) | |
| `assets/index-*.js` | 122,473 | |
| `assets/index-*.css` | 56,781 | |
| the fonts a first visit loads (Inter 4 weights, JetBrains Mono 2, VT323; latin woff2) | 157,752 | |
| the maker's mark, the audio worklets, `index.html` | 57,294 | |
| **a first visit, over the wire** | **about 2.02 MB** | |

The vendored directory is 3.1 MB on disk, most of it font subsets a browser doesn't fetch.

**What `oo1.wasm` holds:**

- the embedded kit: `bios.rom` 524,288, `bios.rom.lbl` 43,925, `backplane.machine` 8,179;
- about **684 KB of code**, every device and both CPU cores. The session links them all, so the OO-2's code is
  already in it.

**Measured in W1** (2026-12-05, the `web` build of ooe-6502 main with W1; gzip -9):

| File | Bytes | gzip -9 |
|---|---|---|
| main's `core/oo1.wasm` | 1,459,250 | 401,920 |
| `core/oo2.wasm` | 2,986,858 | 438,842 |
| `core/oo2.mjs` | 102,787 | |

**The OO-2, estimated before W1** (kept for the record; the figures above replace the core's):

| File | Bytes | gzip -9 |
|---|---|---|
| `core/oo2.wasm` | about 2,811,000: the same code, with `oo2/0.9`'s `bios.rom` 2,097,152, `bios.rom.lbl` 26,468 and `oo-2.machine` 3,405 | about 365,000 (the ROM gzips to 70,364) |
| `core/oo2.mjs` | about 103,000 | about 28,000 |
| the card, from S3 | 116,023 (17,237,504 unzipped) | |
| the page's JS and CSS | about 185,000 (the profile adds a few KB) | |
| fonts and the rest | about 215,000 | |
| **a first visit, over the wire** | **about 3.4 MB** uncompressed; **about 0.8-1.0 MB** with compression on (question 3) | |

**Memory in the tab**, rough:

- **the OO-2:** 16 MB of RAM, 8 MB each for the two protocol cards, 2 MB of flash and the 17 MB card, so about
  55-75 MB of WASM heap;
- **the OO-1:** 1 MB of RAM, 2 MB of video, 8 MB of sound and a 32 MB card, so about 45-50 MB.

Both are well within a desktop browser's limit, and the page's `MAX_CARD` stays 1 GB.
