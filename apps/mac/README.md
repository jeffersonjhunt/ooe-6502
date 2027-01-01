# The OO-1 and the OO-2 on a Mac (stage 3)

A SwiftUI app that runs the OO-2 0.17 kit (`oo2/0.17`, with the latest OODOS 2.x: at launch) and the OO-1 1.0 kit
(`oo1/1.0`) on ooe-6502's core: one window with the video card's
screen, the USB keyboard, the sound card, an SD card image from a file, power, reset (START) and the web page's
speeds, the machine's own list (its file's `speeds` line, else 1.02 MHz, the machine's own clock and Max: 1.1); the COM1 Terminal, a second window on COM1
(Machine ▸ COM1 Terminal, ⇧⌘T, or the toolbar's Terminal); the debugger, a third (Machine ▸ Debugger, ⇧⌘D);
the USB mouse and the joysticks; Apple II mode's ROMs and the Disk II; the disk catalog; the CRT look; the front
panel (Machine ▸ Front Panel, ⇧⌘F); and the OO-2 (at launch, and File ▸ OO-2 0.17 Kit: kit `oo2/0.17` with the latest OODOS card). The terminal, the
debugger and the panel close with the machine's window, and the app quits with it: the machine never runs on
without its screen. Closing the machine's window is quitting, and it stays open until the quit is confirmed:
Don't Quit at the unsaved-changes prompt leaves it open and the machine running (`ScreenView.swift`'s
`CloseGuard`).

- **The screen** fills the window's content, pixel-clear in every mode, 640 x 480 and the OO-2's 800 x 600 (ooe-6502
  issue 175; `Kit/ScreenFit.swift`, in device pixels, from the frame's size now): by Settings ▸ Display's Scaling,
  Integer (the default: the largest whole scale that fits, centred, letterboxed in black; a fraction only below 1x),
  Sharp (the largest picture that fits, each display pixel shaded by how much of it each of the machine's covers: a
  whole-number prescale, then a smooth fit) or Stretch (the largest that fits, at a fraction, as before 1.8). The
  window's content is fitted to a whole multiple of the mode at the start and when the mode or the CRT look changes:
  the smallest at least the size last given the window (or its first), else the largest the screen has room for, so
  the default window shows 640 x 480 at 3x and 800 x 600 at 3x where the screen has room, else 2x with a black
  border. The mouse is mapped in the mode's own pixels, so every one of them is reached. Settings ▸ Display's Phosphor
  is Colour (the default) or a monochrome monitor's, P1 green, P3 amber or P4 white, the web page's colours and luma
  (`crt.ts`'s `PHOSPHORS` and `drawVideo()`), with the CRT look on or off. The three choices are kept in UserDefaults.
  With the power off the screen is dark.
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
  with a letter its code); letters go as the Mac types them, its own Caps Lock and Shift as in any Mac app,
  and the terminal has no Caps button: the OO-1's monitors know only capitals, so type them so. The frame loop
  drains the line whether the window is open or not.
- **The COM1 Terminal on the OO-2** (ooe-6502 issue 64) is an xterm, for OODOS 2.14's full-screen programs on COM1
  (EDIT, the shell's full-screen mode): the window is resizable and answers OODOS's questions with its size
  (`ESC [ 18 t`, the cursor's place, `ESC [ c` without sixel's 4: sixel is not drawn, so OODOS sends its stand-in);
  UTF-8 and DEC's line drawing, SGR's 16 colours, bold, dim, underline and reverse, the cursor's moves, erases,
  insert and delete, the scroll region and the second screen (`?1049`), on which a program's screen is shown alone
  and the shell's lines come back after it. Keys go as an xterm's (the arrows, Home, End, Ins, Del, Page Up and Down,
  F1-F12, xterm's modifiers, Option as Escape first), and the mouse reports as a program asks (`?1000`, `?1002`, SGR
  `?1006`; Shift held keeps the Mac's own selection). ⌘. (Machine ▸ Send Break, or the window's Send Break) puts a
  break on COM1's line, which OODOS takes as Break for COM1's program. The status bar says the line's speed, UTF-8,
  16 colours, the mouse, sixel, and which program has COM1 (a title it set, else "A full-screen program" while the
  second screen is on). The OO-1's terminal is as above, 80 × 30.
- **The Debug window** (Machine ▸ Debug Lines, ⇧⌘L, or Window ▸ Debug; `OneOffEmulator/DebugView.swift`,
  `Kit/DebugChannel.swift`; ooe-6502 issue 63) shows OODOS's debug lines (2.14's debug channel, `DBG_WRITE` and `dbg_printf`), which the app takes out of
  COM1's bytes on a 65816 machine, so the serial terminal shows the shell without them: the marked line (`ESC _ d ;
  L ; pid ; name ESC \`, then the line; 169's first form, without the name, is read too) and the form a full-screen
  program's lines take (the line inside the marker, after its name). Each line is its frame (the machine's cycles in
  60ths of a second since power-on, never the clock's), its process (`-` for OODOS's own) and program (oodos issue
  182) and its level's letter, then its text, coloured by its level: errors red, warnings yellow, info as
  it is, debug cyan, trace dim. Above the lines: the levels shown (E W I D T, each a toggle), the program (all, or one
  process), Find, Pause (the lines keep coming; the view stops following them), Clear and Save… (the lines shown, as
  text); below them, the levels shown, the machine's DEBUG setting (from OODOS's `ESC _ s ; dest ; L ESC \` marker, the last
  one it sent), the lines kept and the lines OODOS said it dropped (its `W -- N debug lines
  dropped`). Every level shows at first: OODOS already sends only the levels its DEBUG setting lets through, so the
  window hides none until asked. The newest 20,000 lines are kept while the window is closed. The page's twin is the
  debugger's Debug tab (`src/debug/`). Before OODOS's markers name the program (oodos issue 182), a line shows its
  process's number only, and the footer no setting.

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
  USB keyboard). **The OO-2's gamepads**: a controller is also one of the USB card's four, the lowest free number
  until it disconnects: the d-pad or left stick; the face buttons by place as on a SNES-style pad, the card's set (A
  right, B below, X above, Y left: an Xbox pad's letters swapped); the shoulders, Start (its menu button) and Select
  (its options button). **Settings ▸ Controllers** (`OneOffEmulator/SettingsView.swift`, `Kit/Controllers.swift`;
  issue 65) changes that: the connected controllers on the left, each with its gamepad and joystick; for the chosen
  one, its gamepad (1-4, None, or automatic: the lowest free) and joystick (1-2, None, automatic), its face buttons by
  place or by letter (an Xbox pad's: A below, B right), a remap of each of its buttons to one of the OO-2 pad's (or
  none), Reset to Default, and a picture of the pad whose buttons light as they are pressed. A number set for one
  controller that another has swaps the two. The settings are kept by the controller, through a reconnect and a
  relaunch: GameController gives its name and kind but no vendor or product number and no serial, so controllers
  alike are told apart by the order they came in. The joysticks read a controller as before; the mapping is the
  gamepad's.
- **Apple II mode** (`OneOffEmulator/AppleII.swift`, `Kit/Cartridge.swift`): the app carries no Apple ROM. Apple II ▸ Load
  IIe ROMs… takes the owner's (the 16 KB ROM or its two halves, the character ROM, the Disk II's PROMs, told
  apart by size and contents as `cartridge.ts` does), or the catalog gives its stand-in; they are kept in the
  app's support folder (`~/Library/Application Support/One Off Emulator/Apple II`) for next time and sent nowhere. Start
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
- **The OO-2** (`OneOffEmulator/Machines.swift`, [docs/plans/oo2-mac.md](https://github.com/jeffersonjhunt/ooe-6502/blob/445f532fdb24e80a67613692fd52c95e121c54e9/docs/plans/oo2-mac.md), M7): the app
  opens the OO-2 0.17 kit at launch (`oo2/0.17`, in the bundle as the folder `0.17`, beside the OO-1's `1.0`:
  `oo-2.machine`, BIOS 0.17 and its labels, `bios.rom.lbl`; the owner, 2026-12-09; kit 0.17 from the app 1.8, 0.16 in 1.7, ooe-6502 issue 127), every time: which machine ran
  last isn't kept. File ▸ OO-1 1.0 Kit opens the OO-1, File ▸ OO-2 0.17 Kit goes back, and Open Machine
  File… (⇧⌘O) opens any machine file, its images beside it and its labels if a `.lbl` of its name, or a kit's
  `bios.rom.lbl`, is there. The slot's card and the drives' disks are written back first. The OO-2's frames are
  the C API's video calls (its DpVideo card's), COM1 is the terminal (a console of OODOS's, as the keyboard is),
  and the power and Reset (START) work as the OO-1's. Its USB card (revision 2, firmware 1.2 from kit 0.14 on) takes the keyboard
  as the OO-1's does, and its four gamepads are the Mac's game controllers (above, with the mouse). Its Console card (revision 2) has the front
  panel at 24 bits and the debugger's 24-bit breakpoints (below).
- **The keyboard** (ooe-6502 issue 73, the owner 2026-12-20): letters come as the Mac makes them, its own Caps Lock
  included. The app keeps no Caps Lock, has no CAPS lamp, and never sends the Caps Lock key; a letter goes with Shift
  when its case differs from the card's own Caps Lock (`usbCapsLock`, C API 0.10.0's `ooe_usb_caps_lock`: none on the
  OO-2's firmware 1.2, kit 0.14 on; on from power-up on the OO-1's card and the older OO-2 kits). **Break** is the USB
  keyboard's Pause, OODOS 2.x's Break, which a Mac's keyboard hasn't got: Machine ▸ Break (⌘.) sends it, and so
  does F15 (a PC keyboard's Pause under macOS). Twice within a second is the ROM's monitor.
- **Settings ▸ Keyboard** (⌘,; `OneOffEmulator/SettingsView.swift`, `Kit/CommandKeys.swift`): the Mac's Command
  shortcuts sent to the machine as Control keys, for D-Flat's EDIT and the BASIC IDE (Ctrl+Z Undo, Ctrl+Y Redo,
  Ctrl+X, C and V, Ctrl+F Find, Ctrl+N New). A master switch, then a row for each Command shortcut the app doesn't
  use: on or off, and the Control key it sends (Ctrl+A to Ctrl+Z). On by default: ⌘Z (Ctrl+Z), ⇧⌘Z and ⌘Y (Ctrl+Y),
  ⌘X, ⌘C, ⌘V, ⌘A, ⌘F and ⌘N (each its own letter); the other letters are offered, off. The app's own shortcuts
  win and are shown greyed, never mapped: ⌘S, ⌘O (Insert SD Card…, so EDIT's Ctrl+O isn't offered), ⌘E, ⌘., ⌘,,
  and the Mac's ⌘Q, ⌘W, ⌘H and ⌘M; of ⇧⌘, only ⇧⌘Z (the menus use the others). The mapping applies only while
  the machine's screen has the keys, on the OO-1 and the OO-2 alike (Apple II mode too, where the Control key means
  what it means there); a local event monitor takes the shortcut before the menus, and anywhere else (the
  terminal, the debugger) the menus have it as before. The Control key goes through the USB keyboard as a real
  press: Shift, Option and Command let go on the machine's side, Control down, the letter down and up, Control up.
  Kept in UserDefaults (`commandKeys.on`, and `commandKeys`: each shortcut changed from its default).
  Above them, **the arrows** (`ArrowKeyMap`): a Mac keyboard often has no Home, End or Page keys, so ⌘← goes to the
  machine as Home, ⌘→ as End, ⌘↑ as Page Up, ⌘↓ as Page Down, and ⌥← and ⌥→ as Ctrl+← and Ctrl+→ (a word left and
  right in EDIT). Each is a switch, all on by default, apart from the master switch; with Shift held Shift goes too
  (⇧⌘← is Shift+Home, selecting in EDIT). **⌥⇧← and ⌥⇧→** are a choice of their own, each apart from ⌥← and ⌥→:
  **Alt+Shift with the arrow** (as on a PC keyboard: the default, and what EDIT's Compare copies a difference across
  with, Copy to the left and Copy to the right) or **Ctrl+Shift with the arrow** (a word selected, as ⌥⇧ does in a
  Mac's own text). ⌥↑ and ⌥↓ aren't mapped (Alt with the arrow, as before), nor is a chord with Control or with both
  Command and Option. The keyboard's own Home, End, Page Up and Page Down (and fn with
  the arrows, which a Mac sends as those) work as before. On a Mac ⌘↑ and ⌘↓ usually mean the top and bottom of a
  document; the pane says so. Like the Control keys they apply only while the machine's screen has the keys, by
  the same monitor: the app's only ⌘-arrow is the debugger's Step (⌘↓), in the debugger's own window, which keeps
  it. Each goes as a whole press (for a ⌥-arrow Control down first, so the Alt the machine already has isn't let
  go alone, which D-Flat takes as a tap opening its menu bar; Option and Command let go on the machine's side; the
  key down and up; Control up), Shift staying down with the Mac's. Kept in UserDefaults (`arrowKeys`: each one that
  differs from its default, as true or false; a store from before ⌥⇧'s choice, which holds only switches turned
  off, means what it did, and ⌥⇧ is Alt+Shift there); `OOE_CMD_KEYS` starts them at their defaults and keeps
  nothing.
- **The OODOS card** (`Kit/OO2Card.swift`'s `latest`, `OneOffEmulator/oo2-card.json`; [docs/plans/oo2-mac.md](https://github.com/jeffersonjhunt/ooe-6502/blob/445f532fdb24e80a67613692fd52c95e121c54e9/docs/plans/oo2-mac.md), "The
  latest OODOS"): the OO-2 opens with the latest OODOS 2.x's card in the slot. The machine waits at its first cycle
  while the app finds it, so the power-on boots it:
  - **The pointer,** `https://assets.oneoffendeavors.com/oo-2/oodos/latest.json`, names the latest card in the
    shape of `oo2-card.json`: `version`, `kit` (the kit it needs, `oo2/0.17`), `url` and two sha256s, the gzip's and
    the image's. The app reads it at each open of the OO-2 (a plain HTTPS GET, the catalog's generic User-Agent, 10
    seconds' wait at most). `oodos-v2-latest.img.gz` beside it is for people; the app doesn't use it.
  - **The card it names,** for the app's kit, goes in from the support folder, `~/Library/Application Support/One
    Off Emulator/Cards/oodos2-<version>.img`, its changes and all, with no fetch. The first time, it is fetched, the
    gzip's sum checked before anything is unzipped, then the image's, and kept there as a new file, with its
    record beside it (`oodos2-<version>.img.json`, the pointer's JSON). Its changes are written back to it as any card's
    are.
  - **A new OODOS is a new file:** the cards kept before it stay in `Cards/` as they were, the machine's changes
    to them and all; nothing of them is copied to the new card. The subtitle says so the first time, and
    Machine ▸ Insert SD Card… puts an old one in.
  - **Offline, or a pointer that can't be read or isn't a card's:** the newest card kept for the kit goes in (by
    its record's version: 2.10 after 2.9); with none, the card `oo2-card.json` pins, OODOS 2.18's from 1.8 (2.16's in 1.7, 2.14's in 1.6, 2.12's in 1.5, 2.8's in 1.4, 2.4's before; the website's
    own `apps/web/ui/src/oo2-card.json` names its card, for its own kit), kept or fetched. A card kept by the app
    at 1.1 or before (OODOS 2.2's, for kit 0.11) has no record, so it isn't chosen: it stays in `Cards/`.
  - **A pointer naming a kit the app hasn't got** (a later OODOS for a later kit): the newest card kept for the
    app's own kit goes in (else `oo2-card.json`'s), and the subtitle says which OODOS needs which kit.
  - **A pointer's card that can't be fetched, or whose sums don't match:** the same, and the subtitle says why.
  - **No card to be had** (offline, none kept): the slot stays empty, the machine goes on to the ROM's monitor
    (`boot: SD: no card`, then `*`), and the subtitle says why.
  - **Machine ▸ Fresh OODOS Card…** fetches the card in use again (asking first if a copy is kept, since its
    changes go), puts it in once both sums match and restarts the machine on it; a fetch that fails leaves the
    card that was there.
  - No card is in the app or the repository.

  The catalog's SD cards are the OO-1's, so SD Card from the Catalog… is disabled on the OO-2, as is the Apple II menu (the OO-2's Apple IIe mode isn't offered here yet).
- **The debugger for a 65816** (C API 0.4.0's `ooe_cpu`, `ooe_regs816`, `ooe_peek_long`,
  `ooe_disassemble_long`, `ooe_symbol_at_long`, `ooe_resolve_long`): C X Y S D DBR PBR P E and the PC as
  PBR:PC; the flags as native mode's (M, X) or emulation mode's; the disassembly from the PC at the CPU's
  widths (a REP or SEP on the way changes them for the lines after), with 24-bit labels; Memory by 24-bit
  addresses or labels. Halt, Step and Run work the Console card's HALT switch, S INST and CONT, as on the
  OO-1; a machine file without a Console card has no HALT switch, so there Halt pauses the frame loop, Step runs
  one instruction (a one-cycle budget) and Run goes on. **Breakpoints** go to the OO-2's 24-bit comparator: a
  label or a 24-bit CPU address (`putc`, `FF0790`, `FF:0790`), which is BPADDR as it is (the OO-2's bridge puts
  the CPU's A0-A23 on the backplane unchanged outside Apple II mode), with no address refused. A fetch breakpoint
  is the emulator's own too (C API 0.14.0's `ooe_add_breakpoint`, a Debugger816's; ooe-6502 issue 127), asked before
  each instruction of either CPU (a hit switches the CPU picker to the CPU that fetched there): on kit 0.16's and 0.17's north bridge (revisions 6 and 7) the CPU card's RAM and flash
  cycles never reach the backplane, and the card sees them only as the copies MONSEL asks for (0 after a reset, as on
  the real card), so its compare alone would never fire there; the emulator's halts the card as the compare would.
  For the same reason, on kits 0.16 and 0.17 **the front panel's lights show no CPU memory cycles** unless a program sets
  MONSEL. Each kind of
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
- **The CRT look** (`OneOffEmulator/Crt.swift`; View ▸ CRT Look, ⇧⌘K, and Settings ▸ Display's switch, one setting; off
  by default, remembered) draws the screen through Metal as the page's monitor draws it (`crt.css`, with its numbers;
  ooe-6502 issue 175): the dark case, the glass with 5% / 7% rounded corners and its rims, the picture inset 4% in it
  (the overscan) at the chosen scaling, and over the glass the phosphor's halo, scanlines at a fixed 3-point pitch,
  the vignette and the reflection, each ramping linearly as CSS gradients do. No curve and no bloom (before 1.8 it
  had both). Each frame goes from the card's buffer into a texture and is drawn once; nothing is drawn between
  frames. Without the look the screen is the Core Graphics layer, and no Metal is set up (but for Sharp, which the
  same shader draws without the monitor). The shader is compiled from source at run time, so the build needs no
  Metal toolchain.

- **The core** is built by Swift Package Manager from [`Package.swift`](../../Package.swift) at the top of the
  repository: the same C++ sources CMake builds for the C API, [`components/capi`](../../components/capi)
  (`ooe_c.h`), which is all Swift sees. `Core/` holds copies of CMake's generated files (the plain variant's
  `emu_build_config.h` and layout symbol, and `apple1_machine.inc`).
- **OOEKit** ([`Kit/`](Kit)) is Swift over the C API: `Machine`, the keyboard's map (`Keyboard.swift`, the
  page's `usb-keyboard.ts` by Mac key code) and the sound's queue (`SampleQueue.swift`, the page's).
  C API 0.5.0's calls are in `Machine` for the OO-2's window
  ([docs/plans/oo2-mac.md](https://github.com/jeffersonjhunt/ooe-6502/blob/445f532fdb24e80a67613692fd52c95e121c54e9/docs/plans/oo2-mac.md), M8): `lights816()` (`ooe_lights816`: A20-A23 and TOPRAM
  after the 32 lamps), `usbLeds` (`ooe_usb_leds`: the USB keyboard's lights) and
  `traceLong(max:)` (`ooe_trace_long`: the trace's rows with the CPU address's bank).
- **The app** ([`OneOffEmulator/`](OneOffEmulator)): the frame loop paced as the page paces it (`Emulator.swift`), the screen as a
  Core Animation layer of Core Graphics images (`ScreenView.swift`), and AVAudioEngine (`Speaker.swift`).
- **Tests** ([`Tests/OOEKitTests`](Tests/OOEKitTests)): Swift Testing, through the C API: the kit boots to the
  BIOS's greeting, a key on the USB keyboard reaches the monitor, the sound card's samples come, the terminal's
  text, OODOS's debug lines taken out of COM1's bytes and the Debug window's log, filter and rows
  (`DebugChannelTests`: a marked line and a full-screen program's, a line cut anywhere between two reads, other
  escape codes passed through, the dropped count, the cap, the levels, process and Find), and a card's file getting the machine's writes (a small program typed at the monitor writes sector 0);
  a disk's file getting them in its own format (`DiskFileTests`: the Disk II's native-mode switches read at the
  monitor write a half track, which a sector image survives, or wipe track 0, which it doesn't; no Apple PROM
  needed); the OO-2 0.17 kit's banner, frame and monitor with no card, its 24-bit labels and one-instruction steps
  (`OO2Tests`); the OODOS card's check (the right bytes taken; a wrong gzip sum, a wrong image sum and a file
  that isn't gzip refused, each saying so), a kept card used as it is and left by a failed fetch, the latest card (the pointer's
  fetched as a new file, the cards kept staying as they were; offline or a bad pointer the newest kept for the
  kit, else the app's own; another kit's pointer leaving the app's, saying so), the app's and the website's JSON
  read by one parser, and the real card fetched from the site and booted to `SYSTEM:/>` (`OO2CardTests`: that one
  needs the network, and fails, never skips, without it); and the OO-2's window's parts at its monitor (`OO2WindowTests`): `lights816()`'s A20
  after an EXAM at `$123456` (TOPRAM dark) and TOPRAM after one in the top megabyte with CTRL's bit, the Mac's
  Caps Lock key never sent and the light the program's on kit 0.17, "MixedCase" typed with the Mac's Caps Lock off and
  on coming out as typed on kit 0.17, kit 0.13 and the OO-1 (the card's Caps Lock taken into each letter's Shift),
  `traceLong`'s bank on a ROM fetch, a breakpoint at
  `putc` (bank `$FF`) stopping the machine when the monitor echoes, an address above `$FFFFF` taken, and each
  kind of machine's saved list kept apart; and Settings ▸ Keyboard's table (`CommandKeysTests`: the defaults, a
  shortcut or the master switch off leaving ⌘ to the app, the app's own shortcuts never mapped, what UserDefaults
  keeps, and the Control press the USB card is sent; and the arrows: each chord's key, Shift passed through, the
  chords not mapped, one turned off, ⌥⇧← and ⌥⇧→ as Alt+Shift by default (the arrow with Alt and Shift held) or
  Ctrl+Shift, whatever ⌥← and ⌥→ are set to, ⇧⌘↑ and ⇧⌘↓ as Shift+Page Up and Shift+Page Down (OODOS's
  scrollback), on by default and apart from ⌘↑ and ⌘↓, what UserDefaults keeps, and the whole press with Shift kept);
  and where the picture goes (`ScreenFitTests`: 800 x 600 at a whole 2x in the default window, with the CRT look too;
  640 x 480 at 3x as before; the mouse mapped onto 800 x 600's picture to its edges; the window's fit a whole multiple
  of the mode that fits the screen).
- **UI tests** ([`Tests/OOEUITests`](Tests/OOEUITests)): XCUITest on the built app, by the apple-xcodebuild
  skill's macOS rules (click, setup in `launchEnvironment`, `-ApplePersistenceIgnoreState YES`): the app starts
  to a lit screen, the power goes off and on, the terminal shows the greeting, takes typing and closes with the
  machine's window (the app quitting), and an SD card's file changes when the card is ejected; Machine ▸ Debug Lines
  opens the Debug window with its levels, program, Find, Pause, Clear, Save… and footer; the debugger
  halts, steps and runs, a breakpoint at ECHO stops the machine when a key is echoed, the CRT look turns on and
  off with the screen lit, ROMs and a disk show in the Apple II menu, and the catalog lists the site's cards
  (that one reads the site's public index); a changed disk's file written back when it is ejected, a quit
  refused at the unsaved-changes prompt leaving the machine's window open and running (⌘Q and the close
  button), the OO-2 opened at launch, its card fetched and booted to `SYSTEM:/>`, `VER` answering
  as OODOS (its version isn't checked), and File ▸ OO-1 1.0 Kit and OO-2 0.17 Kit switching; a pointer of the test's naming another OODOS for kit 0.17
  booting that card at launch instead (OOE_UI_CARD's, a candidate's or a card built from oodos main for 0.17;
  skipped without one) (`OOEOO2UITests`, which need the network for the card, and read no published
  pointer), Break (F15, then ⌘. twice) to the ROM's
  monitor, its 65816 halted, stepped and run in the debugger and stopped by a breakpoint at `putc`, `MKDIR`
  changing the card, which Save SD Card As… copies and Eject writes back; at the OO-2's monitor (a blank card, no
  fetch) the panel's 24 bits with DEP and EXAM at `$123456` seen by the monitor, and Q typed on the screen in the Mac's case, and ⌘Z on the screen reaching a program of the monitor's as Ctrl+Z (`1A`) with Settings ▸
  Keyboard on and nothing once its master switch is turned off in the pane (where the arrows' eight switches show, on, and ⌥⇧← and ⌥⇧→ as Alt+Shift); the OO-1's front panel's lamps and switches; and Settings ▸ Display's CRT Look, Scaling and Phosphor kept through a quit (`OOEUITests`). The app reads
  `OOE_SD_IMAGE` (a card to put in at the start, in place of the OO-2's OODOS card), `OOE_SD_AUTOSAVE` (the quiet seconds before a save; 0 for
  none), `OOE_DISK_AUTOSAVE` (the same for disks), `OOE_SUPPORT_DIR` (the support folder; a run with one keeps no
  breakpoints), `OOE_APPLE_ROMS` (ROM files, colon-separated), `OOE_DISK1` (a disk for drive 1), `OOE_CRT` (1 or
  0: the look at the start), `OOE_DEFAULTS_SUITE` (a defaults domain to keep Settings ▸ Display's choices in, in place
  of the app's own: a test's, so a run changes nothing a person set), `OOE_MACHINE` (`oo1`, `oo2`, or a machine file: the one to start with; the OO-1's
  tests name `oo1`), `OOE_CMD_KEYS` (1 or 0: Settings ▸ Keyboard's defaults with the master switch so, nothing
  kept), `OOE_OODOS_LATEST` (the pointer's URL, a `file:` one for a test; empty for none, as
  offline) and `OOE_TEST_STATE` (1: the screen's accessibility title is the machine's state, read only, so a test
  waits on the machine and never on the clock: its frames, the USB card's keys and mouse taken, the SD card and the
  disk, COM1's transmitter, the splash, and whether the screen has the keys; `Emulator.swift`'s `testState()`,
  `Tests/OOEUITests/MachineState.swift`) for them.
  The screenshot tests run only with `TEST_RUNNER_OOE_SHOTS=1`; their pictures are the result bundle's
  attachments.
  **An OODOS card's programs with the mouse** (`OOEOO2CardUITests`, in the scheme `OODOSCard` only, a Release build: a
  Debug core is too slow for them): the OO-2 boots
  a card and EDIT, and BASIC when the card has it, are driven with the Mac's pointer and keys: the OO-2's pointer
  follows the Mac's, a click lands where it is (File opens; the cursor goes to the clicked cell), Alt+F, Escape and
  a typed key work after the moves and after a click, a click in the text doesn't redraw the screen, each key's
  time to the screen is reported (a measurement, not held to a figure), ⌘F opens EDIT's Find (Settings ▸ Keyboard's Ctrl+F), and ⌘→, ⌘←,
  ⌥→, ⌥←, ⇧⌘→, ⌘↑ and ⌘↓ move EDIT's cursor as End, Home, Ctrl+→, Ctrl+←, Shift+End, Page Up and Page Down do, and
  in EDIT's Compare (a card whose EDIT has it) ⌥⇧→ copies a difference to the right with the defaults, and selects a
  word once the pane sets it to Ctrl+Shift+→; Shift with → and ← marks EDIT's text, and Shift+Home selects as ⇧⌘←
  does; and on a card with DBGT (oodos's test card `dbgcard.img`, from OODOS 2.14; a release's card skips it),
  `dbgt levels` on COM1 puts a line at each level in the Debug window and none, nor a marker, in COM1's terminal; and
  at 800 x 600 (MODE 1) the Mac's pointer is given the USB card at the pixel under it, the picture found by the Integer
  rule (check 15). With `TEST_RUNNER_OOE_SHOTS=1` it also takes the screen with the CRT look on at 640 x 480 and
  800 x 600 and off at 800 x 600, printed to the log as base64 PNG (`OOE-UI SHOT` lines), for the record. The card is `TEST_RUNNER_OOE_UI_CARD` (a path or URL, `.img` or
  `.img.gz`) with `TEST_RUNNER_OOE_UI_CARD_SHA256`, else the one the app opens with (the published pointer's: the
  network); `TEST_RUNNER_OOE_UI_APP` may name another app to drive. How a release runs it:
  [docs/mac-releasing.md](../../docs/mac-releasing.md), "An OODOS card in the real app".

## Testing: on the Mac runner

The app's tests run on the fleet's **Mac runner** (ooe-6502 issue 160): a job of the workflow
[`.gitea/workflows/mac.yaml`](../../.gitea/workflows/mac.yaml), in a fresh macOS guest made for that one job, with
Xcode and XcodeGen and nothing of an earlier run (every run is a cold build), as the guest's user at its own
desktop, so the UI tests take over nobody's screen. It is not the gate of record, which stays the Linux gate
(`.gitea/workflows/gate.yaml`); a run of its default command marks the commit `mac`. With the sdlc skill's
`forge.py`, from a pushed branch:

    forge.py gate start ooe-6502 --ref BRANCH --sha "$(git rev-parse HEAD)" --workflow mac.yaml
    forge.py gate wait ooe-6502 RUN --limit 1500      # 0 passed, 1 did not, 4 still going: wait again

The default command is `make -C apps/mac gate`: `make test`, then `make test-card` (both run; either failing fails
it), each built ad hoc (`CODE_SIGN_IDENTITY=-`: no identity, no team, no Apple account, which a guest never has;
the app has no entitlements to lose by it):

- `make test`: OOEKitTests and OOEUITests, the scheme `OneOffEmulator` (Debug);
- `make test-card`: OOEOO2CardUITests, the scheme `OODOSCard` (Release), on the card the published pointer
  (`latest.json`) names, fetched by its URL and checked by its sum; `CARD=` and `CARD_SHA256=` name another, a
  release's candidate (docs/mac-releasing.md, "An OODOS card in the real app");
- `make test-candidate DMG_URL=... DMG_SHA256=...`: a beta's or a release's DMG fetched by URL and checked, its app
  copied out, and `test-card` driving that app (`TEST_RUNNER_OOE_UI_APP`) in place of the one built. On the runner:
  `gate start ... --workflow mac.yaml --cmd 'make -C apps/mac test-candidate DMG_URL=<url> DMG_SHA256=<sum>'`, a try
  that marks nothing.

Each scheme's log and result bundle are in `apps/mac/build/test/` (`app.*`, `card.*`), and `tools/test-summary.py`
prints its counts and failures in the job's log. What the tests need from the network: the assets site (the
OODOS card, the catalog's index). The XcodeGen is the one `.xcodegen-version` pins: the apple-xcodebuild skill's
cache, else the one on `PATH` at that version (the guest's).

## Building

On a Mac with Xcode (nothing else to install: no CMake, no Homebrew), with the apple-xcodebuild skill's scripts:

    python3 $X/xc-build.py --project-dir apps/mac --platform macos --adhoc
    python3 $X/xc-test.py  --project-dir apps/mac --platform macos --adhoc

or `swift build` / `swift test` at the top of the repository for the package alone, or the Makefile's `test`
targets above. The project (`project.yml`) is XcodeGen's; the `.xcodeproj` is generated and not committed.
**Signed builds** (`make release`) are made on the Mac build host, through the apple-xcodebuild skill's
`xc-remote.py`, never in a runner's guest: the fleet's environment sheet names the host and the tool's settings
(docs/mac-releasing.md, "Where it is built").

## Releasing

The download (the version in `project.yml`'s `MARKETING_VERSION`, universal, Developer ID and notarized, as a DMG) is built by `make release` here, on the
Mac build host (through `xc-remote.py`), from a clean detached checkout; `make adhoc` is the same build ad-hoc signed, with no Apple account, and
`tools/check-release.sh` is its audit. The decisions and the steps:
[docs/mac-releasing.md](../../docs/mac-releasing.md).

## Keeping the package in step

On Linux, `test_mac_sources` (`tools/check_mac_sources.py`) holds `Package.swift`'s `cxxSources` to the sources
CMake builds for `ooe_capi` and the libraries it links, and the copies in `Core/` to the build's own generated
files: a source added to a `CMakeLists.txt`, or a change to `machines/apple1.machine`, fails there first. Its
message says what to change. `test_capi` holds the C API itself.

## Not yet

The OO-2's Apple IIe mode, an OO-2 catalog of cards, the
"Publishing changes from within view updates" runtime warning in the debugger's UI tests (not from appear() or
the tab's refresh: deferring those left it), the debugger's Devices tab, playing `.sid` tunes, and loading
another BIOS.
