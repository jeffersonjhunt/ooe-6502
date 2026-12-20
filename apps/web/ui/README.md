# OO-1 WebUI

The OO-1 (One Off One) in the browser, after mockup C ("Workbench") as
redesigned in October 2026: a CRT with the serial terminal on it, a status
strip, the PDP-11 style front panel in its rack, and a drawer at the right
that Settings and the debugger share. It talks to the machine only through `MachinePort`
(`../../../docs/MACHINE_PORT.md`); today that is the emulator compiled to
WebAssembly, running in the page.

## Run it

```sh
../../../tools/web_build.sh build    # the core: build/web/apps/web/oo1.mjs + oo1.wasm (Docker)
npm install
npm run dev                          # http://localhost:5173
```

`npm run build` writes a static site to `dist/` (relative paths: serve it
from anywhere). `OO1_CORE_DIR` points at a core built elsewhere. Node 22 or
later is recommended (Vite 8 and Vitest 5 ask for it); 20.19 works.

The same source builds the OO-2's page: `VITE_MACHINE=oo2 npm run build`
writes it to `dist-oo2/` (the core, `oo2.mjs` and `oo2.wasm`, in `public-oo2/`).
The machine is chosen at build time (`src/machine.ts`, its profile): that page
loads the OO-2's core and shows only its panels (the toolbar, the monitor, the
strip, the 24-bit front panel, Settings' SD card, Play .sid, Joysticks, Controllers, Display
and About, the debugger), and keeps its settings under `oo2.` in localStorage
and IndexedDB `oo2`, apart from the OO-1's `oo1.` and `oo1`. Its back link goes to
`/projects/oo-2/`. Its e2e specs are `e2e/oo2/`, in the projects `oo2-chromium`
and `oo2-webkit`, served on port 4174 (or `OO2_BASE_URL`); they are there once
`dist-oo2/` is built. `OO2_BASE_URL` without `OO1_BASE_URL` runs the published
OO-2 page's projects alone, with no local server. The OO-2's page was planned in [`docs/plans/oo2-web.md`](https://github.com/jeffersonjhunt/ooe-6502/blob/459cbe900a2285f0886fc9ff50f3a824bbf7a6a8/docs/plans/oo2-web.md).

The page starts the machine off, its key at OFF, and the dark screen says to
turn the key to RUN: that click is a cold start, and the one a browser waits
for before it plays sound, so with Sound on the boot splash's tune is heard.
The keyboard goes to the screen; type, and the BIOS is at the Woz Monitor
(`\`). Whatever is kept (a BIOS of your own, the IIe ROM, the disks) goes in
while it is off, and the drive rows show at once.
`C680.C684` shows the north bridge's windows. CAPS is on by default, since
Woz only knows capitals. Run, Halt and Step work through the front panel's
HALT switch and CONT, as the real panel does. The toolbar is one row: back
to the project page, Run, Halt, Step inst, Step cycle and the clock; then
CAPS, Sound, Settings and Debugger. Narrower than 1340px the subtitle goes;
narrower than 1280px the steps and the clock go under More, so it stays one
row. On a phone it keeps Run or Halt
(the one the machine isn't doing), Sound and Settings, and the rest go under
More; the front panel scales to the screen's width. `npm run build` lays the page out as the website
builds it, with the back link (`.env.production`'s `VITE_HOME_URL`), so the e2e tests
see the toolbar people do.

The strip under the monitor has the power light, the machine's state
(`OO-1 · VGA 640×480 · RUNNING · 8.18 MHz`), and a pill for each thing
loaded: D1 and D2 with the drives' lights, SD with the card's; a click on
one opens Settings at its row. A tune playing has its own pill (song n/m,
previous, next, stop), a long paste has Stop typing, and Apple II mode has
the IIe's Reset and Reboot. With nothing loaded it says so, with a link to
Settings. The pills stay while the power is off, their lights out. A BIOS
of your own that prints nothing for five seconds gets a note there pointing
to Use built-in.

The front panel is the Console card's (hw/design.md, "Front Panel"). The
lamps glow with the share of bus cycles each line was high and freeze on the
latched cycle when halted; the readouts under them spell it out. To look at
memory: HALT down, set the switch register to a physical address, LOAD
ADRS, EXAM (again to step on); set bits 7-0 and DEP to store. The keyswitch
turns OFF (power off), RUN, LOCK (the panel is ignored); its slot points at
the position it is at, each label at the slot's angle, the current one lit. The switch register
is remembered between visits.

Settings and the debugger open in one drawer, at the right of the bench
(over it, as a modal dialog, on a window 980px wide or less; the whole
screen on a phone); opening one closes the other, the toolbar's buttons
toggle them, and Escape closes the drawer, focus going back to whatever
opened it. The debugger starts closed on a first visit and opens again
beside the page if it was left open. It has four working tabs. CPU: registers and flags, live. Bus trace: the latest cycles, as the
bus spy writes them, recorded only while the tab is open. Breakpoints: add a
label or address (`ECHO`, `C968`, or five hex digits for a physical one),
arm one (the Console card has one comparator), choose fetch, read or write
and halt or /NMI; a hit shows the cycle the card latched. Breakpoints are
the card's BPADDR/BPCTRL, written over its SPI registers, so they work the
same way on the real board.

On the OO-2's page the debugger has a Debug tab (`src/debug/`; ooe-6502
issue 63, the Mac app's Debug window): OODOS's debug lines (2.14's debug
channel), which the page takes out of COM1's bytes, so the Terminal shows
the shell without them. Each line is its frame (the machine's cycles in
60ths of a second since power-on, never the clock's), its process (`-` for
OODOS's own) and its level's letter, then its text, coloured by its level:
errors red, warnings yellow, info as it is, debug cyan, trace dim. The
levels shown (E W I D T), the program (all, or one process), Find, Pause
(the lines keep coming; the view stops following them), Clear and Save…
(the lines shown, as a text file) are above the lines, and the levels
shown, the lines kept and the lines OODOS said it dropped below. Every
level shows at first: OODOS already sends only the levels its DEBUG
setting lets through. The newest
20,000 lines are kept while the tab isn't showing.

## Publish it

The page is published at
[oneoffendeavors.com/projects/oo-1/emulator/](https://oneoffendeavors.com/projects/oo-1/emulator/);
the website builds it from a commit of this repository. To build it for
somewhere else:

```sh
VITE_HOME_URL=/projects/oo-1/ npm run build -- --outDir /path/to/site/emulator
```

`VITE_HOME_URL` makes the toolbar's back arrow a link to that page (unset: none).
`VITE_CATALOG_BASE` (the assets site's `…/oo-1/catalogs/`) gives the media rows
their **Catalog…** (below; unset: none, as in local builds and the e2e runs).
The core keeps its names, so the page asks for `core/oo1.mjs?v=<hash>` and
the same for `oo1.wasm`: a new core is a new URL, never an old one from a
cache. Everything else Vite already names by hash. On a touch screen the page
says once that the terminal needs a keyboard.

The monitor's switch is its input select. **Terminal** is the serial
terminal; **Display** is the video card's output: VGA, which the BIOS fills
with the same Woz Monitor session in the IBM VGA font, or in Apple II mode
the IIe's picture. The phosphor (Settings, Display) is Colour as the card
makes it, or P1/P3/P4 as a mono monitor shows it. The switch follows the
machine's source: the video card showing anything (its boot splash at
power-on, then the BIOS's screen, `C803R`'s demo) puts it on Display, and
so does Apple II mode, so the page boots to Display, as a real OO-1 does to
its monitor, and stays there. With no video card, or its display off, it is
on Terminal. A choice made by hand holds until the source next changes (a
power-on, the display turned off or on, Apple II mode entered or left), and
is remembered for the next visit until then; the machine's own switches are
not, and the splash at power-on is one, so every visit starts on Display. A
program that blanks the display while it sets up, as the demo does, may or
may not take a Terminal picked by hand to Display: frames sample the card,
and a blank shorter than one can fall between them. On Terminal the keyboard
is the serial terminal's; on Display it and the mouse are the USB card's, as
HID usage codes from the physical keys (the card cooks them in its own US
layout, with its own Caps Lock, so CAPS is off there; the label under the
screen says US KEYBOARD, as a visitor on another layout types other
characters there, and Terminal takes their own). On Terminal, a character AltGr makes
(or Option, on the Mac) is typed as it is. Ctrl+V and Shift+Insert paste
(Cmd+V on the Mac, where Ctrl+V is the machine's ^V). Tab and Escape are
the machine's, so F6 takes the keyboard off the screen to what follows it,
Shift+F6 to what comes before, on Terminal and in Apple II mode. On the
OO-2 Terminal is an xterm on COM1 (`src/crt/terminal.ts`, ooe-6502 issue
64), as the Mac app's COM1 Terminal, at the CRT's 80 × 30: it answers
OODOS's questions (its size, the cursor's place, what it is, without
sixel), shows UTF-8, line drawing, 16 colours and a program's second
screen, sends the keys an xterm sends (the arrows, Home, End, Insert,
Delete, the page keys, F1-F12, Alt as Escape first; F6 is the machine's
there, so Ctrl+F6 leaves), reports the mouse while a program asks (Shift
held keeps the page's), and sends a break on COM1 for Pause, Ctrl+Break or
Cmd+. on a Mac, which OODOS takes as Break for COM1's program. The label
under the screen says its character set, colours, mouse, and which program
has COM1. On
Display's VGA picture F6 is the machine's (GW-BASIC's soft key), and
Ctrl+F6 (Ctrl+Shift+F6 back) leaves instead. There a strip under the
screen (`src/crt/key-strip.ts`) has F1-F10 and Ins, for keys a browser
keeps (F5) or a Mac lacks (Ins; F-keys behind Fn): a button taps its key
on the USB keyboard, a Shift-, Ctrl- or Alt-click with that modifier, and
takes no focus, so the screen keeps the keyboard. Its last button, Leave,
takes the keyboard off the screen, as Ctrl+F6 does (a Mac's keyboard
navigation may keep Ctrl+F6). On a Mac, whose keyboard often has no Home,
End or Page keys, the USB keyboard takes Command- and Option-arrows as the
Mac app does: Cmd+Left and Right are Home and End, Cmd+Up and Down Page Up
and Page Down, Option+Left and Right Ctrl+Left and Right (a word left and
right in EDIT), with Shift carried through the Cmd-arrows (Shift+Cmd+Left
is Shift+Home); Option+Shift+Left and Right go as Alt+Shift with the arrow,
as on a PC keyboard and as the Mac app sends them by default (EDIT's
Compare copies a difference across with them); Option+Up and Down, and
chords with Ctrl or with both Cmd and Option, are as before. For an Option-arrow Ctrl goes down before the machine's Alt is
let go, so D-Flat doesn't take Alt as tapped (its F10, the menu bar). It is
always on, with no setting, and only on a Mac (the platform the browser
gives): on Windows and Linux, Win+arrows and Alt+arrows stay the system's
and the browser's. Pause/Break breaks into the monitor. Type `C803R` for the video demo (tiles, sprites, scrolling, a
palette fade); any key goes back. The Devices tab in the debugger decodes the
card's registers, and the north bridge's real-time clock, which the page sets
from this computer's clock when it opens the machine. Under the video card,
Card memory is the terminal debugger's `vram`: `2000 64` shows 64 bytes of the
card's own memory (revision 2) from card address $002000, `1E1000 = 12 34`
writes two bytes there; the dump follows the machine as it runs.

Settings, in sections:

- **ROMs.** The **BIOS**: the one built in, or **Load…** a build of your
  own (up to 512 KB, the flash): it is kept in this browser's localStorage
  and the page starts again on it, the machine off until the key is turned,
  its version read from its greeting; **Use built-in** forgets it and starts
  again. Either asks first if
  the restart would lose the SD card's unsaved writes or a drive's. Then Apple II mode's
  ROMs, a row each, each with Load… and Eject: the owner's **Apple IIe ROM**
  (16 KB, or the CD and EF halves; the character ROM and the PROMs may be
  picked with it), the **IIe character ROM**, and the Disk II's **boot
  PROM** and **sequencer PROM** (these need the IIe ROM in first). They are
  told apart by size and contents, not names, and kept in this browser,
  never uploaded. The IIe ROM goes into ROM A's image 0 and the character
  ROM into its set 0 (the flash, as the BIOS's update would write them;
  Eject erases them); images 1-3 are the BIOS's flash update's. ROM A's
  images and sets keep what they hold through power cycles, as flash does,
  until the page reloads. Each Load or Eject power-cycles the machine: in
  Apple II mode it asks first. A new IIe ROM or character ROM, or its
  Eject, writes or erases ROM A's image 0 and set 0; a Disk II PROM alone,
  or the same bytes again, leaves them as they are, whatever a program's
  flash update wrote there.
  Ejecting the IIe ROM keeps the other parts for the next one. With the IIe ROM in, its row has
  **Start Apple IIe**: START, then `C806R` at the monitor. Apple II mode, by
  the button or `C806R` typed, shows the IIe's 560x384 picture filling the
  screen, softened since it is not whole pixels, lights AMODE, and the
  keyboard is the USB card's (Ctrl-Delete is Reset; the left GUI or Alt is
  Open Apple, the right Closed Apple). The strip's **Reset** and **Reboot**
  (Ctrl-Open Apple-Reset) type the IIe's resets.
- **Disk II.** Drives 1 and 2, each with its light (the drive's motor),
  the disk's name, size and format, **Protect** (the disk's notch),
  **Save** (as `.woz` if it no longer reads as plain sectors) and
  **Eject**, or **Insert…** for a `.woz`, `.dsk`, `.do` or `.po`. The IIe
  boots drive 1 on Start. The disks are kept in this browser (IndexedDB),
  with what was written to them, never uploaded.
- **SD card.** At each visit the page puts its demo card in the slot
  (`oodos-demo.img`: OODOS, its utilities, OOUI's demo, GW-BASIC with its
  LICENSE.TXT and the 6502 archive's `basic/` programs, and a README, from
  `test/host/sd/demo.sparse`, OODOS 1.0.1's demo card, made by oodos's
  `oodos/tools/make_card.sh` and frozen in the OO-1 1.0 kit; the build gzips it to `core/demo-card.img.gz`), so power-on boots
  OODOS after the splash, and a key during the splash is the monitor.
  `?sd=empty` on the page's URL leaves the slot empty (the e2e tests that
  want the monitor use it). **Insert…** puts a card image of your own in
  its place: whole 512-byte sectors, raw or FAT as a PC formats it; a card
  with a `/BOOT.BIN` is booted at power-on the same way. Ejected, power-on
  is the monitor. `C809R` at the
  monitor lists the card's root, and `C80CR` boots its `/BOOT.BIN`. The
  light is on while it works on a command; Protect is the card's switch,
  Save downloads it with what the machine wrote, Eject takes it out. The
  card stays in the page only: never uploaded, and not kept in this browser
  (a card is megabytes), so once it has been written to the note says so
  and leaving the page asks first.
- **Sound.** **Play .sid…** puts a C64 tune of your own (PSID or RSID) on
  the sound card, turning Sound on; the strip's pill changes the song and
  stops it, and the note says what the card can't give a tune (a third
  SID; an RSID's VIC-II, without which most stay silent). The file stays in
  the page: not kept, never uploaded.
- **Catalog…** Built with `VITE_CATALOG_BASE`, the rows that take a file
  have Catalog… beside their own button: the SD card and both drives
  (Insert…), the five ROM rows (Load…) and the tune (Play .sid…). It opens
  a sheet over Settings listing the site's images for that row: the
  folder's `index.json` (`sd/`, `disks/`, `roms/`, `sid/`; version 1, as
  the assets site's Lambda writes it), its title, size (both, for a
  gzipped one whose `unzipped_size` the index gives), file name and
  description, the picked one's details and credit, a filter over eight
  entries, and the row's action. The download is checked against the
  index's sha256, unzipped if it starts with gzip's magic, and handed to
  the row's own code, so it is checked, asked about and kept just as a file
  of your own is; a disk or card marked `protect` goes in write-protected.
  A ROM lists only on the row its `slot` names; an entry the page can't
  read is left out. Drafts list on staging and this computer only, tagged.
  Nothing is fetched until Settings opens (then each folder at most once a
  minute); a row whose folder has nothing for it keeps Catalog… hidden,
  and one whose folder didn't load shows it, the sheet saying why, with Try
  again. A failed or broken download leaves the slot as it was. On this
  computer (localhost, 127.0.0.1) `?catalog=URL` names a catalog too, as
  the e2e tests do.
- **Joysticks.** The serial card's two digital joysticks (`LDA $C341` reads
  joystick 1, `$C340` joystick 2, a bit 0 while pressed: up, down, left,
  right, fire), shown when the machine has them. Gamepads drive them (the
  browser shows a pad once a button on it is pressed): each pad takes the
  lowest free stick and keeps it until it disconnects. The left stick past
  half way is the directions; a pad in the standard mapping also has its
  d-pad, and any of its four face buttons fires; another pad fires with
  button 0. Each stick's row names its pad, with a light while anything
  is pressed (a screen reader reads what).
  On the OO-2 a pad is also one of the USB card's four gamepads, which
  OODOS programs read: the lowest free number, 0-3, kept until it
  disconnects. The d-pad or left stick, and by place as on a SNES-style
  pad, the card's set: A right, B below, X above, Y left (an Xbox pad's
  letters are swapped); the shoulders, Select and Start. The USB
  gamepads row names each and lights while anything is pressed.
  **Keys**, off by default, adds a keyboard for those without a pad: the
  arrows and Space are joystick 1, W A S D and the left Shift joystick 2,
  by physical key. While it is on those keys go to the joysticks, not the
  terminal or the USB keyboard, except that a key pressed with Ctrl, Alt
  or Meta goes to the keyboards; a key stays with whichever took its first
  press until it is let go, whatever Ctrl, Alt or Meta do meanwhile. While
  the left Shift is held as fire the other keys go
  unshifted (the right Shift still shifts; Caps Lock still makes letters
  upper case). Unshifting a digit or punctuation key follows the US
  layout: on another layout such a key comes as Shift made it. The switch
  is remembered. The strip's **JOY** pill
  shows which sticks have a pad or keys and opens this section.
- **Controllers** (`src/ui/controllers.ts`, issue 65). The connected pads,
  each with its gamepad and joystick; for the chosen one, its gamepad
  (1-4, None, or automatic: the lowest free) and joystick (1-2, None,
  automatic), its face buttons by place or by letter (an Xbox pad's: A
  below, B right), a picture of the pad whose buttons light while pressed,
  a remap of each of its buttons to one of the OO-2 pad's (or none), and
  Reset to default. A number set for one pad that another has swaps the
  two. Remembered in this browser by the pad's Gamepad.id (which carries
  the vendor and product numbers where the browser gives them; no browser
  gives a serial, so pads alike go by the order they came in). The
  joysticks read a pad as before; the mapping is the gamepad's. A pad
  outside the standard mapping has its buttons by number and no face
  setting. The OO-1's page, whose machine has no USB gamepads, shows a
  pad's joystick assignment only: no Gamepad picker, face buttons,
  picture, remap or Reset.
- **Display.** The phosphor.
- **About.** The credits: three MIT notices, OODOS, the BIOS and the
  emulator (Jefferson J. Hunt), GW-BASIC on the demo card (Microsoft
  Corporation) and the CPU core, derived from gianlucag/mos6502 (Gianluca
  Ghettini), each linking `licenses.txt`, which the build writes beside the
  page (`scripts/copy-core.mjs`: those notices, the screen font's CC BY-SA,
  minimp3's CC0 and the page fonts' OFL, each file's text as it is); the
  Woz Monitor by Steve Wozniak (1976), as adapted by Ben Eater; the screen
  font is VileR's (CC BY-SA 4.0); Inter, JetBrains Mono and VT323 are under
  the SIL Open Font License, bundled into the build (`@fontsource`), so the
  page looks the same everywhere and fetches no fonts from elsewhere.
  **About and credits**, under the panel, opens it.

A paste goes to whichever keyboard the screen has: on Display it is typed
on the USB keyboard (US layout; letters as the card's Caps Lock has them),
and the card holds each character until the machine has taken the last,
so a BASIC program pasted into Applesoft arrives whole. A long one takes a
while at that pace: **Stop typing**, in the strip while it types, drops the
rest.

**Sound**, in the toolbar, plays the machine's sound through the
computer's speakers: the sound card's two SIDs, and the USB card's speaker,
which is the IIe's `$C030` in Apple II mode (Web Audio, at the device's own
rate; the meter in the button is the level). It is remembered; left on, it plays from
the first click or key after a reload, as browsers require. Halting the
machine silences it: the emulator's time is the CPU's. So does a
background tab, where the browser stops the animation frames the machine
runs on: a tune pauses until the tab is in front again.

## Test it

```sh
npm test         # vitest: terminal, keyboard, panel state, the speaker's queue, and WasmPort against the real module in node
npm run e2e      # build, then Playwright in headless Chromium and WebKit (Safari's engine) against `vite preview`
OO1_BASE_URL=https://staging.oneoffendeavors.com/projects/oo-1/emulator/ npx playwright test   # the same tests against the published page
```

Both need the core; without it they fail rather than skip. Playwright needs
its browsers (`npx playwright install chromium webkit`, and on a bare Linux
box `npx playwright install-deps chromium webkit`). Screenshots of the boot, the
monitor, VGA, Apple II and a phone's width land in `test-results/`. The Apple II
tests use a stand-in ROM (src/port/fake-iie.ts); `e2e/iie.spec.ts` runs the
real enhanced IIe only where the owner's ROMs are in
`test/host/fixtures/apple2e` (or `OO1_IIE_DIR`), and skips elsewhere.

## Layout

```
src/main.ts           the page: toolbar, monitor, strip, drawer, wiring
src/port/             MachinePort, WasmPort (the WebAssembly core), FakePort (for tests)
src/crt/              Terminal (80x30 text model), Crt (canvas renderer), keyboards
src/panel/            the front panel: lamps, switches, keyswitch, readouts
src/debugger/         the pane: registers, bus trace, breakpoints (the card's comparator)
src/debug/            OODOS's debug lines out of COM1's bytes, and the debugger's Debug tab (the OO-2's)
src/ui/               toolbar, drawer, Settings and its rows (BIOS, cartridge, drives, SD, tune, joysticks), the catalog, the strip,
                      the screen's follow logic, panel state (every physical control, one path to the port), DOM helpers
src/styles/           mockup C's tokens, toolbar and monitor
e2e/                  Playwright
scripts/copy-core.mjs puts the core in public/core
```
