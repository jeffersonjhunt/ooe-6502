# The machine port

The WebUI (`apps/web/ui`) reaches the machine only through one interface,
`MachinePort` (`apps/web/ui/src/port/machine-port.ts`). Today one backend
implements it, `WasmPort`: the emulator compiled to WebAssembly and running
in the page. The interface is shaped so that a second backend, a WebSocket
to the native emulator or to the real board's ESP32, can replace it without
touching the UI.

## What is in it, and why

Everything in the port is something the real board can also do:

| Group | Calls | On the board |
|---|---|---|
| Physical panel | `setSwitches`, `setPanel` (HALT/ENABLE, S INST/S BUS CYCLE), `setLock`, `press` (LOAD ADRS, EXAM, DEP, CONT, START), `setPower` | the Console card's switches and the keyswitch |
| Card registers | `cardRead`, `cardWrite` | the card's SPI header, which the ESP32 plugs into |
| Serial | `sendSerial`, `FrameState.serialOut` | the serial card |
| Inspection | `readMemory`, `physical`, `resolve`, `setTrace`, `readTrace`, `FrameState.lights`, `FrameState.regs` | memory and the latched cycle over SPI; the lamps; the bus spy's trace |
| The dual-816 card's CPU 1 | `setCpu1`, `stepCpu`, `FrameState.cpu1`, `TraceRow.cpuNo`, `connect()`'s `cpu1Socket` | CPU 1 fitted in its socket (taking effect at the next power on); with the panel halted, CONT until the chosen CPU has made an instruction; its registers (an emulator's only, as `FrameState.regs`); the CPU of each traced cycle (ooe-6502 issue 114) |
| Video | `watchVideo`, `FrameState.video`, `FrameState.videoCard` | the video card's VGA output (a capture device, for the board); its CTRL and layer 0's setup, read without a bus cycle, so the page can tell a program's picture from the BIOS's text screen |
| USB | `sendKey`, `stopTyping`, `sendMouse`, `mouseAbsolute` | the USB card's keyboard and mouse (the board: a USB keyboard and mouse plugged into it) |
| Joysticks | `setJoystick` (`caps.joysticks`) | the serial card's two DE-9 joystick ports (the board: joysticks plugged into them; a backend without the ports says `joysticks: false`) |
| Apple II mode | `insertCartridge`, `readApple`, `FrameState.apple` | ROM A's image 0 and set 0 with the owner's IIe ROM and character ROM in them (the board: the BIOS's flash update writes them from the SD card), and the Disk II card's PROMs; the north bridge's MODE and the IIe's switches, read without a bus cycle; the AMODE lamp |
| Disk II | `insertDisk`, `ejectDisk`, `readDiskInfo`, `saveDisk`, `setWriteProtect`, `readDisk2`, `FrameState.disk` | the Floppy Emu in the drive's place: an image in, out, written back; the drive's light |
| SD card | `hasSd`, `insertSd`, `ejectSd`, `readSdInfo`, `saveSd`, `setSdWriteProtect`, `FrameState.sd` | the card in the mass storage card's slot: an image in, out, saved with the machine's writes; the card's light |
| Real-time clock | `readClock` | the north bridge's DS3231 and its registers, for the debugger; the emulator sets it from the page's clock at `connect`, as an owner sets a board's |
| Sound card | `readSound`, and its registers through `readMemory(0xC500, 0x80, "io")` | the card's 6510 and its SIDs, for the debugger |
| Video card memory | `readCardMemory`, `writeCardMemory` | a revision 2 card's own 2 MB (hw/video-rev2.md), for the debugger's `vram`, without bus cycles. Emulator only for now: the board has no way in but the CPU's (the aperture, the port), so a backend without one returns null |
| Sound | `listen`, `FrameState.audio` | the sound card's audio and the USB card's speaker, mixed (emulator only: the board's cards play through their own jacks) |
| A tune | `playSid`, `playSong`, `stopSid`, `FrameState.soundRunning` | a `.sid` file onto the sound card (emulator only, `caps.sid`: on the board a program on the CPU would load it) |
| Pacing | `setClock`, `onFrame`, `connect`'s `hz` and `speeds` | the clock select, from the machine's `speeds` (its file's `speeds` line, else 1.02 MHz, "native" and "max"; "native": the machine's own, its file's `clock cpu` line, which `connect` reports); the ESP32's report rate |

**Not in it yet:** the north bridge revision 7's multiplier and divider switch (ooe-6502 issue 165). The core has
it (`Session::Config::muldiv`, the C API's `ooe_set_muldiv()`), on by default, so a page whose machine file says
`northbridge oo2 rev=7` has the unit; a `setMuldiv` call comes only if the owner asks for it on the site.

The UI never calls the emulator's debugger. Breakpoints are the Console
card's BPADDR/BPCTRL comparator, written through `cardWrite`; Run, Halt and
Step are the HALT switch and CONT. So whatever works in the browser works
the same way against the board.

`caps` says what a backend cannot do. The emulator has no bus-cycle step
(`busCycleStep: false`: it runs whole instructions, so S BUS CYCLE steps an
instruction). The board cannot show the CPU's registers (`registers: false`
there), and needs a capture device on its VGA port for `video`. A backend
that cannot take a cartridge says `cartridge: false`; one whose sound comes
out of the machine itself, as the board's does, says `audio: false`, and
one that can't load a tune onto the sound card without a program says
`sid: false`.

`readMemory` reads CPU addresses (through the windows), physical ones, or
`"io"`: the cards' registers at the addresses the native map gives them
($C000-$CFFF), which Apple II mode hides from the CPU behind the Apple's
own. The Devices tab reads the cards that way, in either mode.

The page never ships Apple's ROMs. `insertCartridge` takes the owner's
(16 KB for $C000-$FFFF, and optionally the 4 or 8 KB character ROM) and
writes them into ROM A's image 0 and set 0 with the power off: the machine
starts afresh (the name is older: it was the cartridge, ROM B, until B5).
Images and sets 1-3 stay as they are; null erases image 0 and set 0. Image 0
and set 0 are erased and written only when the IIe ROM's or the character
ROM's bytes differ from the ones the row last wrote: a call that changes the
Disk II PROMs alone, or passes the same bytes again, keeps what they hold. ROM A's
blocks 0-5 keep what they hold through power cycles, as flash does, whoever
wrote them (the row or a program's flash update), until the page goes; they
are never written back to a file. (The core's Session does the same for an
OO-2's whole 2 MB flash, its IIe pages 4 and 5 included; the OO-2's page has
no cartridge, `caps.cartridge` false.) `WasmPort` writes the files into the
module's own memory file system and no further; the page keeps them in the
browser's localStorage for next time (ui/cartridge.ts), and Eject forgets them. Disks are the same: the page keeps
the last one in IndexedDB (ui/disk-store.ts), with what was written to it,
and never uploads it. A disk stays in its drive through power cycles.

## Calls and frames

Calls that only send (`setPanel`, `press`, `sendSerial`, ...) are fire and
forget. Reads return promises, because over a socket they are round trips;
`WasmPort` resolves them at once.

State arrives as a `FrameState` about once per animation frame: cycles,
power, halted, stopped (STP), the /IRQ line, the measured speed, the clock
the mode fixes and whether it is Apple II mode (both as the frame's run
left them), the serial bytes since the
last frame, and, only while asked for (`setLights`, `watchRegisters`,
`watchVideo`), lamp duty, registers and the video card's frames, so a closed
debugger or another scene costs nothing. `video` is the card's last finished
frame (640x480, RGBA), sent only when it is a new one; `setClock` also tells
the card the CPU clock, so it keeps 60 frames a second at any speed.
`audio`, while `listen(rate)` asks for it, is the machine's samples since
the last frame at that rate, left and right interleaved, -1 to 1: SID A
left, SID B right, and the speaker (the IIe's `$C030`) in both; `listen` is kept through power cycles, and `listen(0)` stops the card
making them at all. Time is the CPU's, so a halted or stopped machine is a
silent one (the board's card would play on). `playSid` starts a `.sid`
file's song on the card as hw/design.md's player would (the tune at its
load address, the stub, the clock and the chips' model from the header),
writing the card's registers itself; `soundRunning` says the card's 6510
still runs it, so a page sees a power cycle or START's /RESET stop it.

Lamps are 0 to 1: the share of bus cycles each line was high since the last
frame (weighted by wait states), or exactly 0/1 while halted, when they
show the latched cycle, or what EXAM/DEP last touched.

## WasmPort

- **Pacing:** one budget per animation frame, clock rate × the time since
  the last frame, capped at 100 ms so a tab back from the background does
  not race to catch up. "Max" runs 50,000-cycle slices until 10 ms of the
  frame are used.
- **Files:** each page's module has its machine's kit built in (the OO-1's
  `backplane.machine`, the OO-2's `oo-2.machine`, the BIOS and its labels),
  so `connect()` needs no fetches beyond the module itself (the OO-2's page
  fetches its OODOS card apart).
  `connect()` answers the BIOS's version, read from the greeting in its ROM,
  and the machine's own CPU clock (`hz`: the core's `nativeHz()`, the machine
  file's `clock cpu` line), which the page shows and offers as native, and
  the speeds the toolbar offers (`speeds`: the core's `speeds()`, the
  machine file's `speeds` line, else 1.02 MHz, native and max).
- **The owner's BIOS:** `new WasmPort({ bios })` writes a ROM of the
  owner's own build into the module's file system (and no further) and
  opens the machine on it, with no labels (the built-in ones are another
  build's). A new BIOS is a new machine: the page restarts to change it.
- **Strings are bytes** (Latin-1), as a serial line is.
- **Speed:** ~21 MHz under node; real time at 7.16 MHz was about a third of a
  core (8.18 MHz since OODOS 0.24: about 14% more cycles a second). If that is ever too much for the main thread, the same interface
  can front a Web Worker.

## A WebSocket backend (later)

The messages follow the calls one for one; frames are pushed by the server
at its own rate. For the board, the ESP32 would also need to set the switch
register over SPI (SWR and PANEL are read-only physical switches today), so
a remote LOAD ADRS or DEP works. That is a small hw/design.md addition to
make when the bridge is built.
