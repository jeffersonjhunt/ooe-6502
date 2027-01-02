# Changelog

The Mac app's releases (One Off Emulator, tags `mac-<version>`), newest first. Each version's full notes are on its
tag's Gitea release; how a release is made is [docs/mac-releasing.md](docs/mac-releasing.md).

## Unreleased

Kit `oo2/0.18` (ooe-6502 issue 185; oo-2's hw/design.md, pull requests 79 and 80): kit 0.17's machine with
`dpvideo ... fw=1.2 mem=32` and `dpsound ... fw=1.1 mem=32`, and ROM BIOS 0.18, whose diagnostics name the sound
card's store without a size. The apps stay on `oo2/0.17` until OODOS 2.19's card. Its suite is `test_oo2_kit_18`.

- **The video card's firmware 1.2** (`fw=1.2`): DP_FWVER 1.2, DP_FEATURES byte 3 bit 0, and SCOLS (`$45`), a list of
  scaled columns read from card memory and drawn into an I8 surface in one command, by the spec's pixel rule, with
  T0-T1 runs, KEY and CMAP, clipped to its view and the surface; bad entries skipped and counted in the reply, bad
  arguments refused with nothing drawn. On firmware 1.0 and 1.1 SCOLS is `E_UNKNOWN`.
- **The sound card's firmware 1.1** (`fw=1.1`): DP_FWVER 1.1, DP_FEATURES byte 3 bit 5 (LONG): a sample over 32 KB
  plays whole, a one-shot to its last byte and a looped one from its start and then its loop, its loop points
  anywhere in it, on a ring of wave RAM of the voice's own refilled from the store as it plays. A looped play of a
  sample of 32 KB or less whose loop starts after its first byte goes on the ring too, so it plays its opening once,
  then its loop, as a long one does (ooe-6502 issue 187); firmware 1.0 still plays its loop alone.
- **32 MB of card memory** on either card (`mem=32`, DP_MEMSIZE 512); without `mem=`, 8 MB as the kits before.

## Mac app 1.8 (2026-12-31, with OODOS 2.18)

Kit `oo2/0.17` in place of `oo2/0.16`: the OO-2's north bridge revision 7 and its multiply and divide unit, ROM BIOS
0.17 (File ▸ OO-2 0.17 Kit); the screen (ooe-6502 issue 175): pixel-clear in every mode, 640 x 480 and 800 x 600, with
the CRT look on or off, Settings ▸ Display's CRT Look, Scaling and Phosphor, the web page's monitor as the CRT look,
and the mouse mapped in the mode's own pixels; the OO-AP 0.7 card in the core; OODOS 2.18's card as the one it falls
back on.

The card the app falls back on is OODOS 2.18's (`apps/mac/OneOffEmulator/oo2-card.json`, for kit `oo2/0.17`; 1.7
named 2.16's, for kit `oo2/0.16`): it goes in only offline, or with a bad pointer, and no card kept for the kit. While
the published pointer names a card for another kit (OODOS 2.17, for kit `oo2/0.16`), the app keeps to its own card for
`oo2/0.17` and its subtitle says so. The kits are `oo1/1.0` and `oo2/0.17`. The 1.8 beta (build 202701010534)
was accepted with OODOS 2.18's card on 2027-01-01; the release's app differs from it only in having no "beta"
label (the card checks' test was fixed after it: EDIT.APP and BASIC.APP are in `/Applications` from OODOS 2.18).

The Mac app's screen (ooe-6502 issue 175): pixel-clear in every mode, 640 x 480 and the OO-2's 800 x 600, with the CRT
look on or off. Settings ▸ Display (the owner's layout B) holds the CRT Look (also View ▸ CRT Look, ⇧⌘K), Scaling
(Integer, the default: the largest whole scale that fits, black around it; Sharp: that, smoothed to fill the window;
Stretch: as before) and Phosphor (Colour, the default, or P1, P3 and P4, the web page's), each kept. The window is
fitted to a whole multiple of the mode at the start and when the mode or the look changes, so 800 x 600 is no longer
drawn at 2.4x with uneven columns. The CRT look is now the web page's monitor with its numbers (the case, the glass
and its rims, the 4% overscan, the halo, 3-point scanlines, the vignette and the reflection), without the old curve
and bloom. The mouse is mapped in the mode's own pixels, so at 800 x 600 every pixel is reached.

The OO-2's north bridge revision 7 (ooe-6502 issue 165; oo-2's hw/design.md at 88d8830, "Revision 7: the multiplier
and divider"): `northbridge oo2 rev=7` is revision 6 with ID `$D7` and the multiply and divide unit at
`$F8D100-$F8D17F`, one copy for each CPU at the same address: unsigned and exact at 16, 32 and 64 bits, DZ and OVF,
and a CPU's cycles to its copy held by RDY while its operation runs (the spec's figures: a multiply never waits, a
64-bit divide holds an absolute load straight after its start 6 cycles). It has no switch: a `rev=7` line always
has the unit, and a machine without it says `rev=6` (the owner, 2026-12-31). `test_nb_muldiv` holds it.

Kit oo2/0.17 (oo-2 issue 74): oo-2's machine file with `northbridge oo2 rev=7` and ROM BIOS 0.17, which takes `$D7`
in its card table and the diagnostics' NB1, and tests the unit in NB10 (products, quotients and remainders at 16, 32
and 64 bits, both flags, the results past the width reading 0, each CPU's own copy with CPU 1 fitted). Its suite is
`test_oo2_kit_17`.

The OO-AP 0.7 card (ooe-6502 issue 159, ooap issue 46): the model is ooap-0.7's host contract 0.4 (FWVER 0.4,
MEMSIZE 1 MB), firmware 0.3 and vectors 0.3, vendored in `ooap/0.7`. JOB is 44 bytes: each operand's element width
(a slot, 4, 2 or 1 bytes), ROWS with a pitch, circular and bit-reversed address units, and the integer formats typed
(wrap or SAT with OVF, UNSIGNED, a multiply's shift and rounding, ACC's guard bits); the built-in operations are
ref.jobs' at 0.7, the new ones included (VABS to VAVG, VSCATTER, VSCAN, VHIST, VCMP, VSEL, VCOMPRESS, VEXPAND,
VCOUNT, the shifts and logic, VRAMP, VFIR, VBIQUAD, VCROSS, VRAND), and VFXMUL and VFXDIV are gone (VMUL and VDIV on
FIXED). The lane unit runs a slot of 8, 16 or 32-bit lanes as ref.lanes does. The direct mode: sixteen vector
registers, DIN, DSEEK, DWIN, DOP and the prepared programs (PROG_DEF $21, PROG_FREE $22, DRUN and AUTO), with
host.md's errors, first-error rule and reset table; a program's JOB step names the registers as handle $FFFF, waits
for a ring job under way and goes before the next; MEM_FREE of a handle a program names is E_BUSY. PRECMD ($10)
starts its command on OPBUF's last byte. FXDIV sets OPERR and DZ. FADD, FSUB, FCMP and FMUL take 8 microcycles, FXMUL
8. The microcode engine is firmware 0.3's (the product parts, bit shifts, DSTEP, TSTLT, the raw formats and ARGS2;
COND AODD), and its traces are written again at ooap-0.7; an overlay's operation in a program runs on the engine over
the registers.

Microcode overlays on the OO-AP (ooe-6502 issue 139, ooap issue 29's APE4b): the card is host 0.3 (FWVER), with
DP_FEATURES's OVERLAYS. UCLOAD checks its command (E_PARAM changes nothing; OOAP_U_EMPTY empties bank 1), empties bank 1
as its transfer opens, and at XFERDONE checks the `.MC` file whole, in host.md's order, before it writes the entries
and OVINFO ($20-$2F), or refuses it with E_DATA or E_UCNEED and the reason at +4 and leaves bank 1 empty, as an XABORT
or a reset during the transfer does. Every JOB waits while the transfer is open. An overlay operation ($80-$BF) has the
front end's checks and runs on the microcode engine over bank 0's image, compiled in from the vendored `ap.mc` (the
Mac's copy in `apps/mac/Core/gen`), holding the ring until its last microcycle, whose tick its REPLY comes at. A scalar
command written meanwhile is BUSY at once and served at the overlay's jnext by the HLE, on the registers as the
overlay left them; only what it wrote (R[d], R[d+1] for FATAN2, OPBUF, TEXT) goes back to the engine, which then sets
the scratch state a scalar routine may change to one fixed pattern. UPC shows the engine's address with its bank, and UBRK
halts it. The engine follows ooap's main (issue 37): a command's register selection, argument latch, format latch and
text pointer take effect when CJV serves it, and HOST ERR goes to ERRCODE only then; a job's format latch loads at its
JMAP. CONTROL's RESET leaves a running overlay job to go on (DP_CTRL's RESET stops it), RUN clear halts the engine and
is COND E's halt request, and the `.MC` reader refuses an unknown `needs` bit and an overlay's `k` past bank 0's call
table. `test_ooap_overlays` holds it to the design's cases; the machine files and kits are unchanged.

The OO-AP's microcode engine (ooe-6502 issue 136, ooap issue 29's APE4a): `ooap_engine.h`, the card's datapath one
microword a microcycle, written from ooap's spec (section 8) and `docs/microword.md`: the 40- and 12-bit Am2901 slice
groups, the Am2910 with its 5-deep stack and a bank bit beside each entry, the D bus and its sources, the crossbar, the
aligner, the multiplier, the sign unit, the address units held to their handles (LDPTR), and the trace in ooap's
`docs/trace.md` format. It runs bank 0's image, vendored with ooap-0.6 (`ooap/0.6`, in 0.5's place: `ap.mc`,
`calls.sym`, `crom.bin` beside the headers and vectors), and an overlay in bank 1. `test_ooap_2901` and
`test_ooap_2910` hold the slices and the sequencer to hand-worked cases; `test_ooap_engine` holds the engine to traces
ooap's `usim.py` wrote of bank 0's kernel and ooap's example overlay (`test/host/ooap_traces`, made by
`tools/ooap_traces.py`), every microcycle. The HLE still runs every built-in command and job, and the card still says
host 0.2 (FWVER): host 0.3's UCLOAD and OVINFO, and overlay operations on the engine, are issue 139's.

Two busy CPUs, issue 130's step 2: a cycle of the resumable cores' that the lock has nothing to do with (by bytes,
nothing held, waited for or landing, no locked pins, no vector pull, not CPU 1's write while both run) takes its turn
and is made at once (`CpuPair::quick()`, `quiet()`, `made()`), in the core's `start_cycle()` and where the pair resumes
a core; every other cycle goes the whole way, as before. The cycles and their order are unchanged. `tools/bench/` holds
the measuring script (`speed.sh`: the host's settings, callgrind's counts where the image has valgrind, native MHz and
the web build's speed lines), run on the runner with a command of its own; the builder image now has valgrind for it.
The figures are in the issue, not pinned.

Issue 130's step 4: a peek (the debugger's, the pair's look at what CPU 1's write replaces) no longer counts as an
access to a device's registers, so the /IRQ answers the decoder keeps (issue 126) stay kept through it; with two busy
CPUs, CPU 1's writes had dropped them at every one. And the Session's trace ring is on the CPUs' observers only while it
records (`set_trace()` wires it in and out, between runs, and leaves a caller's observer attached): off, it saw every
cycle and kept none. The external grant's cycles still set what the Console card sees with no grant observer on the
bus (R140-1). Every cycle, its order and every
interrupt are where they were.

`test_disasm` reassembles its round trips with oocc's own `ca65` and `ld65` (ooe-6502 issue 135), at oocc 1.15.0's
commit (`tools/oocc.pin`): `tools/oocc.sh` fetches it from the forge and builds it into the cache once per pin, and
`tools/check.sh` runs it before it configures. Stock cc65 is gone from the builder image and the dev container, and
nothing looks for a `ca65` on the PATH. The test links by a config of its own (oocc's `ld65` has no built-in one for
`-t none`) and names the W65C02S's CPU `W65C02` (oocc's `65C02` is Rockwell's, without WAI and STP). The bytes it
compares are unchanged, and every round trip gives them on oocc's tools as it did on cc65 2.19's. `tools/check.sh` gives every
configure the folder `oocc.sh` printed (`EMU_OOCC_DIR`), and the configure stops when that folder holds no oocc built
at the pin, so a gate can't skip the round trips (R144-1); a change to the pin or to `oocc.sh` is gated whole (R144-2):
`tools/test_map.py select` now gives a path whose rule is `all` the whole gate, `native sanitize web`, the sanitizer
tier too, whether or not the path is the emulator's C++ (R146-1).

## Mac app 1.7 (2026-12-31, with OODOS 2.17)

Kit `oo2/0.16` in place of `oo2/0.14`: the dual-816 card's CPU 1 (Settings ▸ Machine ▸ CPU 1, at the next power on),
bitmap 256's WIDE and BANK; the debugger's fetch breakpoints on either CPU; two busy CPUs run faster; OODOS 2.16's card
as the one it falls back on.

The card the app falls back on is OODOS 2.16's (`apps/mac/OneOffEmulator/oo2-card.json`, for kit `oo2/0.16`; 1.6
named 2.14's, for kit `oo2/0.14`): it goes in only offline, or with a bad pointer, and no card kept for the kit. The
published pointer names OODOS 2.17, for kit `oo2/0.16`, from its publish. The kits are `oo1/1.0` and `oo2/0.16`. The
1.7 beta (build 202612290015) was accepted with OODOS 2.17's build 116 card on 2026-12-29; the release differs from it
only in its version, with no "beta" label.

The Mac app runs the OO-2 on kit `oo2/0.16` (ooe-6502 issue 127), in place of `oo2/0.14`: bitmap 256's WIDE and BANK,
and the dual-816 card's CPU 1, which Settings ▸ Machine ▸ CPU 1 fits at the next power on. Its own OODOS card is OODOS
2.16's. On 0.16's north bridge (revision 6) the CPU card's RAM and flash cycles never reach the backplane, so the Console
card sees them only as the copies MONSEL asks for, and MONSEL is 0 after a reset, as on the real card. So the front
panel's lights show no CPU memory cycles unless a program sets MONSEL, and the card's own compare never fires on a fetch
there. The debugger's fetch breakpoints are now the emulator's own as well (a Debugger816's, as the `emulator` app's
debugger has them): one in ROM or RAM halts the machine there when either CPU fetches there, the hit read as the
card's, and the debugger shows the CPU that fetched. The card's compare stays for what the backplane carries: I/O, reads
and writes, and an NMI breakpoint, which on 0.16 with MONSEL 0 fires only for those (the emulator doesn't raise the NMI
itself).

The C API 0.14.0 adds those breakpoints (ooe-6502 issue 127): `ooe_add_breakpoint()`, `ooe_remove_breakpoint()`,
`ooe_clear_breakpoints()` and `ooe_breakpoint_hit()`, at a 24-bit PBR:PC, for either CPU. One that matches halts the
Console card as its own compare would (`ConsoleCard::host_break()`), `ooe_breakpoint_hit()` names the CPU that fetched,
and CONT runs on past it. They are the Session's (0.13.0), asked in its run loop before each CPU's instructions at that
CPU's own boundary, so the web page could have them too.
Additions only.

Two busy CPUs on the dual-816 card run faster (ooe-6502 issue 123). Each CPU's instruction now pauses before a
cycle and goes on from it, in place of E6's replay, and the bus order is the same, cycle for cycle. A machine file's CPU
1 line may end `lock=address` or `lock=card`, the lock's rule (below: by bytes, now the default).

A lock released with STZ is no longer lost to the other CPU's TSB (ooe-6502 issue 125). CPU 1's write was checked in
its cycle but landed in the next, and CPU 0's locked read of the same byte in that next cycle read the old value, so its
write put the lock back, held by nobody. CPU 0's locked cycle to the byte CPU 1's write is landing in now waits that one
cycle, in both the card's lock and `lock=address`. This closes the lost write for OODOS's KLOCK and KUNLOCK, and for
its `ilk_take` and `ilk_drop`, which meet the same case.

Two busy CPUs, step 1 (ooe-6502 issue 126): the IRQ check is by events. Each CPU's /IRQ is kept between checks
until something may change it: a device's registers reached, a device caught up or its event come, DMA's work, a vector
fetch, a reset, the external grant, or the host's turn (the Session's runs and services, the desktop app's slices, the
debuggers' steps say so). On the OO-2's revision 6 it is kept only until the backplane's hold ends or the backplane is
free again. A card caught up at every check (the sound card's firmware) changes it only when its own interrupt does.
The serial card and the USB card now say when their next event is (the scheduler's), so neither is caught up at every
check; the host's calls into them take their time as the run left them (Device::fed_by_host(),
Decoder::bring_host_fed()), and each host call into them (a byte, a line, a key, the mouse, a pad) catches the card
up first and asks its next event again after, as the SD card's insert() does. A host that doesn't turn keeping on
(Decoder::set_keep_irq()) has both cards caught up at every check, as before. Session::irq() (the panel's lamp,
`ooe_irq()`, the page's `irq()`) answers fresh after a host's change. A machine whose DMA is revision 4 keeps nothing,
as before. What every machine does is unchanged; it costs fewer host instructions (the figures are in the pull
request, not pinned).

The dual-816 card's lock is now by bytes, oo-2's rule (ooe-6502 issue 125; oo-2's hw/design.md, "The lock"), and is the
default. A locked instruction holds the two bytes its first locked read names (and `$000000` after `$00FFFF`), from that
read to its last write. The other CPU waits only for those bytes: a start that would share one, a write to RAM, or a
locked cycle, and the CPU that waited goes first when they are free. A locked instruction on a card's register holds it
the same way against the other CPU's locked cycles. DMA's writes to RAM wait only for a byte that is held. `lock=address`
on CPU 1's line names this rule; `lock=card` keeps the first rule, which held off every write of the other CPU's and
DMA's for the whole locked instruction. Kit `oo2/0.16` with the CPU 1 switch on now follows the rule by bytes (its CPU 1
line has no `lock=` word); `lock=card` keeps the old rule there. With one CPU, or only one of the two running (the other
in WAI, parked, held in reset or stopped), DMA's writes still wait for the whole locked instruction (the MLB rule),
where the spec has them wait for the held bytes alone: only the timing differs.

Kit `oo2/0.16`, the dual-816 CPU card's (oo-2 issue 56, Dual-816 R1): oo-2's machine file with `northbridge oo2
rev=6`, `dma ... rev=5` and CPU 1's line (fitted only with the CPU 1 switch on, off by default), and BIOS 0.16, which
takes the card's `$D6` and `$85`, tests CPU 1 in its diagnostics (NB9: "not fitted" with the switch off) and stops CPU
1 on its way to the monitor and at a cold start. Its suite is `test_oo2_kit_16`. The latest-kit suites, the web page
and the Mac app stay where they are until their own move.

Bitmap 256's WIDE, for a 320-wide picture across the whole screen, and BANK surfaces (ooe-6502 issue 79, oo-2 issue
36). Kit
`oo2/0.15` (BIOS 0.15, 0.14's code) has the video card's firmware 1.1 (`fw=1.1` on its `dpvideo` line). On it, CONFIG
bit 3 on a bitmap 256 layer (TYPE 3) shows its I8 surface 320 pixels across, doubled to the full 640, from a surface of
at least 320 x 240, and centred at 800 x 600 (x 80-719, y 60-539). Scrolling, the wrap at the surface's size, the
palette, transparency and sprites work as on bitmap 256. The card reports DP_FWVER 1.1 and DP_FEATURES's byte 2
bit 6, WIDE256. Without the bit, or on firmware 1.0 (every earlier kit, no `fw=`), bitmap 256 shows 256 across as
before. Firmware 1.1 also takes MEM_ALLOC's and SURF_ALLOC's flags bit 2, BANK, which implies MAPPABLE: when the
host holds the surface, its aperture address starts on a 64 KB bank boundary, so a surface of up to 64 KB lies in
one 65816 bank. MEM_HOST keeps it at a bank's start or moves it to one. If no bank's start has room, MEM_HOST fails
with E_APERTURE and never places the surface elsewhere. The card reports this as DP_FEATURES's byte 2 bit 7, BANK.
Surfaces without BANK, and every surface on firmware 1.0, are placed as before. The latest-kit suites move to `oo2/0.15`. The web page and the Mac app stay on kit `oo2/0.14` until they move
to a later kit.

The north bridge's revision 6, the dual-816 CPU card's (ooe-6502 issue 111; oo-2's hw/design.md), with CPU 1 absent.
`northbridge oo2 rev=6` on a machine file's line gives ID `$D6` (STATUS's revision 6) and its registers at `$40`-`$4F`:
CPUID, CPUCTL (RUN1, PARK1, SEEN, PARKED), START1, IPI and IPIACK, ROUTE, LOCK0-LOCK3, MEMMODEL, MONSEL and the private
page, PRIVPG. IVBASE, TBCTL's tick flags and the latches behind SEC and MS0 have a copy for each CPU. The bridge's and
the DMA controller's registers take no wait state; the backplane's cards are reached through one write queue of four
entries, I/O and aperture writes posted, with the poll after an I/O access made while /IRQ is low or a poll is still
due (one cycle) and the cards' interrupts held off /IRQ until it is made; IRQL, IRQH, IRQWHO and the native IRQ vector
read the live poll and make no poll cycle, waiting only for what is queued and a poll that is due, so they read as
revision 5's fresh poll. ROUTE takes an ID's interrupt off CPU 0. MONSEL 1 copies CPU 0's RAM and flash cycles to the
backplane, exactly, and survives the /RESET pulse into Apple IIe mode; the Console card sees only what the backplane
carries, and its grant waits for the queue to drain. With no CPU 1, setting RUN1 leaves SEEN at 0. Without `rev=`, revision 5, as every kit's file has it,
unchanged.

The DMA controller's revision 5, the dual-816 card's (ooe-6502 issue 112): `dma ... rev=5` gives ID `$85` and
transfers that run while the CPU runs, only under `northbridge oo2 rev=6` (which still builds with revision 4). A copy from RAM to RAM uses no
backplane and takes as long as before, one RAM access a CPU cycle. A fly-by or an aperture transfer holds the
backplane, not the CPU: its takes go through the bridge's queue after what is queued, and a CPU cycle on the backplane
(an I/O or aperture access) or a read of the interrupt poll during a burst waits for the burst to end, so BURST limits
the wait; a take that a register write arms starts after that write.
Channel 7's mirror is written as two word writes. Revision 4, and every kit, is unchanged.

The dual-816 card's CPU 1 (ooe-6502 issue 113): a second W65C816S, off by default. A machine file's second `cpu`
line, `cpu w65c816s name=cpu1`, after CPU 0's and only with `northbridge oo2 rev=6`, is read and checked always, and
fitted only with the switch: the emulator's `--cpu1`, the C API's `ooe_set_cpu1()` and the test API's `set_cpu1()`.
With it off, a machine is as it was. With it on, RUN1 starts CPU 1 at START1 (its reset vector's fetch sets SEEN),
PARK1 holds it, and the two CPUs share the bus a whole instruction at a time, in the order of their cycles: an IPI
wakes a WAI, a locked read-modify-write (INC, DEC, ASL, LSR, ROL, ROR, TSB, TRB on memory) is never split, CPU 1's
I/O and aperture reads take 4 cycles, and DMA revision 5 runs beside both. The test API's `regs816(cpu)`,
`cycles(cpu)`, `waiting(cpu)`, `cpu1_started()` and `break_at_long(cpu, ...)`, and the C API's `ooe_regs816_cpu()`,
read either CPU. The debugger and the apps show CPU 0 (issue 114); the emulator's step (`s`) runs both CPUs until
CPU 0 has made its instruction, so CPU 1 keeps pace. With CPU 0 in STP the machine stops only if CPU 1 can't run: in
WAI, its tick or an IPI still wakes it. A speed change while CPU 1 is behind keeps its cycles' times. The test API is
0.16.0, the C API 0.12.0.

CPU 1 in the debugger and the apps (ooe-6502 issue 114). The web page's Settings (the OO-2's, a CPU card section) and
the Mac app's Settings ▸ Machine have a CPU 1 switch, off by default and kept, which takes effect at the next power on
on a machine whose file has CPU 1's line (the kits the page and the app carry have none yet: the setting says so). With
CPU 1 fitted, the debugger's CPU tab picks CPU 0 or CPU 1 for its registers, listing and Step (the other CPU runs
meanwhile), says what CPU 1 is doing, and the trace names each cycle's CPU; the emulator's debugger has `cpu 0|1`,
its prompt naming the CPU, and its breakpoints are the selected CPU's. `--trace` lines get a seventh field, the CPU,
with each CPU's own cycle numbers (docs/BUS_TRACE.md), and the cycle profiler counts each CPU apart, CPU 1's in a
`cpu1` line (docs/PROFILE.md), where CPU 1's cycles had been counted as CPU 0's and its total could wrap. On the
dual-816 card's north bridge the Console card's compare and lights follow MONSEL's CPU, and a CPU's internal cycles
stay off the backplane, so MONSEL 0 shows no RAM cycle on the lights. The C API is 0.13.0 (`ooe_set_cpu1()` now also
sets the open machine's next power cycle).

The dual-816 card's two CPUs share the bus cycle by cycle (ooe-6502 issue 115), in the order of the card's reference
model (oo-2's hw/design.md, "The dual-816 card in the emulator"): the cycle that starts first is made first, CPU 1's
cycle 16 master ticks after CPU 0's, and the order holds inside instructions. CPU 1 can see a 16-bit word CPU 0 is
writing half-written, as the card would. While one CPU holds the lock (MLB), the other's locked cycles and writes to
memory wait, and DMA revision 5's writes to RAM and the Console card's grant wait for either CPU's; a CPU that has
stopped (parked, held in reset) holds none. Clearing RUN1 stops CPU 1 at its next cycle, so a 16-bit store of its can be
cut between its bytes, as the spec warns. A breakpoint left by a continue, in the debugger or the Console card, doesn't
stop again before its CPU has moved. With CPU 1 off, or idle (in WAI, parked, held),
the machine runs as before. A CPU part-way through an instruction shows the registers of its start until it is whole;
the test API's `break_at_long(1, ...)` stops only between CPU 1's instructions (test API 0.16.1).

The test API 0.15.0 (ooe-6502 issue 85, additive) waits on a condition: `run_until()`, `wait_for_screen()`,
`wait_frame()`, `dp_ready()` and `dp_reply()`, each failing with `error()` naming the wait and its limit.

## Mac app 1.6 (2026-12-23, with OODOS 2.14)

The COM1 Terminal, an xterm on the OO-2, with Send Break (⌘.) and a status bar; a Debug window for OODOS's debug
lines (⇧⌘L); Settings ▸ Controllers, which controller is which and its buttons; kit `oo2/0.14`, with no Caps Lock in
the app or the OO-2's card; an OO-2 card's version may carry a pre-release label; OODOS 2.14's card as the one it
falls back on.

The card the app falls back on is OODOS 2.14's (`apps/mac/OneOffEmulator/oo2-card.json`, for kit `oo2/0.14`; 1.5
named 2.12's, for kit `oo2/0.12`; the 1.6 beta, accepted with 2.14 beta build 90's, named that): it goes in only
offline, or with a bad pointer, and no card kept for the kit. The kits are `oo1/1.0` and `oo2/0.14`; the
`latest.json` pointer the app reads is 1.5's.

The COM1 Terminal (ooe-6502 issue 64, the owner's option A). The Mac app's Serial Terminal is now the COM1 Terminal
(still ⇧⌘T), and on the OO-2 it is an xterm, for OODOS 2.14's full-screen programs on COM1: resizable, its size given
to OODOS when asked (`ESC [ 18 t`, the cursor's place, `ESC [ c`); UTF-8, line drawing and SGR's 16 colours; the
keys an xterm sends (the arrows, Home, End, Ins, Del, Page Up and Down, F1-F12, the modifiers, Option as Escape);
the mouse's reports (xterm's 1000, 1002 and 1006); the second screen (1049). ⌘. (Machine ▸ Send Break) puts a break
on COM1's line, which OODOS 2.14 takes as Break for COM1's program. A status bar says the speed, UTF-8, the colours,
the mouse, sixel and which program has COM1. Sixel is not drawn: the terminal answers without it. The web page's
Terminal on the OO-2 does the same at the CRT's 80 × 30, its break on Pause or Cmd+. on a Mac. The Debug window and
the Debug tab read OODOS's new markers (oodos issue 182): each line's program, shown beside its process and in the
Program menu, and the machine's DEBUG setting, in the footer; the older marker is still read. C API 0.11.0 adds
`ooe_send_break()`, with its web binding `sendBreak`. The OO-1's terminal is as before.

No Caps Lock in the apps or the OO-2's card (ooe-6502 issue 73, oo-2 issue 34). Kit `oo2/0.14` (BIOS 0.14, oo-2's
firmware 1.2 for the USB card) is the latest: its card keeps no Caps Lock, so a letter's case is its Shift's, and the
Caps Lock key is passed to the program as any key, its light the program's (LEDS). The emulator's USB card takes
`fw=1.2` (ID `$B2`, no FWFEAT bits); `fw=1.0` and `fw=1.1` are as before. The Mac app and the web page move to kit
`oo2/0.14` and type exactly the characters the host makes, its own Caps Lock included: they keep no Caps Lock, never
send the Caps Lock key, and send a letter with Shift when its case differs from the card's own Caps Lock (so typing
is exact on the OO-1 and the older OO-2 kits, whose cards keep one, too). C API 0.10.0 adds `ooe_usb_caps_lock()`,
the card's own Caps Lock, with its web binding. Removed: the Mac app's toolbar CAPS lamp and its following of the
Mac's Caps Lock, and the web page's CAPS toggle and its setting. The Mac app's card for kit 0.14 comes with OODOS
2.14 (oodos issue 183): 1.6 falls back on 2.14's.

Typed text comes out as given, whatever the USB card's Caps Lock is (ooe-6502 issue 66). The OO-2's card (firmware
1.1) starts with Caps Lock on, so text the headless emulator typed with Shift for capitals came out with each
letter's case turned over: `type ECHO MixedCase\r` gave `echo mIXEDcASE`. Now the headless emulator's `type` (the
SDK's `oo2-test` `usb` step) and the test API's `type_usb()` decide each letter's Shift as its turn comes, by the
keyboard's Caps Lock light, so the letter is the one asked for; a `key capslock` still turns Caps Lock over, and
text typed after it is still exact. The card's power-up state is unchanged. The web page's paste and the Mac app
don't type this way (the page sends letters without Shift, as Caps Lock gives them; the Mac app's machine Caps Lock
follows the Mac's), and are as before.

The OO-AP, the OO-2's optional math card, in the emulator, off by default (ooe-6502 issue 1, oo-2 issue 1). Kit
`oo2/0.13` (BIOS 0.13, 0.12's code) has the card's line in its machine file, and the emulator fits it only when its
OO-AP switch is on: `--ooap` on the command line, `ooe_set_ooap()` in the C API (0.9.0), `set_ooap()` in the test API
(0.14.0). With the switch off, module 5 is empty and the machine is as before. With it on, the card answers at
`$F85000`, and scalar add, multiply and divide can be typed at the ROM's monitor. The web page and the Mac app stay
on kit `oo2/0.12`, without a setting for the switch, until their own re-vendor units.

The OO-AP does everything ooap 0.5 defines but overlays (ooe-6502 issues 56 and 57): the transcendentals (SIN, COS,
TAN, ATN, ATAN2, EXP, LN) by the card's own CORDIC, bit for bit what the card gives; FTOA and ATOF through TEXT, as
GW-BASIC's STR$ and VAL in MBF mode with SINGLE; and JOB, every vector operation, over the card's 256 KB, with the
protocol's MEM_WRITE and MEM_READ to move the data. All are held to ooap's own test vectors. `ooap/0.5` replaces
`ooap/0.2`. A JOB runs at once in the emulator; the card's time for one isn't modelled yet. Overlays (UCLOAD) are
still to come.

Game controllers can be set up, in the Mac app's Settings ▸ Controllers and the web page's Settings, Controllers
(ooe-6502 issue 65): which controller is which of the OO-2's gamepads (1-4 or none) and of the joysticks (1-2 or
none), its face buttons by place (as on a SNES-style pad, the default) or by letter, each of its buttons remapped to
one of the OO-2 pad's, Reset to default, and a picture of the pad that lights as its buttons are pressed. The
settings are remembered by the controller, through a reconnect and a relaunch: on the Mac by its name, its kind and
the order it came in among those alike (GameController gives no vendor or product number and no serial); on the page
by the browser's Gamepad.id (which has the vendor and product numbers where the browser gives them) and that order.
A controller not set up takes the lowest free number, as before.

A Debug window for OODOS's debug lines (ooe-6502 issue 63, for OODOS 2.14's debug channel, oodos issue 169): in the
Mac app, Machine ▸ Debug Lines (⇧⌘L, also in the Window menu); on the OO-2's web page, the debugger's Debug tab. On
the OO-2 the lines are taken out of COM1's bytes by their marker, so COM1's terminal shows the shell without them, and
the Debug window shows each with its frame (the machine's own time), its process and its level's letter, coloured by
level (errors red, warnings yellow, info as it is, debug cyan, trace dim). Levels E W I D T, all shown at first, a
program filter, Find, Pause (the lines keep coming; the view stops following them), Clear and Save…; a footer with
the levels shown, the lines kept and the lines OODOS said it dropped.

The Mac app's serial terminal has no Caps button now (ooe-6502 issue 73): COM1 gets exactly the characters the Mac
types, its own Caps Lock and Shift as in any Mac app. The OO-1's monitors know only capitals: type them so.

An OO-2 card's version may carry a pre-release label, as OODOS 2.14 beta build 90's does (`"version":
"2.14-beta-b90"`): the Mac app refused that card's JSON, so it couldn't boot the OO-2. A version is digits and dots,
then perhaps `-` and a label of ASCII letters, digits, dots and dashes; anything else is still refused. A labelled
version comes before its release and after the version before it (2.13, then 2.14-beta-b90, then 2.14), and two
labels of the same numbers go run by run, digits as numbers and the rest as text (beta-b90, beta-b100, rc1). The card
is kept under its own name (oodos2-2.14-beta-b90.img), never its release's. The web page doesn't read the version.

## Mac app 1.5 (2026-12-18, with OODOS 2.12)

The OO-2's video card's screen modes, 640×480 and 800×600, and its text layer's cell size; the OO-2's four gamepads
from the Mac's game controllers; ⇧⌘↑ and ⇧⌘↓ as Shift+Page Up and Page Down, each its own switch; OODOS 2.12's card
as the one it falls back on.

The card the app falls back on is OODOS 2.12's (`apps/mac/OneOffEmulator/oo2-card.json`; 1.4 named 2.8's): it goes in
only offline, or with a bad pointer, and no card kept for the kit. The kits (`oo1/1.0`, `oo2/0.12`) and the
`latest.json` pointer the app reads are 1.4's.

⇧⌘↑ and ⇧⌘↓ (issue 23) are Shift+Page Up and Shift+Page Down, for looking back at OODOS's console, as switches of
their own in Settings ▸ Keyboard, on by default; ⌘↑ and ⌘↓ no longer carry Shift, so each pair can be turned off
apart. The keys sent with the defaults are as before. The card's UI tests gain check 12 (issue 19): Shift with the
arrows marks text in EDIT.

The OO-2's video card draws a hardware text cursor and a hardware mouse pointer (oo-2 issues 23 and 29, ooe-6502
issues 40 and 45), for OODOS 2.13, in the app and the web page. The cursor (CURCTL to CURCOL at `$70-$78`) sits on
a text layer's cell, a block or an underline at any cell size, in the cell's colours swapped or a palette entry of
its own, blinking on its own count, and moves with the layer's scrolling. The pointer (PTRCTL to PTRIMG at
`$30-$39`) is the card's own black-and-white arrow, or a shape a program loads from an I8, I4 or RGB444 surface of
up to 64×64, drawn at its hotspot in front of everything, clipped at the screen's edges. Both latch at the vertical
blank; DP_FEATURES says CURSOR and POINTER. A program that doesn't use them sees the same picture as before.

The OO-2's USB card's four gamepads (issue 10), in the app and the web page: a game controller is a gamepad, by the
lowest free number, as well as a joystick as before. OODOS programs read them as input events.

The OO-2's text layer takes a cell size, columns and rows (oo-2's configurable text layer, issue 28): CELLW,
CELLH, COLS and ROWS at a layer's `+$A-$D`, latched at the vertical blank, so a program can show 80×60 text with an
8×8 font or 106×43 with a 6×11 one, the border past what the cells cover; a shape out of range shows nothing and
sets SURFBAD. DRAWTEXT takes a glyph width (its flags' bits 7-3) and heights to 32. With the registers at 0, as
every program today leaves them, the picture is unchanged.

The OO-2's video card has screen modes (oo-2 issue 17, ooe-6502 issue 29): it lists its own modes (SCREEN, MODES,
MODESEL and the 32-byte MODEINFO at `$46-$6F`), 640×480 at 59.94 Hz (entry 0, the default) and VESA 800×600 at
60.32 Hz, and a program chooses one, latched at the vertical blank. The layers, sprites and splash follow the mode as
hw/design.md says; the card enforces each mode's limits (one direct layer and 16 sprites a line beside it at
800×600); scrolls and text COLS/ROWS (with COLSHI and ROWSHI) are 16 bits, sprite X and Y 15, surfaces up to
65,535 each way; DP_FEATURES says MODES. The frame's size reaches the front ends: the C API's `ooe_video_width()` and
`ooe_video_height()` (0.8.0), the page's `videoWidth()` and `videoHeight()`, the host's PPM screens; the Mac app and
the page scale an 800×600 frame to the same 4:3 picture. A program that doesn't write SCREEN sees 640×480 exactly as
before; OODOS uses them from 2.12 (its `MODE`, and programs by the video group's interface 4).

A cycle profiler for tools and tests (issue 33): `CycleProfiler` counts exactly where a run's CPU cycles go, by
instruction, call and interrupt, with DMA and interrupt entries apart, and writes a text profile
([docs/PROFILE.md](docs/PROFILE.md)) that oocc's `util/profile/` reports on. A Session or the test API's Rig (0.13.0)
takes a caller's observer with `set_observer()`, kept through power cycles and reloads. A machine with no observer
runs as before.

## Mac app 1.4 (2026-12-13, with OODOS 2.8)

Command- and Option-arrows as the keys a Mac keyboard lacks; ⌥⇧← and ⌥⇧→ on their own, for EDIT's Compare; the
OO-2's pointer follows a single move onto the picture; OODOS 2.8's card as the one it falls back on.

## Mac app 1.3.1 (2026-12-11, with OODOS 2.7)

The OO-2's Caps Lock follows the Mac's after a program sets it; a pre-release build says "beta" in its title and
About panel.

## Mac app 1.3 (2026-12-10)

The OO-2's mouse works; Command shortcuts as Control keys (Settings ▸ Keyboard); the trademarks in the About box;
the menu bar names the app One Off Emulator.

## Mac app 1.2 (2026-12-09)

The OO-2 at launch (kit `oo2/0.12`), with the latest OODOS 2.x by the assets site's `latest.json`; Step on an idle
machine; its own icon, the OOE-6502 plate.
