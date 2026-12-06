# The OO-AP: the plan

**Status: DRAFT for the owner (2026-12-06).** Plan only: nothing is built until the owner decides. Each question has
options and a recommendation, marked PROPOSED. Then each milestone is its own branch, in the repository that owns it,
merged on the owner's word. Written from:

- oo-2 main `b5e8f56`: `hw/expansion/ooap-design.md`, `hw/expansion/ooap-emulator-spec.md`, and `hw/design.md`'s
  "The OO-AP", "The device models" and "The OO-2's" open questions;
- ooe-6502 main `49b9e8d`: the device protocol's base (`components/devices/include/dp_card.h`), video and sound on it
  (`dp_video.h`, `dp_sound.h`), the timebase, and kit `oo2/0.11`;
- oodos main `a6db636`: D10 in `hw/future/oodos2.md`, and S12b and S12c, which added groups `$10` and `$11`;
- oocc main `c583b3f6`: `BRIEF.md`'s stage CF.

## The goal

The OO-AP is the OO-2's math card: a microcoded floating-point array processor, module 5, on the device protocol.
It is built three times from one microcode source: first a model in this emulator, then an FPGA card, then a discrete
bit-slice card. This plan covers the model, the microcode and its tools, and the shared test vectors. The FPGA and the
discrete card are later. They are named here only where the plan's choices bind them.

Two programs want the card. GW-BASIC wants it for its singles. oocc's stage CF wants it for C's `float`. The owner:
"it would be weird if the only thing that used the OOAP was GW-Basic".

## 1. What exists

### The documents

- **`ooap-design.md`** (706 lines): the card's design. It covers the datapath, the microword, the control store map,
  the formats, the job operations, the game work, the implementation path and the parts list.
- **`ooap-emulator-spec.md`** (480 lines): the model's spec. It gives the register map, the formats, the scalar
  commands, the jobs, the microcode engine, the toolchain, the tests, the milestones, and section 13's decisions.
- **`hw/design.md`, "The OO-AP"** (lines 3829-3972): batch 5's host interface. This is current, and it is the
  reference for the host side.

Both expansion documents were ported from oo-1 v1.0.1 on 2026-12-02. Batch 5 added notes marked **OO-2 (batch 5)**
at the top of each part it changed. The text under those notes is still the OO-1's. It reads as current unless the
reader stops at each note. The datapath, the microcode, the formats and the job operations carry over unchanged, as
batch 5 says.

### The OO-1-era text still to rewrite

**`ooap-emulator-spec.md`**

| Section | What is the OO-1's |
|---|---|
| Header (lines 15-26) | The revision notes: the OO-1's new bus, 8.18 MHz, `$E40000`, channel 4 under OODOS 1.0, links into oo-1's roadmap. |
| 0, Read this first | "The OO-1's new bus", slot or expansion bus. The reading list: oodos 1.0's AGENTS.md (rules before 1.0), `emulator/` paths, `video_card.h` and `sound_card3.h` as models, `test_sound.cpp`, `test_video_rev2.cpp`, clock-8mhz.md, the 98-pin draft. It should point at `dp_card.h`, `dp_sound.h`, `dp_video.h`, the timebase, `test_dp_base.cpp` and the test API. |
| 1, Scope | In-scope item 1: VDATA, the memory range, the job ring, DMA on VDATA. Item 4: `tools/ooap/` in the emulator's repository. Out of scope: the 6502 `ooap` library and the 1.x BDOS group; "the OO-2 linear map". |
| 2, Machine wiring | Rewritten by batch 5, but the options have no machine-file syntax (`engine=`, `hz=`, the image). |
| 3, Timing model | All of it: CPU cycles, `NATIVE_HZ` at 7.16 and 8.18 MHz, `APPLE_HZ`, `clock_hz()`, the fixed-point accumulator, "HEAD with a job pending". The OO-2 has the master tick and clock domains (section 6 below). |
| 4, Registers | Current. It doesn't say what CONTROL reads after a reset (RUN's value). |
| 5, Formats | Current. The GW-BASIC paths are oodos 1.x's `oodos/gwbasic/`, which should be said. |
| 6, Scalar commands | FTOA and ATOF "at VADDR": on the OO-2 they use TEXT (`$40-$5F`). "Before OODOS 1.0 it may change ... AGENTS.md": the OO-2's rule is the protocol's, additions only once frozen. |
| 7, Jobs | The 16-byte descriptor, the queue (HEAD, TAIL, DONE_TAG, FAIL_TAG, stop on error), and HOSTIN/HOSTOUT are kept "as the record". The OO-2's JOB is only a note. The cycle table's "descriptor decode" row. |
| 8, Microcode engine | Current, apart from the 1-bit BANK (see question 5). |
| 9, Toolchain | `tools/ooap/` in the OO-1 emulator. The `.MC` "Bank (0 resident, 1 overlay)". Loading "through the same UCODE/MAPIDX/MAPDATA path", and `--ooap-ucode`. |
| 10, Debugger | `ap` shows HEAD and TAIL. `--ooap-trace FILE` is the OO-1 CLI's flag. The trace format is documented "in `emulator/docs/`". |
| 11, Tests | `test_ooap_regs` ("OAP"); `test_ooap_vmem` (VDATA, windows, `$E40000`, the aperture at `$E00000`, the cartridge); `test_ooap_jobs` (the ring, the stop flag, FAIL_TAG); `test_ooap_dma` (HOSTIN/HOSTOUT); `test_ooap_timing` ("native and Apple II clocks"). |
| 12, Milestones | The OO-1's cut: `ooapmem` at `$E40000`, the ring, HOSTIN/HOSTOUT, DMA revision 3. |
| 13, Decisions | The OO-1's: "OAP", `$C280`, `$E40000`, the option ROM, `AP.MC` from `A:`, the expansion bus, "the software after 1.0". |

**`ooap-design.md`**

| Section | What is the OO-1's |
|---|---|
| Header (lines 16-22) | The OO-1 bus revisions, BR0-BR2, `$E40000`, the window contract. |
| Overview | "For the OO-1 (6502) and OO-2", "a device in the OO-1 emulator", and "One host interface for both machines; the OO-2 gets faster transfers, not a different card". Batch 5 made that untrue. |
| System architecture | The diagram's host box (register window, VDATA port, job ring). "A vector job, start to finish" (the ring, HEAD, DONE_TAG, TAIL). |
| Microcode and sequencer | "The host loads microcode at boot". Bank 0 "loaded from `AP.MC` at boot". "36 KB through the UCODE port, half a million CPU cycles on the OO-1". `ap_load_overlay`. The SEQ row lists a loose instruction set, where the spec has the Am2910's sixteen. |
| Vector memory and job descriptors | The slot map (the job ring in slots 0-127, text buffers in 128-255). The descriptor, the queue protocol, and the `$F0`/`$F1` row. |
| Host interface | Everything below the batch 5 note: the `$C280` window, "OAP", the 5-byte MBF40 example, the OO-1/OO-2 table's OO-1 column, and the electrical notes (8.18 MHz, A0-A6, the memory range). |
| Backplane attachment | Everything below the batch 5 note: the memory map at `$E40000`, /WAIT for the range, the option ROM, the expansion bus chassis. |
| Host software | The ca65 library for both CPUs, "CP/M programs reach the card through BDOS", the OO-1 BDOS table, `A:AP.MC` at cold boot, `APTEST.COM`, `APBENCH.COM`, `APMON.COM`, the transfer framework's endpoint. Its users are the OO-1's (OO-Amp, the OO-1 GW-BASIC). |
| Game workloads | "The OO-1 needs the OO-AP". |
| Implementation path | "[3 FPGA card] on the OO-1 bus". The gate "runs APTEST and APBENCH on a real OO-1". Phase 1 "a bus device in the OO-1 emulator". Phase 5, the OO-2 port, is now the only port. |
| Parts list | The host interface row (a 22V10 decoding "the memory range"). Nothing in the list runs the protocol's front end (question 12). |
| Open questions | The OO-1's list. The OO-2's answers are only a note above it. |

`hw/design.md`'s "The OO-AP" is current. It has the slips listed under the corrections below.

### What the protocol base already gives

`DpCard` (`dp_card.h`, 0.3.0), which video and sound already run on, gives the OO-AP most of its host side for free:

- the 4 KB block, the ID byte at `+$7F`, and the class's own 128 bytes (`own_peek`, `own_read`, `own_write`);
- the protocol's registers, the command and event rings, the doorbell, one REPLY a command in order, QUIET, FENCE
  and LOST;
- one transfer at a time through DP_DATA, by the CPU or a DMA grant, in bytes or WIDE words, with /DREQ. That is
  MEM_WRITE and MEM_READ, so the OO-1's HOSTIN and HOSTOUT need no code of their own;
- handles chosen by the host, with MEM_ALLOC, MEM_FREE, MEM_INFO, MEM_COPY, MEM_FILL, CHECKSUM and FREEALL;
- `open_transfer_into()`, a transfer into the class's own memory outside card memory. Video's APPLE_CHARS uses it,
  and UCLOAD's image can too;
- `class_transfer_result()`, so a class can check what came (UCLOAD's CRC) and fail it with `E_DATA`;
- `Outcome::Wait`, with `class_advance()` and `class_next_event()`, so a JOB can take card time and reply at its end;
- DP_ISR and DP_IEN, with OWN for the class's own line (the scalar unit's IRQ);
- the firmware's two slots, FW_BEGIN and FW_COMMIT, the trial boot and FELLBACK, RESET, FWRESTART and READY;
- SELFTEST's class bits (`class_selftest()`);
- the diagnostics' fault hooks;
- the test API's protocol-card calls (`host_command()`, `host_events()`, `handle_read()`, `handle_write()`).

Around the base:

- DMA revision 4 with WIDE (`dma_controller.h`);
- the master tick and its rational clock domains (`components/timebase`);
- the machine registry (`builtin_devices.cpp`, where `dpvideo` and `dpsound` are registered);
- the 65816 debugger (`components/debug`);
- the ROM diagnostics in tests (`test/host/oo2_diag.h`).

The ROM already knows the card. `cards.s` names ID `$51` "OO-AP". Diagnostics stage 11 runs the protocol's checks P1-P6
on DP_CLASS 4, and skips "the class's own tests" as not yet written.

**What the base lacks, for the OO-AP:**

- **The allocation unit is fixed at 256 bytes** (`DpCard::UNIT`). The protocol says the unit is the card's, and
  design.md says the OO-AP's is one 8-byte slot. The base needs a per-class unit (an `Identity` field). Video and sound
  keep 256, and their suites guard that.
- **The firmware's bytes aren't kept.** Sound's firmware is C++, so the base keeps only each slot's version. The
  OO-AP's firmware is its resident microcode, which is data. A firmware update must change what the card runs, so
  the base needs a hook that gives the class the booted slot's image.
- **Time on a class command:** `Outcome::Wait` exists, but no class has yet held the ring for a long computation.
  The OO-AP's JOB is the first. Video's VSYNC is the nearest use.

## 2. Who builds what, by repository

| Repository | Builds | When |
|---|---|---|
| **oo-2** | The spec's rewrite and its corrections (AP1). The microcode source, the microassembler, the golden model, the constant ROM generator, the vector generator and the shared vectors (AP2, AP6, AP8). The trace format's document. The machine file's `ooap` line and a kit that carries it (AP4). Later, the FPGA RTL and the discrete boards. | AP1 first; the tools beside the model |
| **ooe-6502** | The model, `ooap`, on the protocol's base (AP3, AP5, AP7, AP9). The base's two additions. The vendored outputs from oo-2. The suites. The debugger's commands. The test API's additions, if any. The kit vendored as built. | After AP1 |
| **oodos** | The GW-BASIC oracle: the OO-1 GW-BASIC's own routines run over the vectors' operands, with the results committed to oo-2 (AP2). Later, a device group for the card (`$15`, the next free, as an addition after 2.0's freeze), and GW-BASIC's floats on the card when GW-BASIC is ported to 2.x. | The oracle with AP2. The group after AP7 (jobs) |
| **oocc** | Stage CF, by its own agent: the card's path in the C library. | After AP4 for `+ - * /`; after AP5 for `math.h` |

### Where the microassembler and the shared vectors live

- **(a) oo-2, in a folder of their own, `hw/ooap/`.** It would hold `ucode/` (the microcode source), `tools/`
  (`microword.py`, `uasm.py`, `golden.py`, `crom.py`, `vecgen.py`, `make_ooap.py`), `vectors/`, and `trace.md`.
  Later it would also hold `rtl/` and the boards, as `hw/video/` holds the video card's FPGA and KiCad files.
- **(b) ooe-6502, in `tools/ooap/`,** as the spec first said. But the emulator is one of three builds. The FPGA and
  the discrete card would then take their microcode and vectors from the emulator's repository.
- **(c) A repository of its own (`ooap`).** It is clean, but there is nothing yet to fill it beyond tools and data.

PROPOSED: **(a), oo-2's `hw/ooap/`.**

- The microcode is the card's firmware: it is hardware's, as the ROM is.
- The RTL and the boards will live in oo-2, beside the video card's.
- The folder depends on nothing outside itself (Python 3, the standard library). If the RTL grows it, it can be lifted
  out to (c) with its history.
- oo-2's AGENTS.md says nothing there builds from a sibling. So the GW-BASIC oracle's results come into oo-2 as
  committed data, with the oodos commit that made them, and not as a build step.

**How the outputs reach the model:**

- oo-2's `make_ooap.py` writes a folder, `ooap/<version>/` in ooe-6502, with a MANIFEST of sums and the oo-2 commit,
  as `make_kit.py` writes `oo2/<version>/`. It holds:
  - `microword.h`, generated from `microword.py`;
  - `crom.bin`, the constant ROM;
  - `ap.mc`, the resident microcode, once it exists (AP8 on);
  - `vectors/`, the small shared set.
- `tools/check_kit.py`, or a sibling of it, holds the files to their sums.
- The model compiles the constant ROM and the microcode in. Those are its built-in firmware, in slot A, as sound's is
  its C++. So a kit's `ooap` line needs no image, and a kit changes only when the line does.
- **Big random sweeps** (millions of operands) don't go in git. They go to S3 as a fetched set, as the other large
  test data does. A suite that needs them exits 77 (skipped) when they are absent, as the spec says.

## 3. The milestones

Each milestone is one branch in the named repository. Its own suites run while it is built, with one gate at its end.
The spec's milestones 1-6 are re-cut for the protocol:

| Spec's | Here |
|---|---|
| 1, card shell | AP3, with the first arithmetic, so the first branch already does something |
| 2, HLE arithmetic | AP2 (the golden model), AP3 (`+ - * /`), AP5 (the rest of the scalar set) |
| 3, jobs and DMA | AP7: JOB, with MEM_WRITE and MEM_READ, which the base already gives |
| 4, microcode engine | AP6 (the assembler) and AP9 (the engine) |
| 5, bank 0 microcode | AP8 (the source, in oo-2) and AP10 (each routine under `check`) |
| 6, `WOLF.MC` | AP11, which the owner starts |

The names are AP1, AP2 and so on, so they don't collide with the Mac app's M6-M8, the scheduler's P1-P7, oocc's C*,
or the emulator's past M1-M5.

### AP1: the spec for the OO-2 (oo-2, `docs/ooap-spec`)

- The OO-1-era text listed in section 1 is rewritten for the protocol. The OO-1's parts are kept only as short "the
  OO-1's design" notes.
- The corrections below are made.
- The owner's answers to this plan's questions are recorded in section 13.
- **Tested by:** nothing runs. It is a content change. The kit is untouched.

### AP2: the golden model and the first vectors (oo-2, `feat/ooap-golden`; with an oodos branch, `test/ooap-oracle`)

- **oo-2 `hw/ooap/tools/`:**
  - `golden.py`: exact arithmetic with `fractions.Fraction`; formats 0-7; FLD, FST, FMOV, FNEG, FABS, FADD, FSUB,
    FMUL, FDIV, FCMP, FSQRT, FINT and FTRUNC; both rounding modes and SINGLE; the error flags; FXMUL, FXDIV and
    FXRECIP to the C definitions;
  - `vecgen.py`: edge cases and seeded random operands, with the record format documented in `vectors/README.md`;
  - `make_ooap.py`;
  - `microword.py`'s field table, without encodings yet, so the header exists from the start;
  - their unit tests (`python3 -m unittest`).
- **oodos:** `oodos/gwbasic/test/run6502.cpp` gains a mode that reads an operand file and writes GW-BASIC's own
  results (FADD, FSUB, FMUL, FDIV, the MBF32 and MBF64 loads and stores, FIX and INT). The results are copied into
  oo-2's `vectors/gwbasic/`, with that oodos commit named.
- **Tested by:** the tools' unit tests, and the golden model against the GW-BASIC results, bit for bit, in MBF mode
  with SINGLE. A difference is a finding in the golden model's MBF rule, and is fixed there.

### AP3: the card on the base, and `+ - * /` (ooe-6502, `feat/ooap-scalar`)

- **The base:** a per-class allocation unit. Video and sound keep 256; their suites guard it.
- **`components/devices/include/ooap.h`, `ooap.cpp`:** class `Ooap : DpCard`:
  - its identity: ID `$51`, DP_CLASS 4, DP_DEVICE `$0051`, DP_MEMSIZE 4, an 8-byte unit, and DP_FEATURES byte 0 with
    FWUPDATE, READ, WIDE and SELFTEST;
  - its own registers at `$00-$7F`, by the spec's section 4 and design.md;
  - STATUS and BUSY on the master tick (section 6);
  - IRQ through OWN;
  - CONTROL's strobes;
  - UPC and UBRK as plain registers (the HLE has no microaddress; they read 0 and hold what is written);
  - JOB and UCLOAD replying `E_UNKNOWN` until AP7, with their feature bits clear.
- **The HLE's first set:** FLD, FST, FMOV, FNEG, FABS, FADD, FSUB, FMUL, FDIV, FCMP, FSQRT, FINT and FTRUNC, in
  every format. FXMUL, FXDIV and FXRECIP, which are integer and small. The HLE uses integer arithmetic only, never the host's floating point or
  libm, so native and WASM agree.
- **The machine registry:** the keyword `ooap`, with the options `engine=hle` (the only one until AP9) and
  `hz=25000000`.
- **Vendored:** `ooap/0.1/` from AP2.
- **Tests:**
  - `test_ooap_regs`: the ID, `$FF` where reserved, CONTROL, BUSY in the CMD write's own cycle, ERRCODE, the IRQ by
    OWN and IACK, and RESET keeping card memory;
  - `test_ooap_scalar`: the vendored vectors, both modes and SINGLE, every flag;
  - `test_ooap_gwbasic`: oodos's results, bit for bit;
  - `test_ooap_fixed`: the C definitions, on random and edge operands;
  - `test_ooap_timing`: BUSY's span in master ticks at 25 MHz and 6 MHz, and two runs alike;
  - the ROM's diagnostics, stage 11, P1-P6 passing on a test machine with the line (`oo2_diag.h`).
- **Labels:** `emu dp ooap`, with `oo2` where a suite boots the kit.

### AP4: the kit with the card (oo-2, `feat/kit-ooap`; then ooe-6502, `feat/oo2-kit-0.12`)

- **oo-2:** `machine/oo-2.machine`'s `ooap` line uncommented, as
  `ooap 5000-5FFF space=io name=ooap irq drq engine=hle hz=25000000`, and `make_kit.py` run.
- **ooe-6502:** `oo2/0.12/` vendored as built. The Mac app and the website stay on their kits until their own
  re-vendor units.
- **Tested by:**
  - `tools/check_kit.py`;
  - the kit's ROM suites, where the card list gains "OO-AP" and diagnostics stage 11 runs P1-P6 on it;
  - OODOS 2.x's suites on the kit, which see a tenth card. A test that counts the cards is fixed to the new count
    once, or better, stops counting;
  - `test_ooap_monitor`: a Rig types section 9's lines at the monitor and reads the result off the screen.
- **The owner sees the card here** (section 9).

### AP5: the rest of the scalar set (oo-2, `feat/ooap-trans`; ooe-6502, `feat/ooap-trans`)

- **oo-2:**
  - `crom.py`: the CORDIC tables, the gains, π, ln 2, the seeds and the powers of ten;
  - `golden.py`'s reference for FSIN, FCOS, FTAN, FATAN, FATAN2, FEXP and FLN. It runs the
    card's own algorithm (range reduction, then CORDIC on the constant ROM) in integers, and also computes the
    correctly rounded value from an exact series, to measure the error;
  - FTOA and ATOF in GW-BASIC's formatting;
  - the oodos oracle extended to FTOA and ATOF (STR$ and VAL's routines, `p1/fout.s`, `p1/fin.s`).
- **ooe-6502:** the HLE for the same set, FTOA and ATOF through TEXT, and `ooap/0.2/`.
- **Tested by:** `test_ooap_scalar`, with the error bounds of section 5; `test_ooap_gwbasic` for FTOA and ATOF.

### AP6: the microassembler (oo-2, `feat/ooap-uasm`), beside AP3-AP5

- `microword.py`'s encodings.
- `uasm.py`: labels, macros, BANK, the pipeline-delay check, and the listing.
- The `.MC` format, with the bank byte as question 5 decides.
- The kernel's skeleton in `ucode/`: reset, the idle loop and MAP.
- `trace.md`: the trace line's format, which the RTL's testbench will diff against.
- **Tested by:** the assembler's unit tests: each field encoded, each macro expanded, the delay check refusing a
  same-word read, and the listing's addresses.

### AP7: jobs (ooe-6502, `feat/ooap-jobs`; oo-2, the job vectors)

- **ooe-6502:** JOB (`$20`, LEN 24), with every operation `$01-$7F`:
  - handles and offsets resolved, and each operand's run checked before the start (`E_RANGE`, nothing written);
  - strides, packed mode, ACC and COMPLEX;
  - the REPLY at the job's end on the master tick;
  - the class errors `$40-$45`;
  - DP_FEATURES byte 2's JOBS bit set.
- MEM_WRITE and MEM_READ are the base's, tested here on channel 4, WIDE.
- **oo-2:** `golden.py`'s jobs, done element by element in the card's order, so they are exact too. The NumPy check
  is a sanity check within a stated bound, not the oracle.
- **Tested by:**
  - `test_ooap_jobs`: each operation against the golden model; strides; packed with an odd start; ACC; `E_RANGE`;
    BADJOB; one REPLY each, in order; a scalar command during a job (question 6);
  - `test_ooap_dma`: MEM_WRITE and MEM_READ through the real DMA controller revision 4, in single, demand and block
    modes, bytes and WIDE, an odd head and tail, on channel 4 and on another channel.

### AP8 onward in oo-2: bank 0's microcode (`feat/ooap-ucode-*`)

Bank 0 is written routine by routine, in the control store map's order: kernel, primitives, scalar float, fixed
point, transcendentals, vector loops, FFT and text, debug. Each routine is one branch, or a few that go together.
Each ends with a new `ooap/<version>/` carrying `ap.mc`.

### AP9: the microcode engine (ooe-6502, `feat/ooap-engine`)

- The 13 slices, the Am2910 sequencer and its bank stack, the mapping RAM, the aligner, the LZC, the multiplier, the
  constant ROM, the crossbar and the address generators.
- The engines `microcode` and `check`.
- The built-in firmware's image is `ap.mc`. An FW_COMMIT of a new image changes what the card runs (the base's hook).
- UCLOAD by `open_transfer_into()`, its CRC checked, and the OVERLAYS bit set.
- The trace by `trace.md`, as a Session option and a test API call, not a CLI flag.
- The debugger's `ap`, `apr`, `apm`, `apu` and `aps`.
- **Tested by:**
  - `test_ooap_2901`: every source, function and destination against hand-worked results. These are written from our
    own description of the slice, not from a datasheet's tables;
  - `test_ooap_2910`: all sixteen instructions, pass and fail, the stack full and empty, the counter, BANK;
  - `test_ooap_ucode`: the kernel skeleton running, a `.MC` that fails its CRC refused, and two runs giving one trace.

### AP10: bank 0 under `check` (ooe-6502, a branch for each AP8 branch)

- Each routine runs the vector suites under `check`: the microcode against the HLE.
- When a routine passes, its HLE cycle count is replaced by the measured count, by question 3's rule.
- When all routines pass, the owner chooses the default engine (question 7).

### AP11: the first overlay, `WOLF.MC` (the owner starts it)

As the spec's milestone 6: RAYCAST and SPRITEPROJ, the HLE first, then the microcode. The spec says to ask first.

### Later, not this plan's

- **oodos group `$15`:** open, close, scalar calls, JOB, MEM_ transfers on channel 4, UCLOAD. Under D10's rules,
  probably exclusive. A plan of its own after AP7.
- **oocc CF's card path:** the library's helpers on the scalar registers, in IEEE format 1, nearest-even and SINGLE.
- **The FPGA RTL and card,** then the discrete card, each gated as the design's implementation path says, on the
  shared vectors and `trace.md`.

## 4. The microcode and its tooling

- **The format:** the spec's 72-bit microword (section 8) and the `.MC` file (section 9). `microword.py` is the one
  source of the field encodings. It emits `microword.h` for the model, and later the RTL's package.
- **The assembler:** Python 3, the standard library only. It has symbolic fields, labels, macros (align, normalize,
  round), BANK, the one-cycle pipeline check, and a listing from address to source line.
- **The words are frozen** when AP8's first routine works. After that, any change to the microword goes in the
  design's change log, since the RTL depends on it (question 8).
- **How the emulator loads it:**
  - The resident bank (bank 0, the mapping RAM's scalar and job entries, the constant ROM) is the protocol's
    firmware. It is built into the model from `ooap/<version>/ap.mc` as slot A's image.
  - FW_BEGIN and FW_COMMIT take an `OOFW` image whose payload is a `.MC` with bank 0. When the slot boots, the model
    fills its control store, mapping RAM and constant ROM from that payload. A bad image falls back, as the protocol
    says.
  - DP_FWVER is the image's version. VER's low nibble is the `.MC` header's microcode revision. Under the HLE, VER's
    low nibble is the HLE's revision (1), and STATUS's UCODE is set: the HLE stands in for the resident set.
  - An overlay is UCLOAD: a `.MC` with bank 1, into the control store's bank 1 and the mapping RAM's entries
    `$180-$1BF`, its CRC checked (`E_DATA`). Under the HLE an overlay is taken. Its operations reply NOUCODE until
    the HLE has them, as RAYCAST will in AP11.
- **The shared vectors:**
  - one binary record format (operation, mode bits, format, operands, expected result, flags, and the cycle count
    where it is fixed), documented in `vectors/README.md`;
  - read by the C++ suites now, the Verilator testbench later, and `APTEST` on real cards;
  - a small committed set: every edge case and a few thousand seeded random operands an operation, both modes and
    SINGLE, about 2 MB at most;
  - the big sweeps fetched from S3;
  - the GW-BASIC results in a set of their own, with their oodos commit.

## 5. Number formats and correctness

- **The formats:**
  - MBF32 and MBF64 are GW-BASIC's single and double. MBF40 is the 6502 BASICs'. IEEE binary32 is load and store
    only, format 1. Inside, a value is a sign, a 12-bit exponent and a 40-bit mantissa (32 significant bits, then
    guard, round and sticky).
  - An MBF64 load rounds to 32 bits and sets INEXACT. A store pads with zeros.
  - IEEE in: infinity becomes ±max with OPERR, NaN becomes 0 with OPERR, and a denormal becomes 0.
  - IEEE out: overflow saturates to ±FLT_MAX with OVF, and underflow flushes to 0 with UNF. This is not IEEE, and
    oocc's brief already says so.
- **Rounding:**
  - MBF mode is GW-BASIC's own rule, written down from its routines.
  - Nearest-even uses guard, round and sticky.
  - SINGLE rounds every result once, to 24 bits. Rounding to 32 bits and then to 24 would double-round.
- **The oracles:**
  1. The golden model: exact rationals, rounded by each rule.
  2. GW-BASIC's own routines, run by oodos's `run6502`, for MBF mode with SINGLE: loads, stores, `+ - * /`, FIX,
     INT, STR$ and VAL.
  3. For fixed point, the C definitions in the spec (Chocolate Doom's `m_fixed.c` behaviour).
  4. For jobs, the golden model in the card's element order; NumPy as a sanity check only.

**What "done" means for each operation:**

| Operation | Done when |
|---|---|
| FLD, FST, FMOV, FNEG, FABS, FINT, FTRUNC, VCONV | Bit-exact against the golden model for every format pair, every vector, with the right flags. |
| FADD, FSUB, FMUL, FDIV, FCMP | Bit-exact against the golden model in both modes, with and without SINGLE. In MBF mode with SINGLE, bit-exact against GW-BASIC's routines too. These are correctly rounded results, since the datapath keeps guard, round and sticky. |
| FSQRT | Bit-exact against the golden model, so correctly rounded. OPERR on a negative. |
| FXMUL, FXDIV, FXRECIP | Bit-exact against the C definitions, the clamp's boundary on both sides. |
| FSIN, FCOS, FTAN | Bit-exact against the golden model's run of the card's algorithm. Then, against the true value: within 1 ulp at 32 bits for \|x\| ≤ 2^20, and within 1 ulp at 24 bits under SINGLE (question 10). Beyond 2^20, a defined result (the reduction's), and its error recorded, not bounded. FTAN near its poles: a relative error within 2 ulps, and OVF where the result can't be held. |
| FATAN, FATAN2 | The same exactness, within 1 ulp everywhere. FATAN2's magnitude within 1 ulp. FATAN2(0, 0) is 0 with OPERR. |
| FEXP, FLN | The same exactness, within 1 ulp over the whole range. FEXP overflows to max with OVF and underflows to 0 with UNF. FLN of 0 or less gives OPERR. |
| FTOA, ATOF | Byte for byte against GW-BASIC's STR$ and VAL for singles in MBF mode with SINGLE. In the other modes, ATOF is correctly rounded and FTOA prints the shortest digits that read back the same. |
| Vector jobs | Bit-exact against the golden model in element order. Reductions (VSUM, VDOT, MATMUL) are exact in the card's order. FFTPASS is exact against the golden model's butterflies; NumPy's result within a stated relative bound. |

The error distribution of each transcendental is written into the vectors' README at each microcode change. It is
recorded, never asserted, beyond the bounds above.

## 6. Timing

- **The spec's counts** (section 7's table) are the HLE's until the microcode is measured:
  - FADD 16 microcycles, FMUL 30, FDIV 45, FSQRT 80;
  - the transcendentals 500-600;
  - FTOA and ATOF 1,200;
  - a job's start 20, and per element 2 for each memory access plus the operation's count.
- **On the master tick:**
  - The card's clock is a rational clock domain (`ClockDomain::rational`) at `hz=`: 25,000,000 for the FPGA build,
    6,000,000 for the discrete. The master tick is 20 × OSC (286.36 MHz), so neither is a whole number of ticks. A
    rational domain keeps them exact with no drift, and identical natively and in WASM.
  - The spec's CPU-cycle accumulator, `NATIVE_HZ` and `APPLE_HZ` go: the domains replace them.
  - A CMD write at tick t sets BUSY at once. BUSY clears at `time_of(cycles_at(t) + count)`. The card is scheduled
    (`next_event()`), so DONE and the OWN interrupt come at exactly that tick.
  - A JOB is taken when the base runs it. It holds the ring by `Outcome::Wait` until its last element's tick, then
    replies.
  - The protocol's transfers take bus time only. The base models no front-end time, and the card's is left out until
    the RTL gives it, as the spec says.
- **Apple IIe mode:** the card is idle and out of sight, as every protocol card. The domain is the card's own, so
  the CPU's clock doesn't change its speed.
- **The microcode engine** runs one microword a microcycle, exactly. Its counts are the reference for the RTL's
  cycle-exact gate.
- **Data-dependent counts.** Normalize and align take 4-5 microcycles on average, but vary with the operands. So the
  microcode's counts vary too. How the HLE keeps step is question 3.

## 7. Questions for the owner

Questions 1-4 are section 13's own. Question 5 is one batch 5 left open. Questions 6-12 are new, found while writing
this plan.

### 1. The default rounding mode (section 13)

- **(a) MBF** (CONTROL bit 4 = 0): GW-BASIC's routines, bit for bit.
- **(b) Nearest-even** (bit 4 = 1): IEEE's rule, for numeric work and C.

PROPOSED: **(a) MBF, as CONTROL's value after reset, which is `$02` (RUN, the rest 0).**

- Every client sets the mode it wants at its start: oocc's library nearest-even with SINGLE, GW-BASIC MBF with
  SINGLE. So the default matters only to a program that sets nothing, such as the monitor demo.
- All-zero CONTROL bits, with RUN the one exception, is the simplest rule for the RTL.
- The spec also never says what RUN reads after a reset. This answer says it: 1. A card halted at reset would look
  dead.

### 2. GW-BASIC's doubles in full (section 13)

- **(a) Not in v1.** An MBF64 load rounds to 32 bits with INEXACT, and GW-BASIC keeps its software doubles.
  DP_FEATURES' DOUBLE stays 0.
- **(b) Multi-pass microcode on the 40-bit datapath.** Doubles as two-word arithmetic, about 4× the microcycles for
  a multiply. No hardware change; it could come later as an addition behind DOUBLE.
- **(c) 16 mantissa slices** (a 64-bit datapath). The aligner grows to 8 bytes, the multiplier needs 64 partial
  products, the discrete build gains 6 slices, and the microword's datapath fields change.

PROPOSED: **(a) now, with (b) kept possible.**

- GW-BASIC on the OO-2 is a 2.x addition after the freeze, and oocc makes `double` 32 bits at first. Nothing needs
  doubles yet.
- (c) is a different card, and would reopen the microword after the RTL has started.
- (b) needs no hardware. Its only cost now is not using the scratch registers R8-R15 so tightly that a double
  routine couldn't fit.

### 3. How the HLE's cycle counts keep step with the microcode's

The spec's `check` engine compares results, flags and microcycle counts. With data-dependent counts, that makes the
HLE a cost model of every branch in the microcode.

- **(a) Exact:** the HLE computes each operation's data-dependent count. Every change to the microcode changes the
  HLE.
- **(b) Constant-time microcode:** each routine pads to its worst case, so a count is fixed per operation. This is
  simple, but not how a period card worked, and slower.
- **(c) The microcode is the timing reference.** `check` compares results and flags bit for bit. The HLE's count is a
  table per operation (the measured worst case, AP10), and `check` holds the microcode to within that bound. The
  cycle-exact gate is between the microcode engine and the RTL, which is the gate the design names.

PROPOSED: **(c).** The HLE stays a fast stand-in that can't drift in results. The FPGA and the discrete card match
the microcode engine, trace for trace. That gate is unchanged, and it is the one that matters.

### 4. Microword changes (section 13: "any change after milestone 5 starts")

PROPOSED: **frozen when AP8's first routine (the kernel) runs under `check`.** After that, a change goes to the owner
with why, and into the design's change log. Before that, changes are free, each named in its branch. Bits 2-0 are
kept reserved for the growth (question 5).

### 5. UCLOAD's bank 1-3 against a control store of 8K (left open by batch 5)

design.md's UCLOAD takes an overlay bank 1-3. The control store is 8K words, two banks, with a 1-bit BANK in the
microword, the bank stack and the mapping RAM. A bank 2 or 3 has nowhere to go.

- **(a) Keep 8K.** UCLOAD's bank must be 1; 2 and 3 are `E_PARAM` until a card has them. The argument stays a byte,
  so a later card grows it as an addition.
- **(b) 16K words, a 2-bit BANK** (one of the reserved bits 2-0), a 2-bit bank stack, and 14-bit mapping entries.
  This gives up to three overlays at once. But overlays' operations share the mapping RAM's `$80-$BF`, so two loaded
  overlays would collide there anyway.

PROPOSED: **(a).** One overlay at a time is the design's own rule ("one loaded at a time"). design.md's "1-3" is
corrected to "1 (2-3 reserved)".

### 6. A scalar command while a job runs (new)

design.md says the scalar unit "never queues behind a job". But one sequencer runs both, and the scalar routines and
the jobs share the scratch registers R8-R15. A long job (a 65,535-element VSIN is about 1.3 s at 25 MHz) would hold
off a scalar command for its whole run.

- **(a) The job's element loop tests "host command pending"** (COND `A`) between elements, and calls the scalar
  routine, which then returns to the job. The scratch registers are split: R8-R11 for scalar routines, R12-R15 for job
  loops. The HLE does the same between elements.
- **(b) A scalar command waits for the job to end,** with BUSY set meanwhile. This is simple, but it breaks the
  design's promise.
- **(c) A job yields after every N elements,** not every element.

PROPOSED: **(a).** It keeps the promise at the cost of one condition test per element (one microcycle). The split
of the scratch registers is a rule the assembler can check.

### 7. The default engine after AP10 (new)

The spec says to make `microcode` the default when all routines pass. A 72-bit microword driving 13 slice models at
25 million microcycles a second may not keep real time in WASM.

- **(a) `microcode`,** as the spec says.
- **(b) `hle` in the apps and the website, `microcode` and `check` in the suites, for the trace and the debugger.**

PROPOSED: **decide at AP10 on a measurement**, which goes to the owner once, plainly. Lean to (b) if the engine can't
keep real time in the browser. Under question 3's rule, results and flags are identical, and only the counts within a
routine's bound differ.

### 8. When an exception ends a job (new)

design.md: "An error ends that job and replies with its status". So one underflow in a 1,000-element job stops it,
and only part of the results are written. Underflow is routine in numeric work.

- **(a) As written:** any of OVF, UNF, DZ or OPERR ends the job.
- **(b) The job runs to its end.** Results saturate or flush as a scalar's would. The REPLY's status is the first
  exception's class error, with +0-1 the elements done (all of them) and +2-3 the first exception's element. BADJOB,
  NOUCODE and `E_RANGE` still refuse before the start.
- **(c) A FLAGS bit chooses (a) or (b).**

PROPOSED: **(b).** It is what a vector unit is for, and it gives the same results as a loop of scalar commands. The
REPLY grows by two bytes, which is allowed before anything freezes the class.

### 9. The rounding mode and SINGLE in a job (new)

CONTROL is the scalar unit's register. The spec doesn't say whether a job obeys it.

PROPOSED: **a job takes CONTROL's ROUND and SINGLE as they are when it starts, and keeps them to its end.** A change
of CONTROL during a job applies to the next one. Under D10 one program owns the card, so this has no cross-program
case.

### 10. Transcendentals: accurate, or GW-BASIC's (new)

GW-BASIC's SIN, COS, TAN, ATN, EXP and LOG are polynomials, less accurate than the card's CORDIC. With the card, a
GW-BASIC program would print different last digits from its software.

- **(a) CORDIC, within 1 ulp** (section 5): the spec's choice. GW-BASIC's results change, for the better, and the
  difference is documented.
- **(b) GW-BASIC's polynomials in microcode,** bit for bit, in MBF mode.
- **(c) Both:** CORDIC in bank 0, and GW-BASIC's polynomials as an overlay or under MBF mode.

PROPOSED: **(a)**, with the 2^20 bound for sin, cos and tan as section 5 gives it. `+ - * /`, the conversions and
STR$/VAL stay bit for bit with GW-BASIC, which is what a program's arithmetic depends on. (c) stays possible as an
overlay if a program is ever found to depend on the old digits.

### 11. JOB's packed half and the strides' unit (new: a gap in design.md)

The OO-1's SRC_A had bit 15 as the half when packed. design.md's AOFF, BOFF and DOFF don't say, and its strides
are "in slots". The emulator spec says "in elements". In packed mode a slot is two elements, so a dense packed array
needs stride ½ in slots.

PROPOSED: **bit 15 of an offset is the half when packed (a handle has at most 32,768 slots, so bits 0-14 suffice),
and strides count elements.** A packed stride of 1 is dense, and an unpacked element is a slot, so nothing else
changes.

### 12. Who runs the protocol's front end on a real card (new, hardware, later)

The OO-1's card was registers and a job ring that the microcode read. The OO-2's has rings of records, an allocator
of handles, DP_DATA transfers, two firmware slots in flash and a trial boot. The parts list has nothing that does
that.

- **(a) The FPGA's logic, or a soft core in it.** In the discrete build, a small microcontroller on the control
  board, as the sound card has its 6510.
- **(b) The microcode,** with the 2910 serving the rings between jobs. This is period-correct, but it costs control
  store and a lot of microcode.

PROPOSED: **(a), recorded now and designed with the FPGA.** The model is unaffected: the base models no front-end
time. A line goes in the parts list so the discrete build's count isn't read as complete.

### Also from section 13, for completeness

- **"OAP" and `$51`:** answered by batch 5: `$51` kept, "OAP" dropped.
- **Anything touching OODOS, the BIOS or OOLIB:** none in this plan. The ROM already names the card and probes it.
  The OODOS group is a later plan of its own.
- **The design's other open questions** (the FPGA part, a C++ microassembler for the browser, the discrete shifter,
  the Am2910's sourcing, the video card's draw commands, the first game target, the name) aren't needed before AP11
  or the RTL. On the C++ assembler, PROPOSED: no. Python only, since the browser has no microcode editor to serve.

### The corrections oo-2 needs (AP1)

1. **`ooap-emulator-spec.md`, all sections in section 1's table:** rewritten for the protocol.
2. **design.md, "Jobs: the JOB command":** the packed half and the strides' unit (question 11). The REPLY's +2-3
   (question 8). "Rounding and SINGLE from CONTROL at the start" (question 9).
3. **design.md, "Microcode":** UCLOAD's bank "1 (2-3 reserved)" (question 5).
4. **design.md, "Its own registers":** CONTROL reads `$02` after a reset (question 1).
5. **design.md, "Vector memory as handles":** "the card's allocation unit is one slot" stands. The emulator's base
   gains a per-class unit to match (AP3, no spec change).
6. **design.md:** the class's SELFTEST bits, which are unwritten. PROPOSED: bit 0 vector memory, bit 1 the control
   store's and mapping RAM's CRC, bit 2 the slices (the debug block's ALU test), bit 3 the constant ROM's CRC. These
   are what the diagnostics' "class's own tests" would check.
7. **`ooap-design.md`, the Microcode section's SEQ row:** the Am2910's sixteen instructions, as the spec has them.
8. **`ooap-design.md`, the parts list:** a row for the front end (question 12).
9. **`ooap-design.md`, the third-party text:** the "Reference: Mick & Brick" line names a book, and that is fine. No
   text from it, or from AMD's datasheets, goes into the spec, the tools or the tests. The slice and sequencer models
   are written from our own description.
10. **design.md, "The OO-2's" open questions, item 6:** it points at the spec's section 13. That section, rewritten,
    holds the answers to this plan's questions.

## 8. Risks

- **The microcode engine's speed.** 25 million microwords a second through 13 slice models may not keep real time,
  in WASM above all. Mitigation: the HLE is the apps' engine if needed (question 7). The engine is measured in AP9,
  with its figures in the perf ledger, compared and never asserted.
- **The HLE and the microcode drifting.** Mitigation: `check` on every vector suite at every microcode branch.
  Results and flags must be bit for bit; counts by question 3's rule.
- **Vendoring across three repositories.** oo-2 makes the outputs, ooe-6502 vendors them, and oodos makes the
  GW-BASIC results. A stale copy would test the wrong thing. Mitigation: one MANIFEST with sums and the source
  commit, checked by a tool; one version in DP_FWVER and VER; the GW-BASIC set names its oodos commit.
- **The GW-BASIC oracle is the OO-1's.** The OO-2's GW-BASIC is a later 2.x port. If that port changes the math
  routines, the bit-for-bit promise moves with it. Mitigation: the oracle is a tool mode that can be rerun against
  the port when it exists.
- **Transcendental accuracy.** "Within 1 ulp" over a full range needs careful range reduction (a long π for large
  sin arguments). Mitigation: the 2^20 bound (question 10), and the error recorded at each change.
- **The spec read as current where it isn't.** The OO-1 text sits under batch 5's notes. An agent building from it
  would build VDATA or a job ring. Mitigation: AP1 comes first, and the model's milestones cite design.md's section,
  not the spec's OO-1 parts.
- **The base's changes reaching video and sound.** The per-class unit and the firmware-image hook touch `DpCard`.
  Mitigation: `test_dp_base`, `test_dpvideo` and `test_dpsound` run on each of those branches. The default keeps
  their behaviour.
- **A tenth card in the kit.** ROM and OODOS suites that list or count cards see the OO-AP. Mitigation: those
  suites are fixed once in AP4, or stop counting. The Mac app and the website keep their kits until they re-vendor.
- **Scratch registers and the scalar-during-job rule** (question 6). A routine that breaks the split would corrupt a
  job only when a scalar command comes mid-job. Mitigation: the assembler checks the split, and `test_ooap_jobs` has
  that case.
- **Scope pulled toward games.** `WOLF.MC` is the fun part. Mitigation: AP11 waits for the owner's word, as the spec
  says.
- **Third-party text.** The 2901 and 2910 behaviour is well documented by AMD. Mitigation: the models and their
  tests are written from our own description and hand-worked cases; no datasheet tables are copied.
- **Discrete parts.** Am2901, IDT39C01 and Am2910 are new-old stock. This is a risk for the discrete phase, not this
  plan.

## 9. What the owner sees first

**AP3, then AP4: scalar add, multiply and divide, from the ROM's monitor.**

- After AP3, on a test machine. After AP4, in the kit, in any app that loads it. The owner opens kit `oo2/0.12`,
  types Break to reach the monitor's `*`, and drives the card by hand at `F85000`. Only the address and the bytes are typed; the words after them are notes:

  ```
  F85006: 06              FMT = 6, MBF32 (GW-BASIC's single)
  F85008: 00 00 20 82     OPBUF = 2.5
  F85005: 10              REGSEL: R1
  F85004: 01              FLD: R1 = 2.5
  F85008: 00 00 40 81     OPBUF = 1.5
  F85004: 0A              FMUL: R1 = R1 x 1.5
  F85005: 01              REGSEL: source R1
  F85004: 02              FST: OPBUF = R1
  F85008.F8500B           00 00 70 82  = 3.75
  ```

  FADD and FDIV are the same with `08` and `0B`, and a divide by 0 sets ERRCODE's DZ (`F85007`).
- The diagnostics (`T` at the monitor) show stage 11 passing the protocol's checks on the card. Before AP4 they
  skip it as not there.
- The same exchange is AP4's `test_ooap_monitor`. So what the owner types is what the suite proves.
- Nothing past the first set (`+ - * /`, compare, square root, the conversions and fixed point) is promised at this
  point. The transcendentals, FTOA and ATOF come with AP5, and jobs with AP7.

## Deferred

These are additions after this plan, not built by it:

- the OODOS device group (`$15`) and its plan;
- GW-BASIC's floats on the card, with GW-BASIC's 2.x port;
- oocc CF's card path (its own agent);
- OO-Amp's FFT on the card;
- `DOOM.MC` and the video card's draw commands;
- the FPGA RTL and card, and the discrete card;
- doubles in full (question 2, (b) or (c)).

## The owner's answers

None yet.
