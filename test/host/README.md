# Host tests

Tests for the CPU cores, the devices, the machines (the OO-1 on its 1.0 kit, the OO-2 on its kits and its proof
machine, the Apple-1, Ben Eater's) and the apps. They need a C++20 compiler; `python3` (for the app and tools suites) is optional. The Apple-1 and
Eater suites run our own test ROMs, committed built in `roms/` with their sums (`roms/MANIFEST`, held by
`tools/check_kit.py`; `make -C test/host/roms check` reassembles them with oocc's ca65 and ld65 and compares). From the
repository's root:

```sh
python3 tools/fetch_fixtures.py          # optional; without it the suites that need its fixtures skip
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

Run a suite directly for its full output:

```sh
./build/dev/test/host/test_cpu_smoke
HARTE_VERBOSE=1 ./build/dev/test/host/test_harte wdc65c02  # every failing case, not just the first
```

Each suite carries labels for what it covers (the table at the end of `CMakeLists.txt`; `ctest --print-labels`,
`ctest -L video`), and `tools/check.sh changed` picks suites by them through `tools/test-map.txt`
([docs/testing.md](../../docs/testing.md)). A suite with no labels fails the configure. A long suite can be split
(`set(EMU_SPLIT_<name> N)` before its `emu_add_test`): N CTest entries `<name>_1ofN` ... of one binary, each
taking every Nth case by `OOE_TEST_SHARD=K/N` (`harness.h`), and `<name>_cases`, which holds them to every case
(`check_split.py`, reading the cases from `OOE_TEST_LIST=1`). Both variables work on any suite by hand:

```sh
OOE_TEST_LIST=1 ./build/fast/test/host/test_bios_sd              # its cases' names, none run
OOE_TEST_SHARD=2/3 ./build/fast/test/host/test_bios_sd           # the second of three shares
```

## Suites

A selection, the suites most often asked about; every suite and its labels is a line of
[CMakeLists.txt](CMakeLists.txt)'s "Labels" table, which configuring holds to the suites.

| Suite | Covers | Fixtures |
|---|---|---|
| `test_cpu_smoke` | hand-checked datasheet facts: reset vector, N/Z, binary overflow, valid-BCD ADC/SBC, NMOS `JMP ($xxFF)`, JSR/RTS, what BRK and IRQ push; reset/IRQ/NMI sequences, WAI/STP; SYNC and VPB as an observer sees them | none, always runs |
| `test_dormann_*` | Klaus Dormann's functional tests, three runs: `6502_functional_test` on each model, `65C02_extended_opcodes_test` on the W65C02S. Traps on the first failure | `*.bin` |
| `test_harte_6502`, `test_harte_wdc65c02` | Tom Harte's SingleStepTests: one instruction from a random state; registers, RAM and **every bus cycle** (address, data, direction) compared | `harte/<cpu>/*.txt` |
| `test_harte65816_native`, `test_harte65816_emulation` | Harte's SingleStepTests for the 65816 (the OO-2's W65C816S, `cpu65816.h`): every opcode from native and from emulation-mode states; registers, RAM and every cycle's address (A0-A23), direction, data (where Harte has it) and pins (VDA, VPA, VPB, E, M, X, MLB). MVN and MVP run a whole move | `harte65816/65816/*.txt` |
| `test_cpu65816` | the 65816 beyond one instruction: IRQ, NMI and ABORT in both modes (vectors, what's pushed), ABORT from the pin on a test bus (a store, a read-modify-write, a 16-bit store, a stack push, a long store and a JSR, in both modes: the instruction finishes, its registers are put back, its own address is pushed), WAI and STP, an interrupted MVN resumed by RTI, 24-bit routing on the Decoder, `cpu w65c816s` in a machine file and the Session running it; and the proof machine (`machines/w65c816-proof`), which resets in emulation mode, goes native, uses 16-bit registers and bank 1, and says OK on its ACIA | none |
| `test_oo2_proof` | the OO-2's M1 to M5: its proof machine (`machines/oo2-proof`, ROM `test/host/roms/oo2proof.s`) booted on the test API's Rig to its banner on COM1 (reset through the boot shadow, native, a long jump into ROM_FIXED, the vectors copied, the shadow off, a slot's page shown); the north bridge revision 5's boot shadow (reads from flash page 0, writes to RAM, BOOTCTL written 0 only, `bootsel`), ROMPG0-ROMPG2, ROMCTL's FLWE before the flash's program sequence, the built-in wait states (I/O and ROM reads one, RAM, ROM writes and the reserved range none), M2's registers at reset and the free offsets reading $FF; the poll and IRQWHO with the serial card and the tick, IVBASE and the driven IRQ vector (its wait state, the spurious entry, emulation mode's memory vector), the timebase at 10.23 MHz, the RTC and the random source, NB + $03 free (EMUCTL removed: no I/O view, no guard, emulation mode's store into the system area kept), `label_long` and `break_at_long`, and the test API's waits on a protocol card (`dp_ready`, `dp_reply`, the events passed on the way kept); M3's DMA revision 4 (ID $84, ASPACE and DSPACE, /TOPRAM reaching the RAM under the top megabyte and the CPU never, the flash by its 21-bit offset with one wait state, the CPU card's view without a space, a fly-by from the flash to the serial card, channel 7's mirror through the bridge) and the SD card's revision 2 (ID $72, DATAW, IDENTIFY's flag, a WIDE grant a word), the ROM's lines for each on an SD card the suite builds, and with none; and the machine file's `northbridge oo2`, `space=rom`, `topram`, 4 KB `space=io` and `rev=`; M4's video lines and screen; M5's lines for the USB card's revision 2 (a gamepad the test sets) and the Console card's revision 2 (the switches), on COM1 and in the text layer, and the Console card's EXAM and DEP by the external grant while the ROM runs (the grant, take, access and idle cycles in the trace, in time) and while halted (at one cycle number), with /TOPRAM, an I/O cycle and the CPU card's own registers reading $FF; the sound card's line, and the splash's sound loaded as the OO-2's ROM loads it (BOOT_LOAD, the object by DMA channel 2 from flash pages 9-10 in two runs, BOOTSOUND with the handle) and heard | none |
| `test_oo2_irq` | the test API's raised IRQs (0.11.0): a hand-written 65816 program on the kit's machine with `bootsel` counts the spurious entry's and module 7's IRQs; `spurious_irq()` taken once at entry 15 (IRQWHO NONE while held), `module_irq()` once at its module's entry (IRQL and IRQWHO showing it), each held while I is set and dropped at the vector fetch or a reset; one at a time, module $F and an empty module refused, and both refused with no machine or no OO-2 north bridge (the W65C816 proof machine) | the kit (oo2/0.1) |
| `test_oo2_apple` | the OO-2's Apple IIe mode, stage A1 (oo-2's hw/design.md, "Apple IIe Mode"): on the proof machine by hand, MODE's APPLE asking for the /RESET pulse, the `apple` clock until a hard reset, the IIe's map in banks $00-$05 and $0E from the switches with the bank byte ignored, the $C000 page's lines (USB card, the bridge, the Disk II, an empty slot), $C019 in the mode's cycles, the Disk II at $C0E0 and at its native block, the DMA controller idle | |
| `test_oo2_kit_15` | kit oo2/0.15 (the OO-AP's line in its machine file, fitted only with the switch on; the video card's firmware 1.1): what each ROM BIOS from 0.5 to 0.15 added, every case still true of BIOS 0.15 (the earlier kits are frozen, held by `tools/check_kit.py` alone). BIOS 0.5's Apple IIe launcher (oo-2's hw/bios.md, "Apple IIe mode"): the monitor's I, switch 20 and BIOS_APPLE; with the owner's IIe ROMs, the image in bank $0E, the character set on the video card, banks $00-$05 cleared, Applesoft's prompt and its banner drawn, a typed line, the speaker, Ctrl-Reset and START, DOS 3.3 from slot 6; with no image, the monitor kept and carry set; the flash kept through a power cycle. BIOS 0.6's NB + $03 reading $FF. BIOS 0.7's OS boot ("The OS boot"): a FAT card made in the test with a hand-assembled 65816 `BOOT.BIN` that prints what the call handed it and the boot record, checked against the machine; a key in the window, no card, no FAT volume, no `BOOT.BIN` and one over 64 KB; a 64 KB `BOOT.BIN`; the monitor's S and B. BIOS 0.8's `BIOS_MONITOR` and `BIOS_APPLE` after a `BOOT.BIN` wrecked bank 0 ("Leaving to the ROM"). BIOS 0.9's IRQ handlers keeping Y (decision 32): an MVN interrupted by a COM1 byte and a USB key copies whole; A, X, Y come back. BIOS 0.11's USB card at `$B2` with firmware 1.1: Caps Lock on and lit from power-up, and kept off through START. BIOS 0.12's dump stopping at `FFFFFF` (decisions 41-42): `FFFFF0.FFFFFF`, `FFFFFF.FFFFFF` then `.000F`, and `1000.101F`. Its diagnostics are `test_oo2_diag`'s | `apple2e`, `disks` (the IIe's cases say SKIP without them) |
| `test_oo2_kit_15_carried` | BIOS 0.1's, 0.2's and 0.4's behaviour on oo2/0.15: the banner and the card table on COM1 and the screen, the monitor typed on the USB keyboard, B with no card, `load_kit()` refusing two machine files; the splash from flash page 8 and over by itself, the monitor's W to a free page and of the BIOS's pages (asked twice, a no writing nothing, a yes starting the new BIOS); the splash's sound from flash pages 9-10, Break stopping it, no sound card, BEL ringing the card's bell, BEEP and STOP | none |
| `test_oo2_kit_16` | kit oo2/0.16, the dual-816 card's (oo-2 issue 56): BIOS 0.16's diagnostics passing with CPU 1 off and on (NB1 taking $D6, D1 $85, NB9 SKIP or PASS); NB9 saying "CPU 1 NOT FITTED" with it off, the run going on to its end and a key to the monitor; CPU 1, started from the monitor's R and counting, held when its program goes to the monitor by BIOS_MONITOR and by BRK, its count still | none |
| `test_oo2_kit_17` | kit oo2/0.17, north bridge revision 7's (oo-2 issue 74): the boot to the monitor with "OO-2 BIOS 0.17" and the bridge's unit there; BIOS 0.17's diagnostics passing with CPU 1 off and on (NB1 taking $D7, NB10 the multiplier and divider's test: off, on CPU 0's cases, saying CPU 1's copy wasn't tried; on, each CPU's copy tried and CPU 1 held after it) | none |
| `test_oo2_kit_18` | kit oo2/0.18, the cards' 32 MB, the video firmware 1.2 and the sound firmware 1.1 (ooe-6502 issue 185): each card's DP_FWVER, DP_FEATURES bytes 2 and 3 and DP_MEMSIZE on the kit, by the spec's tables; on each card as the kit's lines make it, a handle past 8 MB written and read back by MEM_WRITE and MEM_READ through DP_DATA, by a DMA grant, and on video by the aperture (the sound card's read back by CHECKSUM), each write checked at the handle's own address | none |
| `test_ooap_scalar`, `test_ooap_fixed` | the OO-AP's model (`ooap.h`) against ooap's vendored test vectors (`ooap/0.7`), every record through the card's registers: result and ERRCODE bit for bit, FTOA's text byte for byte, FATAN2's second result; the transcendentals bit for bit against the card's own algorithms (the set `card`) and within their ulps of the true value (`bound`) | none |
| `test_ooap_jobs` | the OO-AP's JOB against ooap's job vectors (`ooap/0.7/vectors/job`): each record's handles moved in and out by MEM_WRITE and MEM_READ a word at a time through the DMA side, R0-R7, then the REPLY, the registers and every handle's bytes | none |
| `test_ooap_gwbasic` | the OO-AP's model against GW-BASIC's own answers (ooap's contract (d), `ooap/0.7/gwbasic`), with the differences the owner ruled on and no other | none |
| `test_ooap_regs`, `test_ooap_timing` | the OO-AP's identity, registers, resets, interrupt and refusals, held to ooap's vendored `ooap.h`; BUSY in the card's microcycles, RUN and STEP, the machine file's `ooap` line | none |
| `test_ooap_2901`, `test_ooap_2910` | the microcode engine's Am2901 slice group (every source, function and destination, the carry, overflow, shifters and fills, both widths) and its Am2910 (every instruction on pass and fail, the stack full and empty, the bank kept beside each entry, the 12-bit counter), each against hand-worked cases from ooap's spec, section 8 | none |
| `test_ooap_engine` | the microcode engine (`ooap_engine.h`) over the vendored bank-0 image against ooap's `usim.py`, trace for trace (`ooap_traces/`, made by `tools/ooap_traces.py` from an ooap checkout at the pin): bank 0's kernel, FLD and FST in each format and mode, the traps, SYNC; ooap's example overlay (LDPTR's walk, a scalar command served at a jnext, an add through the call table, a probe outside its handle); the deepest call path; `cover.trace`, on `cover.mc`'s own bank 0, every code of every field of the microword the others leave out | none |
| `test_ooap_overlays` | the OO-AP's overlays (ooe-6502 issue 139): UCLOAD by DMA against the same file loaded directly, its refusals in host.md's order with their reasons, a JOB behind a UCLOAD seeing the new overlay and waiting for its XFERDONE, an abort or reset mid-transfer leaving bank 1 empty, an overlay's REPLY at its last microcycle (against a second engine's count), OVINFO and UPC as the debugger reads them, an overlay that keeps state in R9 across jnext failing as on the card, a command written mid-element leaving the job's format latch, CONTROL's RESET leaving a running overlay job, and a command served at jnext keeping the overlay's registers (`ooap_traces/`'s overlays) | none |
| `test_ooap_lanes` | the OO-AP's lane unit (`ooap_lanes.h`) against ooap's `ref.lanes`, case by case (`ooap_lanes/lanes.txt`, made by `tools/ooap_lanes.py` from an ooap checkout at the pin): every L operation at each lane width and FIXED, with SAT and UNSIGNED, and the reductions | none |
| `test_ooap_direct` | the OO-AP's direct mode (ooe-6502 issue 159): a program against the same work as ring jobs, DWIN read with no side effect, DSEEK seen by the next instruction (while a ring job runs too), a program's JOB step waiting for a ring job and going before the next, lane instructions beside a ring job, the reset table, the errors, MEM_FREE refused for a program's handle, PRECMD on OPBUF's last byte, and an overlay's operation in a program over the vector registers | none |
| `test_ooap_diag` | the ROM's diagnostics' stage 11 on the kit's machine with the OO-AP switch on | none |
| `test_ooap_monitor` | the OO-AP switch on kit oo2/0.15 (ooap's plan, section 10): off, module 5 is empty; on, scalar add, multiply and divide typed at the ROM's monitor on COM1, and a divide by 0's DZ | none |
| `test_pia` | the 6821: DDR select, input/output mixing, read-only flags, clear-on-read, write handler, IRQ enable | none |
| `test_via` | the 6522: ports, PCR edges, IFR/IER, T1 one-shot (N+1.5) and free-run (N+2) with PB7, T2 and pulse counting; a timer interrupt and a WAI wake-up through the CPU to the exact cycle | none |
| `test_acia` | the W65C51N (Eater's board): stuck TDRE, DTR and transmitter gating, receive and its interrupt, programmed reset | none |
| `test_tl16c552a` | the TL16C552A: a UART's registers, FIFOs, triggers, the timeout, IIR's priority, errors at the FIFO's top, overrun, TEMT, loopback, reset, the senders and RTS; the LPT and its printer | none |
| `test_serial_card` | the serial card: its ID, unused offsets, INTSTAT (the VIA's bit too), the DMA streams (COM1's receive ring, COM2's transmit in loopback, AUTOSTROBE), one /WAIT a card access | none |
| `test_lcd` | the HD44780 through a 6522 in Eater's 8- and 4-bit wirings, busy/AC and data reads, line wrap and shift; PS/2 bytes on CA1 | none |
| `test_decoder` | offsets, unmapped space, later-wins overlap, read-only ROM, module IDs, the north bridge, routes into the flash and I/O spaces with read-only and VPB, IRQ wiring, devices kept in lockstep with bus cycles; RDY wait states: one access held N cycles, counted by the CPU and seen once on the last cycle, a 6522 timer running through them | none |
| `test_backplane` | the backplane's north bridge (hw/design.md): reset and /BOOTSEL maps, any block in any window, the RO and ROM bits and the cartridge, the I/O hole ahead of the windows, VEC on vector pulls, the /IACK poll, the WAIT registers kept as storage that slows nothing (wait states come by a card's /WAIT since B2), MODE/STATUS/ID; the BIOS self-copy boot run as 6502 code on `machines/backplane.machine` | none |
| `test_flash` | the flash's two chips (step B5): the program sequence at each chip's own command addresses, the old AND the data; a chip left after `$A0` programming the next write anywhere; 8 KB sector erases and a chip erase; each chip's status (data polling, the toggle bit) on its own, through byte and word cycles; a busy chip ignoring writes, a broken sequence back to reading; the part's typical busy times at the CPU clock; RO windows keeping every command out; software ID; the test-only hooks | none |
| `test_clock` | the one clock, the kit's `clock` lines (the roadmap's phase 2, step 6; phase B, B-2b, B-3b): its figures pinned, the kit's lines held to them (8,181,818 Hz, seven OSC clocks in four cycles, Apple II mode's 1,020,484), and each card that keeps real time seen from outside at its default clock (the DS3231's second, the flash's byte program, the UART's character, the Disk II's steps, the bridge's tick and TBSUB, the video card's frame); each tick 8,181 or 8,182 cycles; Apple II mode's 912 OSC clocks in 65 cycles | none |
| `test_timebase` | the master tick (`timebase.h`, phase B's B-2a): 6,300,000,000 / 22 Hz, 20 crystal clocks; every locked row exact (OSC 20, 7.16 MHz 40, 8.18 MHz 35, 10.23 MHz 28, Disk II 140), Apple II mode's 65 cycles 18,240 ticks, the foreign crystals (25.175 MHz, 1.8432 MHz, 7,159,090 Hz, 32.768 kHz, 1 MHz) exact after 1,100 s and on the right tick at cycle 10^9, `cycles_at(time_of(n)) == n` over a sweep, domains that can't be kept refused | none |
| `test_ds3231` | the DS3231 on its own: BCD registers, a second of CPU cycles, rollovers to the century, leap years 2000 and 2100 (the chip's rule), 12 h mode through noon and midnight, writing the seconds, alarm 1 and alarm 2 in each mask mode, flags cleared by writing 0 and the INT pin, the square wave's edges at 1 Hz to 8.192 kHz, CONV and BSY (and its own 64-second conversion), OSF and EOSC on the battery, aging and the temperature, a clock change keeping the second and a conversion in real time, set_time's milliseconds into the second | none |
| `test_rtc` | the north bridge's clock: the power-on set-up, a TICK each second after its 132-bit read, SEC latching all seven across a year's end, TICK a flag that never interrupts, SET's holding copy and timing and OSF cleared, RTCREG/RTCDATA queued, an alarm's ALARM, RTCDATA unable to change INTCN or RS, SET a strobe a read-modify-write cannot resend, BUSY at 7.16 MHz and across a clock change, Apple II mode hiding it while it keeps time, resets; the debugger's `rtc` with a pending SET; the clock's second kept through the random source's draws; a session keeping the chip through a power cycle | none |
| `test_machine` | machine descriptions: the Apple-1 map they build, options, the `flash` line (two chips, an even size, the ROM override), `space=`, `wait=`, the `drq` flag (and `drq=N` refused, naming CARD), the `northbridge`, `dma` and `console` lines, every parse error naming its line, the built-in default; the 6522/6551 and peripheral lines and their errors; consoles | none |
| `test_eater` | our test ROMs on the Eater machines: two lines on the LCD on 8 lines and on a 4-bit wiring described inline, every write after the busy flag read back; `kbd.rom` typing every printable character through the PS/2 keyboard and CA1 interrupts onto the LCD; the test monitor over the 6551; a bit walking up port B | `roms/` (committed) |
| `test_loader` | `load_image`: short files, missing files, images that don't fit; `load_hex` (Wikipedia's worked example, CRLF, bad checksum, truncation, data past $FFFF, extended addresses); ld65 label files, 24-bit ones and `resolve_long` | none |
| `test_disasm` | lengths against how far the core actually moves PC, every opcode of both models; every opcode reassembled by ca65 to the same bytes, three operand patterns | round trip needs oocc's `ca65`/`ld65` at `tools/oocc.pin` (`sh tools/oocc.sh`), else skipped |
| `test_debugger` | each command, breakpoints in the run loop and `step`, fetch without side effects, store obeying ROM; bus trace lines character for character, through a north bridge; the 65816's Debugger816 on the OO-2 proof machine (step, list, 24-bit breakpoints and labels, fetch, store under the guard, register edits) | none |
| `web_boot_oo2` (`--preset web`) | `apps/web/test/boot-oo2.mjs`: the OO-2's WebAssembly module under node. The OO-1's module's own calls (open errors, frame budgets, bytes as Latin-1, the video card's frame and memory, a breakpoint through the SPI registers, the trace, an SD save that fails) are vitest's, in `apps/web/ui/src/port/wasm-port.test.ts` beside WasmPort's (`web_boot`'s `boot.mjs` until 2026-12-18) | Docker (`tools/web_build.sh`) |
| `test_session` | the WebUI's core on the backplane with the BIOS, in 60 Hz frame budgets: boot to the monitor, a serial round trip, HALT/CONT/run through the panel, a breakpoint on a label set through the SPI registers, output arriving while halted, the card's IRQ ending a WAI, lamps, the trace ring, START and power cycling, STP, a machine without a panel, errors | the kit |
| `test_console_card` | the Console card on a backplane machine: registers and masks, KEYS clear-on-read, the key interrupt (IRQH bit 6), LOCK from CTRL and the keyswitch with the remote panel still working, LOAD ADRS/EXAM/DEP in physical memory with the address stepping, the HALT switch and CONT single-step, a program halting itself, fetch breakpoints on all 20 address lines halting before the instruction, read/write breakpoints latching their cycle, the /NMI action, START, lamp duty, DISPLAY and frozen lights; revision 2 (the OO-2's): 24-bit registers, CTRL's and BPCTRL's TOPRAM, EXAM and DEP by the external grant (untimed while halted; while running, outside the CPU's lock and before a DMA take), I/O cycles, and the machine line's `rev=2` needing a 65816 | none |
| `test_dma` | the DMA controller, revision 2: the window SELECT names, CARD and its reset values, 24-bit ADDR and DEST, the poll, the grant by module, the release rule and the 64-cycle hold-off, /WAIT on a grant, registers and reset, the master enable, memory to memory with HOLD and DEC, single/demand/block against a test card with exact stolen cycles, BURST, TC to the card, STATUS and the interrupt, AUTO, priority, ABORT, timers running through DMA cycles; 6502 code doing a 64 KB copy on the backplane in 131,073 cycles while it waits in WAI, woken by the DMA interrupt | none |
| `test_bios` | the backplane BIOS on `backplane.machine`: boot from flash to the Woz Monitor prompt with the copy matching the flash, the north bridge read through the monitor, a program run with R, the read-only copy, NMI into the monitor (Break turning the clock's tick off), and the /BOOTSEL boot of the same image from RAM | the kit's `bios.rom` |
| `test_rom_boot` | the Apple-1 booted headless on our test monitor with scripted keys and a captured screen: the banner and prompt, examine, no phantom key at reset, lower case raised, a program written and called, the same on the W65C02S | `roms/a1mon.rom` (committed) |
| `test_app_tty` | the real app in a pty: Ctrl-C and SIGTERM restore the terminal and exit 0 without leaks (LeakSanitizer); a missing ROM exits with an error; nothing is logged without `--log`, and `--log FILE` gets the run; a bad `--machine` file stops it with file and line | `roms/a1mon.rom`, `python3` |
| `test_app_debug` | the debugger in the app: Ctrl-] and `r`, `--halt`/`--break`/`--symbols`, the OO-2's 65816 under `--halt` and a 24-bit `--break`, Ctrl-C at the prompt, `--load` HEX and raw (over ROM too), STP, a Console card halt as "panel" and `r` releasing it, `--trace` checked and diffed; bad arguments refused before the terminal goes raw | `roms/a1mon.rom` and its labels, `python3` |
| `test_app_eater` | the app on `eater.machine`: the test monitor through the serial port, `kbd.rom` onto the LCD box; a machine with nothing to talk through is refused | `roms/`, `python3` |
| `test_app_headless` | the app run by a program through pipes: `--until` (both CPUs), `--exit-on`, `--cycles`, `--timeout` and `--end-on-eof` with their exit statuses, `--screen` and `--screen-text` on the OO-2, and the debugger scripted from stdin: `until`, `wait`, `type` and `key` as USB keys the BIOS monitor answers, `mouse` on the USB card's buttons, `text`, `screen`; bad values refused | `oo2/0.15`, `roms/a1mon.rom`, `python3` |
| `test_sid_audio` | the SID's output stage: the DAC's zero and the mixer's DC on each model, envelope and volume scaling, 3OFF, the filter's LP/BP/HP slopes, notch and LP+BP, the cutoff curves' ends, resonance's gain, muting, an attack from zero, reset stilling the filter, and the audio path leaving the chip as `clock()` would; on the card: samples per second at either crystal, SID A left and B right, the DC draining, the level, the half-second buffer, a `$D418` sample on each model, the model on both chips | none |
| `test_sid_file` | `.sid` files: the PSID/RSID header, the stub's page, vectors and KERNAL exits, CTRL from the clock and the second SID, refusals; hand-assembled tunes played on the card: 50 Hz, the KERNAL's CIA rate and NTSC frames to the clock, a VBI song kept to the frame interrupt when init retimes CIA 1 (its interrupt on or off) and a CIA song following it, an init waiting for a raster line, an RSID reading `$FF` there and a PSID the line, the song in A, a tune's own interrupt at `$0314` or `$FFFE`, play and init under the I/O | none |
| `test_sid_corpus` | a sample of the tunes under `fixtures/SIDs`, subfolders included (`SID_COUNT`, 12, 0 for all; `SID_SEED`, printed, 1 if unset): a PSID's play routine first called within 2 frames of init's return (a VBI song; a CIA song's, whenever its timer says), then on time (and not twice over) for 2 s from that call, however long init runs; no jam; heard within 10 s (the card's audio, five loud windows anywhere: not a single click, but volume writes repeated, as digis play, and staccato notes count); RSIDs, and PSIDs that take the raster interrupt themselves and are never played, run without jamming (and, the latter, without an interrupt storm); BASIC RSIDs, refused, skipped and counted; the rule itself checked on synthetic tunes whether the fixtures are there or not | the owner's `.sid` files (the sample only) |
| `test_sd` | the mass storage card: registers, start-up, READ/WRITE/FLUSH/IDENTIFY on the raw card with LBA and COUNT advancing, the two buffers' timing to the cycle, BUFPTR, every error, a command while BUSY, card in and out, /RESET, DRQ, a host file written through; 6502 code on a backplane reading by CPU loop and by DMA channel 0 both ways, at a byte a cycle; the session keeping the card through a power cycle | the kit's `bios.rom` for the last case |
| `test_sd_fat` | the SD card's FAT against images mkfs.fat and mtools made (`sd/`, from `tools/make_sd_images.sh`): FAT12 on a whole card, FAT16 and FAT32 in a partition, long names and their checksums, case flags, a fragmented file, a directory over many clusters, clusters past 65,535, damaged chains; MOUNT, UNMOUNT and LIST through the card's registers, unit ranges and read-only rules, writes landing in the file's own clusters | none |
| `test_bios_sd` | the BIOS's SD commands on backplane.machine: C809R lists a FAT12 card and a FAT32 one, C80CR boots fat12's BOOT.BIN by DMA and it prints through $C80F and returns; no BOOT.BIN, an empty one, no card in the slot, a card with no FAT, a card still starting up, a machine without the card | the kit |
| `test_oodos_card` | OODOS 1.0's card, frozen in the kit (`sd/oodos.sparse`, made by oodos's `oodos/tools/make_card.sh`: cpmtools, mkfs.fat, mtools) and cpmtools, both ways: DRIVES.TXT read through the card, then A.IMG mounted by MOUNT as unit 1; the directory label, an SFCB every fourth entry, each file's entries, stamps and records at LBA = track × 16 + sector, by the DPB from the kit's `diskdefs`; OODOS's BDOS writes a file, the card booted in a Session and WRITEOO1.COM run at its prompt (`OODOS_CARD_FAULT`: phase 1's stand-in writer, wrong on purpose), and with `OODOS_CARD_OUT` the card is saved for oodos's `test/interop.sh`; the CCP's REN and ERA on A: (phase 4a), what they leave checked, and with `OODOS_CCP_OUT` that card saved for `interop.sh --ccp`; the card's own ERASE, RENAME, SET and INITDIR (phase 4b1) from A: on A: (`[CONFIRM]`, a wildcard rename, attributes, password protection and two files' passwords, INITDIR's SFCBs taken away and made again with the XFCBs moved out of their places, the label's stamp modes and name), what they say and leave checked, and with `OODOS_UTILS_OUT` that card saved for `interop.sh --utils` | the kit |
| `test_oodos_boot` | OOLDR (oodos's `ldr/`), the frozen card's `/BOOT.BIN`, booted by C80CR: the test OODOS.SYS's segments byte for byte at their physical addresses, the entry's windows, I and D, units 1 and 2 mounted with their flags; then every refusal with its message (DRIVES.TXT's by line, the drives, OODOS.SYS's header, the CP/M reader's damaged directories), on cards built in memory from the committed one's files, and an `oodos-32m` drive; the card changed under OOLDR at its labels (the kit's `ooldr.lbl`: a unit gone, a card that stays busy); its rigs are the test API's (`ooe::test_api::Rig`), the API's proof | the kit |
| `test_oodos_e2e` | OODOS from the committed card as its owner would boot it: the monitor, C80CR, OOLDR, OODOS.SYS, `A>`; HELLO.COM from A: through the BDOS (the CCP's Open and Read), its tail (in capitals, phase 4a's CCP), its image byte for byte at `$0300` and nothing past its BSS touched, again after the warm boot; `NAME?` for a name not on A:; WRITEOO1 writing a file through the BDOS, HELLO after it, File Exists the second time | the kit |
| `test_test_api` | the test API as a consumer outside the tree takes it: `test_api_consumer/` configured against the build tree's CMake package (`find_package(ooe-6502 COMPONENTS test_api)`) and built by its Makefile from `ooe-test-api.pc`, each `boot_kit` booting the kit to the monitor's greeting and driving it (the serial line, the USB keyboard, the screen's text, memory both ways, a break at `GETLINE`, the SD slot, and the waits on a condition: `run_until`, `wait_for_screen`, `wait_frame`) | the kit, `python3`, `make` |
| `test_capi` | the C API (`components/capi`, `ooe_c.h`) as the Mac app drives it: the kit's machine file opened by itself, the greeting, a key on the USB keyboard reaching the monitor, the serial line, the video card's frames, the sound card's samples at the rate asked, an SD card in, saved and out, power and START, a machine not open answering quietly, the OO-2's gamepads (0.3.0) | the kit |
| `test_mac_sources` | `tools/check_mac_sources.py`: `Package.swift`'s C++ sources are exactly CMake's for `ooe_capi` and the libraries it links, and `apps/mac/Core`'s copies of the generated files are the build's | `python3` |
| `test_trace_diff` | `tools/trace_diff.py`: relative cycles and gaps, each field, `?` wildcards, `--from`, malformed traces exit 2 | `python3` |

Suites with fixtures exit 77 when their fixtures are absent, which CTest reports
as **Skipped**, not Passed. Check the skipped count: a green run that skipped
the CPU test suites hasn't run them. `test_harte` fails, rather than passes,
if its fixture directory exists but holds no cases.

## Fixtures

What the tests can use that is not in the repository. All of it goes in `test/host/fixtures/`, which is gitignored
whole: nothing there is ever committed. Two kinds: the public CPU test suites, which a script fetches, and ROMs,
disks and tunes that are someone's copyright, which **you supply yourself, from your own copies**.

| In `test/host/fixtures/` | What it is | How it gets there | The suites that use it | Without it |
| --- | --- | --- | --- | --- |
| `6502_functional_test.bin`, `65C02_extended_opcodes_test.bin` | Dormann's functional tests for the 6502 and the 65C02, two 64 KB images | `tools/fetch_fixtures.py` | `test_dormann_*` | they skip |
| `harte/` | Harte's single-step cases for the NMOS 6502 and the WDC 65C02, a folder a CPU | `tools/fetch_fixtures.py` | `test_harte_6502`, `test_harte_wdc65c02` | they skip |
| `harte65816/` | Harte's single-step cases for the 65816, native and emulation mode | `tools/fetch_fixtures.py` | `test_harte65816_native`, `test_harte65816_emulation` | they skip |
| `apple2e/` | Apple IIe ROMs: the enhanced IIe's 16 KB main ROM, its 4 KB video character ROM, and the Disk II card's two 256-byte PROMs (boot and sequencer) | your own | `test_iie`, `test_disk2_prom`, the IIe's cases of `test_oo2_kit_15`, the page's e2e `iie.spec.ts` | they skip (a case says SKIP) |
| `disks/` | Apple II disk images the IIe tests boot: a DOS 3.3 `.dsk` (143,360 bytes) and a `.woz`, each booting to a hi-res menu | your own | `test_iie`, the IIe's cases of `test_oo2_kit_15`, `iie.spec.ts` | those cases skip |
| `SIDs/` | `.sid` tunes, at any depth | your own | `test_sid_corpus` (a sample of them) | it skips the sample |

- **The files of your own are found by their bytes, never by a name:** a suite asks for each by its size and a hash
  ([fixture_find.h](fixture_find.h) has the list), so a file may have any name, and a file that is another
  revision or another disk is not found: its cases skip, as if it were absent. No test says a file's name.
- **A skip passes.** Suites with fixtures exit 77 when theirs are absent, which CTest reports as Skipped: read the
  skipped count. So `tools/check.sh` (every tier, and a run by names) **refuses to run unless all seven are
  there** and the folders are not empty: it says which are missing and stops. `ctest` by itself runs without them.
- **A worktree or a fresh clone** gets them as links to a checkout or folder that has them: one link for each
  folder and for each of the two images, never file by file.
- **From an address, in place of by hand.** The gate's builder image ([tools/builder/](../../tools/builder/README.md))
  is one more user of this section: when it is built, `tools/fetch_fixtures.py` fetches the public suites, and
  one step copies the builder's own ROMs, disks and tunes from private storage into these same places. That step
  reads a list, one entry a line: an address, a tab, and a destination that is one of the three places above
  (exactly one tab between the two; either side may hold spaces):

      <an address ending in /><TAB>apple2e/           a folder there, into this folder
      <an address><TAB>disks/<a name>                 one file, to that path
      <an address ending in /><TAB>SIDs/

  Blank lines and lines starting with `#` are skipped. The list names where someone keeps their copies, so it is a
  private setting of whoever builds the image and is never committed; nothing it fetches is listed or named in a
  log. To use it for your own image, keep your copies where a read-only key can reach them and give the build
  that list and the key ([tools/builder/gate-data.sh](../../tools/builder/gate-data.sh) says how it reads them).

`tools/fetch_fixtures.py` fetches both from pinned commits into `fixtures/`,
which is gitignored. Neither is vendored: Dormann's tests are GPL-3.0 and the
full Harte set is ~1 GB. Dormann's binary is checked against a sha256, because
`test_dormann` hard-codes its success addresses. Harte defaults to 100 cases
per opcode for each CPU (~7 MB on disk); `--cases 1000` is ~69 MB and still
quick to fetch. The 65816's set (MIT) goes to `fixtures/harte65816/` on its own
(MVN and MVP have 100 cases a file, whole moves; `--skip-harte65816` leaves it):
~38 MB at 100 cases, ~144 MB at 1000. Fixtures are format 2 (with bus cycles) since Phase 4; older
ones fail with "re-run tools/fetch_fixtures.py".

**Apple IIe ROMs** are Apple's copyright and are never fetched or vendored.
To run the Apple II mode tests that need them, put your own in
`fixtures/apple2e/` (gitignored with the rest): the 16 KB main ROM
(`$C000-$FFFF`, or the two 8 KB halves) and, optionally, the 4 or 8 KB video
character ROM. Without them those tests skip; everything else uses a
stand-in ROM the tests write themselves.

**`.sid` tunes** (HVSC's and others) are their composers' copyright and are
never fetched or vendored either. Put your own in `fixtures/SIDs/` (any depth: a whole HVSC
copy is fine, as the test plays a sample) for `test_sid_corpus`; without
them it skips the sample (its check of the rule on synthetic tunes still runs). `SID_DIR` points it at another folder instead. `test_sid_file` builds its own
tunes from a few hand-assembled bytes.

## Things to know

- **Everything gets the same flags.** Code under test and tests alike build
  with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`. Phase 0
  exempted the core until Phase 2 restyled it.
- **ASan/UBSan come from the `dev` preset** (`EMU_SANITIZE`). `test_app_tty`
  relies on them: LeakSanitizer is what turns a leak at exit into a failure.
  Dormann takes ~1 s with them; it took ~16 s while easylogging++ was on the
  hot path.
- **Phase 2 changed no results.** At 1,000 cases per opcode, the restyled
  core's `HARTE_VERBOSE` output is byte-identical to the `beta` core's (860
  failing cases, all invalid-BCD decimal), and Dormann traps at the same
  address after the same 30,646,176 instructions.
- **Dormann has blind spots.** It only tests INX on $FE→$FF→$00→$01, so an N
  flag taken from bit 6 instead of bit 7 passes it. It cannot see bus
  traffic either: an NMOS read-modify-write that re-reads instead of
  writing back, or a wrong invalid-BCD result, passes Dormann and fails
  Harte (both checked by mutation in Phase 4).
  Don't read a Dormann pass on its own as a clean core.
