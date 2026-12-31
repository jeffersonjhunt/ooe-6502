#pragma once

/**
 * @file ooe_c.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief A C API over a Session (session.h): what the web page's bindings expose, for a host that isn't C++.
 * @version 0.15.0
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The Mac app (apps/mac) calls the emulator through this and nothing else: Swift imports C, and a C surface
 * keeps the app out of the core's C++ (its classes, its layout variants, its exceptions). It is the web page's
 * `Machine` (apps/web/bindings.cpp) call for call, under the same names in snake case, so the two front ends
 * drive one core the same way; where the page's call hands back a view into the module's memory, this one
 * hands back a pointer good until the next call of that kind on the same machine, or copies into the
 * caller's buffer.
 *
 *   ooe_machine *m = ooe_new();
 *   if (!ooe_open(m, "oo1/1.0/backplane.machine", NULL, NULL)) puts(ooe_error(m));
 *   ooe_run(m, ooe_native_hz(m) / 60);  size_t n;  const char *text = ooe_take_output(m, &n);
 *   ooe_free(m);
 *
 * ooe_open() first: on a machine that isn't open every call does nothing and returns 0, false, NULL or -1
 * (as its "none" says). One machine is one thread's: nothing here locks. Bytes are bytes (a serial line's
 * text is Latin-1, as the page's strings are); strings in are NUL-terminated UTF-8 paths and names.
 *
 * The version (OOE_C_VERSION_*, ooe_version()) is reported, never checked: the app shows the one it was
 * built with and the library's, and a call that isn't there is a build error, not a refusal at run time.
 *
 * Nothing here changes the core: every call is a Session's, or a card's that Session hands out.
 *
 * 0.2.0 added the debugger's two the page does in TypeScript or not at all: ooe_disassemble() and
 * ooe_symbol_at() (the Mac's debugger window). Additions only: every 0.1 call is as it was.
 *
 * 0.3.0 added the OO-2's gamepads (the USB card's revision 2), at the end of the joysticks' group:
 * ooe_has_pads(), ooe_set_pad(), ooe_unplug_pad() and ooe_pad(). Additions only: every 0.2 call is as it was.
 *
 * 0.4.0 added the 65816's side, for the OO-2 in the Mac app: ooe_cpu(), ooe_regs816(), ooe_peek_long(),
 * ooe_disassemble_long(), ooe_symbol_at_long() and ooe_resolve_long(), at the end of the CPU's group. Additions
 * only: every 0.3 call is as it was.
 *
 * 0.5.0 added the rest of the OO-2's window: ooe_lights816() (the panel's 37 lamps: A20-A23 and TOPRAM after the 32),
 * ooe_usb_leds() (the USB keyboard's lights, Caps Lock among them) and ooe_trace_long() (the trace's rows with the
 * CPU address's bank). Each has an answer on the OO-1 too. Additions only: every 0.4 call is as it was.
 *
 * 0.6.0 added ooe_speeds(), at the end of the clock's group: the speeds the machine's file offers (its `speeds`
 * line, else 1.02 MHz, Native and Max), which the Mac app's Speed menu is built from (the owner, 2026-12-07).
 * Additions only: every 0.5 call is as it was.
 *
 * 0.7.0 added ooe_usb_mouse_mode(), at the end of the USB card's group: the mouse's mode and limits from the card
 * itself, wherever the machine has it (the OO-1's at $C580, the OO-2's at $F8B000), for a host that scales its
 * pointer to them. ooe_peek_io() reaches only the OO-1's I/O space ($000-$FFF). Additions only: every 0.6 call is
 * as it was.
 *
 * 0.8.0 added ooe_video_width() and ooe_video_height(), at the end of the video card's group: the frame's size,
 * which is the OO-2 card's screen mode's (640 x 480 by default, 800 x 600 when a program chooses it; oo-2 issue 17).
 * OOE_VIDEO_WIDTH and OOE_VIDEO_HEIGHT stay, the default and the OO-1's only size. Additions only: every 0.7 call is
 * as it was, and a host that reads the size each frame shows either.
 *
 * 0.9.0 added ooe_set_ooap() and ooe_ooap(), at the end of the machine's group: the OO-AP switch (ooap's plan, APE6;
 * the owner, 2026-12-06: the card is optional, fitted only when switched on, off by default). Set before ooe_open(),
 * the only calls that do something on a machine that isn't open. Additions only: every 0.8 call is as it was.
 *
 * 0.10.0 added ooe_usb_caps_lock(), at the end of the USB card's group: the card's own Caps Lock, for a host that
 * types the characters its keyboard makes (its own Caps Lock included) and never sends the Caps Lock key: a letter
 * goes with Shift when the host made a capital and the card's Caps Lock is off, or a small letter and it is on
 * (ooe-6502 issue 73). Additions only: every 0.9 call is as it was.
 *
 * 0.11.0 added ooe_send_break(), at the end of the serial line's group: a break on the terminal's line, after the bytes
 * sent before it (a terminal's Send Break; the serial card's COM1 receives it with its break bit, OODOS 2.14's Break
 * on COM1, oodos issue 174; ooe-6502 issue 64). Additions only: every 0.10 call is as it was.
 *
 * 0.12.0 added ooe_set_cpu1() and ooe_cpu1(), at the end of the machine's group: the dual-816 card's CPU 1 switch, set
 * before ooe_open() as the OO-AP's is (oo-2's D4; off by default, Q3; ooe-6502 issue 113); and ooe_regs816_cpu(), at
 * the end of the 65816's group: either CPU's registers. Additions only: every 0.11 call is as it was, and means CPU 0.
 *
 * 0.13.0 added, at the end of the 65816's group, ooe_cpu1_socket(), ooe_cpu1_fitted(), ooe_cpu1_started(),
 * ooe_cpu_state(), ooe_cycles_cpu() and ooe_step_cpu(): CPU 1 in a debugger (ooe-6502 issue 114); and OOE_TRACE_CPU1, a trace row's flag
 * for a cycle of CPU 1's. ooe_set_cpu1() now also sets the switch for the open machine's next ooe_power_cycle(), as a
 * setting does (0.12.0's wasn't yet in a release). Additions only otherwise: every 0.12 call is as it was.
 *
 * 0.14.0 added, at the end of the 65816's group, the emulator's own fetch breakpoints (a Debugger816's, as the emu
 * app's debugger has them; ooe-6502 issue 127): ooe_add_breakpoint(), ooe_remove_breakpoint(),
 * ooe_clear_breakpoints() and ooe_breakpoint_hit(), for either CPU. On the OO-2's north bridge revision 6 the Console
 * card's own compare never sees a fetch from the CPU card's RAM or flash unless MONSEL names that CPU, as on the real
 * card; these do, and halt the card as its compare would. Additions only: every 0.13 call is as it was.
 *
 * 0.15.0 added ooe_set_muldiv() and ooe_muldiv(), at the end of the machine's group: the OO-2's north bridge revision
 * 7's multiplier and divider switch (ooe-6502 issue 165; on by default), a setting as ooe_set_cpu1() is. Additions
 * only: every 0.14 call is as it was.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OOE_C_VERSION_MAJOR 0
#define OOE_C_VERSION_MINOR 15
#define OOE_C_VERSION_PATCH 0

/** The video card's frame by default (and the OO-1's always): 640 x 480 pixels, R G B A bytes each, row by row.
 *  ooe_video_width() and ooe_video_height() (0.8.0) give the frame's size now. */
#define OOE_VIDEO_WIDTH 640
#define OOE_VIDEO_HEIGHT 480
/** ooe_lights(): A0-A19, D0-D7, then SYNC, RWB, VPB, RDY. */
#define OOE_LIGHTS 32
/** ooe_lights816() (0.5.0): the 32, then A20-A23, then TOPRAM. */
#define OOE_LIGHTS_816 37
/** ooe_rtc(): 0-6 SEC-YEAR as the bridge last read them, 7 RTCCTL, 8 RTCREG, 9 RTCDATA, 10 a SET pending,
 *  then from 16 the DS3231's registers $00-$12. */
#define OOE_RTC_BYTES 35
/** ooe_timebase(): TBCTL, MS0-MS3, MSSL-MSSH. */
#define OOE_TIMEBASE_BYTES 7
/** ooe_random(): RNGST, RNGCNT. */
#define OOE_RANDOM_BYTES 2
/** ooe_sound_sids(): both SIDs' 25 registers as last written, A's first. */
#define OOE_SID_REGS 50

/** ooe_run()'s why. */
enum
{
    OOE_STOP_BUDGET = 0,  /**< ran the whole budget */
    OOE_STOP_HALTED = 1,  /**< the Console card holds the CPU */
    OOE_STOP_STOPPED = 2, /**< STP: only START, a reset or a power cycle gets out */
};

/** ooe_press()'s keys: the Console card's momentary switches (START is ooe_start()). */
enum
{
    OOE_KEY_LOAD = 1,
    OOE_KEY_EXAM = 2,
    OOE_KEY_DEP = 4,
    OOE_KEY_CONT = 8,
};

/** ooe_usb_leds()'s bits (0.5.0): the keyboard's lights. */
enum
{
    OOE_USB_LED_NUM = 1u << 0,
    OOE_USB_LED_CAPS = 1u << 1,
    OOE_USB_LED_SCROLL = 1u << 2,
};

/** ooe_apple_switches()'s bits; the annunciators AN0-AN3 are bits 20-23. */
enum
{
    OOE_APPLE_TEXT = 1u << 0,
    OOE_APPLE_MIXED = 1u << 1,
    OOE_APPLE_PAGE2 = 1u << 2,
    OOE_APPLE_HIRES = 1u << 3,
    OOE_APPLE_COL80 = 1u << 4,
    OOE_APPLE_STORE80 = 1u << 5,
    OOE_APPLE_ALTCHAR = 1u << 6,
    OOE_APPLE_DHIRES = 1u << 7,
    OOE_APPLE_RAMRD = 1u << 8,
    OOE_APPLE_RAMWRT = 1u << 9,
    OOE_APPLE_ALTZP = 1u << 10,
    OOE_APPLE_INTCXROM = 1u << 11,
    OOE_APPLE_SLOTC3ROM = 1u << 12,
    OOE_APPLE_INTC8ROM = 1u << 13,
    OOE_APPLE_LC_BANK2 = 1u << 14,
    OOE_APPLE_LC_READ = 1u << 15,
    OOE_APPLE_LC_WRITE = 1u << 16,
    OOE_APPLE_IOUDIS = 1u << 17,
    OOE_APPLE_AN_SHIFT = 20,
};

/** One machine: a Session and the buffers its calls hand back. */
typedef struct ooe_machine ooe_machine;

typedef struct ooe_registers
{
    uint16_t pc;
    uint8_t a, x, y, s, p;
} ooe_registers;

/** A 65816's registers (since 0.4.0): `pc` is A0-A23, the program bank (PBR) in bits 16-23. */
typedef struct ooe_registers816
{
    uint32_t pc;
    uint16_t c, x, y, s, d; /**< C: A in the low byte, B in the high */
    uint8_t dbr, pbr, p;
    bool e; /**< emulation mode */
} ooe_registers816;

/** One bus cycle of the trace ring. flags: 1 a write, 2 SYNC, 4 VPB; OOE_TRACE_CPU1 (0.13.0) a cycle of CPU 1's. */
#define OOE_TRACE_CPU1 0x40
typedef struct ooe_trace_row
{
    uint64_t cycle;
    uint32_t physical; /**< A0-A23 */
    uint16_t cpu;      /**< the CPU's address */
    uint8_t data;
    uint8_t module;
    uint8_t flags;
} ooe_trace_row;

/** ooe_trace_long()'s row (0.5.0): ooe_trace_row's, and the CPU address's bank. */
typedef struct ooe_trace_row_long
{
    uint64_t cycle;
    uint32_t physical; /**< A0-A23 */
    uint16_t cpu;      /**< the CPU's address, A0-A15 */
    uint8_t bank;      /**< A16-A23 of the CPU's address: a 65816's bank byte (bank:cpu); 0 on a 6502 */
    uint8_t data;
    uint8_t module;
    uint8_t flags;
} ooe_trace_row_long;

/** The sound card's 6510 (has false without the card). */
typedef struct ooe_sound_cpu
{
    bool has;
    uint16_t pc;
    uint8_t a, x, y, s, p;
    uint8_t state; /**< 0 running, 2 jammed */
    uint64_t cycles;
    uint8_t ddr, port;
    uint16_t timer, latch; /**< CIA 1's timer A */
    bool timer_on;
    uint8_t frame, frame_en; /**< $DE03 FRAME; $DE04 FRAMEEN as bits 0-1 */
    uint16_t raster;
} ooe_sound_cpu;

/** The card's firmware as a debugger sees it (has false without the card). */
typedef struct ooe_sound_device
{
    bool has;
    uint8_t tune, music, stream0, stream1;
    uint32_t store_free, store;
    bool boot, beep;
    /** A letter each of the SIDs' six voices then the ES5503's sixteen: '.' free, 'E' an effect's, 'M' music's;
     *  good until the next ooe_sound_device(). */
    const char *voices;
    uint32_t notes, image;
} ooe_sound_device;

/** A `.sid` tune on the card (has false for none). The strings are good until the next ooe_sid_info(). */
typedef struct ooe_sid_info
{
    bool has;
    const char *name, *author, *released;
    const char *warnings; /**< one a line */
    unsigned songs, song;
    bool rsid, ntsc, mos8580;
} ooe_sid_info;

/* --- the machine ------------------------------------------------------------------------------------- */

/** "MAJOR.MINOR.PATCH": the library's, which may differ from the header's OOE_C_VERSION_*. */
const char *ooe_version(void);

/** A machine with nothing open; NULL only if memory ran out. */
ooe_machine *ooe_new(void);
void ooe_free(ooe_machine *m);

/**
 * Build `machine` (a machine file) and reset it. `rom` replaces its first rom line's image and `symbols` is an
 * ld65 label file; NULL or "" for either keeps the file's own (images are found beside the machine file). The
 * random number chip reads the host's random device. A machine already open is closed first.
 * @return false, with ooe_error()
 */
bool ooe_open(ooe_machine *m, const char *machine, const char *rom, const char *symbols);
bool ooe_is_open(const ooe_machine *m);
/** Why the last call that can fail failed; "" if it didn't. Good until the next call that can fail. */
const char *ooe_error(const ooe_machine *m);

/** Run up to `budget` CPU cycles (at most one instruction over). @return OOE_STOP_* */
int ooe_run(ooe_machine *m, uint64_t budget);
/** The cycles the last ooe_run() ran. */
uint64_t ooe_last_cycles(const ooe_machine *m);
/**
 * Power off and on: a cold start. The system flash keeps what it holds (Session::power_cycle()): the OO-1's ROM A's
 * blocks 0-5, the OO-2's whole flash; ooe_open() starts it from the files again. @return false, with ooe_error()
 */
bool ooe_power_cycle(ooe_machine *m);
/**
 * The OO-AP switch (0.9.0): on, the next ooe_open() fits a machine file's `ooap` line, the OO-2's optional math card
 * at module 5; off, the default, its module is empty. A machine already open keeps the switch it was opened with,
 * through ooe_power_cycle() too, until the next ooe_open(). ooe_ooap() says how the switch is set now.
 */
void ooe_set_ooap(ooe_machine *m, bool on);
bool ooe_ooap(const ooe_machine *m);
/**
 * The dual-816 card's CPU 1 switch (0.12.0): on, the next ooe_open() fits a machine file's second `cpu` line (`cpu
 * w65c816s name=cpu1`, behind `northbridge oo2 rev=6`), and the two CPUs run; off, the default, the socket is empty,
 * which software can't tell from a card without CPU 1. A machine already open keeps what it was built with until its
 * next ooe_power_cycle() (or a new cartridge, ooe_set_cartridge()), which takes the switch as it is then: a setting,
 * taking effect at the next power on (0.13.0; 0.12.0's kept the open's through power cycles). ooe_cpu1() says how the
 * switch is set now.
 */
void ooe_set_cpu1(ooe_machine *m, bool on);
bool ooe_cpu1(const ooe_machine *m);
/**
 * The multiplier and divider switch (0.15.0): on, the default, a machine file's `northbridge oo2 rev=7` is the north
 * bridge revision 7, ID $D7, with its multiply and divide unit; off, the same line is revision 6 exactly (ID $D6, the
 * unit's block reading $FF). Set before ooe_open(), or for the open machine's next ooe_power_cycle() (or a new
 * cartridge), as ooe_set_cpu1() is. ooe_muldiv() says how the switch is set now.
 */
void ooe_set_muldiv(ooe_machine *m, bool on);
bool ooe_muldiv(const ooe_machine *m);

/* --- the Console card (the front panel) -------------------------------------------------------------- */

bool ooe_has_card(const ooe_machine *m);
void ooe_set_switches(ooe_machine *m, uint32_t swr);
void ooe_set_panel(ooe_machine *m, bool halt, bool bus_cycle);
void ooe_set_lock(ooe_machine *m, bool locked);
/** The momentary keys, OOE_KEY_* bits. */
void ooe_press(ooe_machine *m, unsigned keys);
/** START: a hard reset through the north bridge (the page's Reset). */
void ooe_start(ooe_machine *m);
/** The card's SPI header. */
uint8_t ooe_card_read(const ooe_machine *m, uint8_t offset);
void ooe_card_write(ooe_machine *m, uint8_t offset, uint8_t data);

/** The panel's lamps into out[OOE_LIGHTS], each 0-1. @return OOE_LIGHTS, or 0 */
size_t ooe_lights(ooe_machine *m, float *out);
void ooe_set_lights(ooe_machine *m, bool on);
/**
 * The panel's lamps into out[OOE_LIGHTS_816], each 0-1 (0.5.0): ooe_lights()'s 32, then A20-A23, then TOPRAM (the
 * share of cycles with /TOPRAM low; halted, the latched cycle's). The Console card's revision 2 (the OO-2's) has the
 * last five; on revision 1 (the OO-1's) they are 0. Like ooe_lights(), a call takes the duty since the last of
 * either. @return OOE_LIGHTS_816, or 0
 */
size_t ooe_lights816(ooe_machine *m, float *out);

/* --- the serial line --------------------------------------------------------------------------------- */

void ooe_send(ooe_machine *m, const char *bytes, size_t length);
/** What the machine wrote since the last call (*length its bytes; not NUL-terminated past them, but a NUL
 *  follows). Good until the next ooe_take_output(). */
const char *ooe_take_output(ooe_machine *m, size_t *length);
/** A break on the line (a terminal's Send Break), after what ooe_send() queued before it: the serial card's UART
 *  receives a 0 byte with LSR's break bit; a line that can't show one drops it. Since 0.11.0. */
void ooe_send_break(ooe_machine *m);

/* --- the CPU and the bus ----------------------------------------------------------------------------- */

ooe_registers ooe_regs(const ooe_machine *m);
uint64_t ooe_cycles(const ooe_machine *m);
bool ooe_halted(const ooe_machine *m);
bool ooe_stopped(const ooe_machine *m);
bool ooe_irq(ooe_machine *m);
/** Reads with no bus cycle. */
uint8_t ooe_peek(const ooe_machine *m, uint16_t addr);
uint8_t ooe_peek_physical(const ooe_machine *m, uint32_t addr);
uint32_t ooe_physical(const ooe_machine *m, uint16_t addr);
/** I/O space ($000-$FFF, the cards' registers), with no bus cycle in either mode. */
uint8_t ooe_peek_io(const ooe_machine *m, uint16_t offset);
/** @return a label's or hex text's address, or -1 */
int32_t ooe_resolve(const ooe_machine *m, const char *text);

/**
 * The instruction at the CPU address `addr` as ca65 source (disasm.h: "lda ($12),y", a branch's target, an operand
 * at a label's address as the label), read with no bus cycle, into text[size], NUL-terminated and cut to fit.
 * The machine's 6502 (nmos6502 or w65c02s). Since 0.2.0.
 * @return the instruction's length in bytes (1-3); 0 for none (not open, a 65816 machine, or no text buffer)
 */
unsigned ooe_disassemble(const ooe_machine *m, uint16_t addr, char *text, size_t size);
/** The label at a CPU address (the symbols ooe_open() was given), or NULL. Good until the machine is opened
 *  again or freed. Since 0.2.0. */
const char *ooe_symbol_at(const ooe_machine *m, uint16_t addr);

void ooe_set_trace(ooe_machine *m, bool on, uint32_t depth);
/** The trace ring's newest rows, oldest first, into out[max]. @return the rows */
size_t ooe_trace(const ooe_machine *m, ooe_trace_row *out, size_t max);
/** The same rows with the CPU address's bank (0.5.0): on a 65816 the bank byte of each cycle's address (a fetch's
 *  is PBR), so bank:cpu is the address the CPU put out; on a 6502, 0. @return the rows */
size_t ooe_trace_long(const ooe_machine *m, ooe_trace_row_long *out, size_t max);

/* The 65816's (the OO-2's), since 0.4.0. */

/** The machine's CPU, its file's `cpu` line: "nmos6502", "w65c02s" or "w65c816s"; "" when not open. */
const char *ooe_cpu(const ooe_machine *m);
/** A 65816's registers; on a 6502 machine (or none) a set at the 65816's defaults. */
ooe_registers816 ooe_regs816(const ooe_machine *m);
/** CPU `cpu`'s registers (0.12.0): 0 ooe_regs816()'s; 1 the dual-816 card's CPU 1's, a set at the defaults when it
 *  isn't fitted. */
ooe_registers816 ooe_regs816_cpu(const ooe_machine *m, unsigned cpu);
/** (0.13.0) The machine file has the dual-816 card's CPU 1 line (fitted or not), it is fitted (the switch on at the
 *  machine's build), and CPU 1 is out of reset (RUN1). False without a machine. */
bool ooe_cpu1_socket(const ooe_machine *m);
bool ooe_cpu1_fitted(const ooe_machine *m);
bool ooe_cpu1_started(const ooe_machine *m);
/** ooe_cpu_state()'s: CPU `cpu` runs, waits in WAI, is stopped (STP), or is held in reset (CPU 1 not started, or not
 *  fitted). */
enum
{
    OOE_CPU_RUNNING = 0,
    OOE_CPU_WAITING = 1,
    OOE_CPU_STOPPED = 2,
    OOE_CPU_HELD = 3,
};
int ooe_cpu_state(const ooe_machine *m, unsigned cpu);
/** (0.13.0) CPU `cpu`'s own cycle count: 0 ooe_cycles()'s; 1 CPU 1's, 0 when it isn't fitted. */
uint64_t ooe_cycles_cpu(const ooe_machine *m, unsigned cpu);
/** (0.13.0) A debugger's step of CPU `cpu` (0 or 1): with the Console card halted, CONT's one instruction at a time
 *  until that CPU has made one, the other running what the two CPUs' rule gives it meanwhile; a CPU that can't run,
 *  or a machine with one CPU, gets one instruction of whichever runs next. ooe_last_cycles() is CPU 0's cycles.
 *  @return OOE_STOP_* */
int ooe_step_cpu(ooe_machine *m, unsigned cpu);
/** A 24-bit address as the CPU would read it now (the north bridge's map, the OO-2's boot shadow too), with no
 *  bus cycle. On a 6502 machine, bits 16-23 aren't decoded. */
uint8_t ooe_peek_long(const ooe_machine *m, uint32_t addr);
/**
 * The 65816 instruction at A0-A23 `addr` as ca65 source (disasm65816.h), an immediate operand one byte or two as
 * `m8` and `x8` say (the CPU's own widths for the instruction at the PC), a long operand or a target in the
 * program bank as its 24-bit label, into text[size], NUL-terminated and cut to fit; no bus cycle.
 * @return the instruction's length in bytes (1-4); 0 for none (not open, a 6502 machine, or no text buffer)
 */
unsigned ooe_disassemble_long(const ooe_machine *m, uint32_t addr, bool m8, bool x8, char *text, size_t size);
/** The label at a 24-bit address, or NULL. Good until the machine is opened again or freed. */
const char *ooe_symbol_at_long(const ooe_machine *m, uint32_t addr);
/** A 24-bit address from "FF1234", "$FF1234", "FF:1234" or a label. @return it, or -1 */
int32_t ooe_resolve_long(const ooe_machine *m, const char *text);
/** (0.14.0) The emulator's own fetch breakpoint at A0-A23 `addr` (PBR and PC), asked before each instruction of
 *  either CPU (CPU 1's too while it is fitted): one that matches halts the Console card there, as its own
 *  compare does (STATUS's hit, LADDR and LSTAT the fetch's, the physical address the bridge routes it to), and CONT
 *  runs on past it. Kept through power cycles. @return false on a 6502 machine, one with no Console card, or none */
bool ooe_add_breakpoint(ooe_machine *m, uint32_t addr);
/** (0.14.0) @return whether one was armed at `addr` */
bool ooe_remove_breakpoint(ooe_machine *m, uint32_t addr);
/** (0.14.0) All of them off. */
void ooe_clear_breakpoints(ooe_machine *m);
/** (0.14.0) Halted at one of these breakpoints, the card holding the CPUs since: its PBR:PC in *addr (may be NULL).
 *  @return the CPU that fetched there (0 or 1), or -1 if not */
int ooe_breakpoint_hit(const ooe_machine *m, uint32_t *addr);

/* --- the clock --------------------------------------------------------------------------------------- */

/** The rate the caller runs the CPU at, in Hz (0 for flat out), so the cards keep real time at any speed. */
void ooe_set_clock(ooe_machine *m, uint32_t hz);
/** The machine's own CPU rate (its file's `clock cpu`): native mode's clock. */
uint32_t ooe_native_hz(const ooe_machine *m);
/** The clock the machine's mode fixes (Apple II mode), or 0. */
uint32_t ooe_fixed_hz(const ooe_machine *m);

/** An ooe_speeds() entry that is the machine's own clock (ooe_native_hz()), and one that is flat out
 *  (ooe_set_clock(m, 0)); any other entry is a clock in Hz (0.6.0). */
#define OOE_SPEED_NATIVE 0xFFFFFFFFu
#define OOE_SPEED_MAX 0u
/**
 * The speeds to offer for this machine, in its order (0.6.0): its file's `speeds` line (machine.h), else the
 * default, 1,020,484 Hz (1.02 MHz), OOE_SPEED_NATIVE and OOE_SPEED_MAX. Native is always among them. Copies at
 * most `max` entries into `out` (which may be NULL when `max` is 0).
 * @return how many the machine has (more than `max` means the list was cut), or 0 if none is open
 */
size_t ooe_speeds(const ooe_machine *m, uint32_t *out, size_t max);

/* --- the video card ---------------------------------------------------------------------------------- */

/** A video card is fitted: the OO-1's, or the OO-2's (dpvideo), whose frames these serve alike. The card memory
 *  calls (ooe_vram_*) are the OO-1's card's. */
bool ooe_has_video(const ooe_machine *m);
/** Frames the card has finished: a new one is ready when this moves. */
uint64_t ooe_video_frames(const ooe_machine *m);
/** The last finished frame, ooe_video_width() x ooe_video_height() x 4 bytes (R G B A); NULL without a card.
 *  The card's own buffer: good until the next ooe_run(). */
const uint8_t *ooe_video_frame(const ooe_machine *m);
uint32_t ooe_vram_size(const ooe_machine *m);
/** The card's memory by a 24-bit card address, with no bus cycle ($FF past what is fitted). */
uint8_t ooe_vram_peek(const ooe_machine *m, uint32_t addr);
void ooe_vram_poke(ooe_machine *m, uint32_t addr, uint8_t data);
/** The last finished frame's width and height in pixels (0.8.0): OOE_VIDEO_WIDTH x OOE_VIDEO_HEIGHT, 640 x 480,
 *  but for the OO-2's card in another screen mode (800 x 600). They change with the frame, at a vertical blank:
 *  read them with ooe_video_frame(), each time. 0 without a card. */
unsigned ooe_video_width(const ooe_machine *m);
unsigned ooe_video_height(const ooe_machine *m);

/* --- the USB card ------------------------------------------------------------------------------------ */

bool ooe_has_usb(const ooe_machine *m);
/** A key by its HID usage, queued at the keyboard's 8 ms polling pace. */
void ooe_usb_key(ooe_machine *m, uint8_t usage, bool down);
/** Key changes still waiting (a paste typing). */
uint32_t ooe_usb_queued(const ooe_machine *m);
void ooe_usb_drop_keys(ooe_machine *m);
/** The host's pointer at a point: in absolute mode the position, in the card's MAXX/MAXY; in relative mode the
    move from the last point (the first after power-on, a reset or a change of mode gives none). */
void ooe_usb_mouse_to(ooe_machine *m, int32_t x, int32_t y);
void ooe_usb_mouse_move(ooe_machine *m, int32_t dx, int32_t dy);
/** The buttons as the host has them now (bits 0-4), passed as they change: a mousedown, a mouseup. A press and its
    release sent with no machine time between are both seen: the card makes a change once the machine has read the
    last (MBTN) and 1 ms has passed, holding the rest in order, a few at most (UsbCard::mouse_buttons()). */
void ooe_usb_mouse_buttons(ooe_machine *m, uint8_t buttons);
void ooe_usb_mouse_wheel(ooe_machine *m, int32_t steps);
/**
 * The keyboard's lights as they show (0.5.0), OOE_USB_LED_* bits, or -1 without the USB card. Its LEDS register as
 * the program wrote it; with the firmware's own Caps Lock (the OO-2's USB card, firmware 1.1), Caps Lock's light is
 * the card's Caps Lock (on from power-up; a Caps Lock key turns it over). On the OO-1's card the lights are the
 * program's alone: 0 until it writes LEDS, whatever Caps Lock does. With firmware 1.2 (kit oo2/0.14) the card
 * keeps no Caps Lock: Caps Lock's light is LEDS's bit 1 as the program wrote it.
 */
int ooe_usb_leds(const ooe_machine *m);
/**
 * The mouse as the program has set the USB card (0.7.0), read from the card with no bus cycle, on any machine:
 * `absolute` is MCTRL bit 0 (the program keeps a position and draws its own pointer), `max_x` and `max_y` are MAXX
 * and MAXY (absolute mode's limits; 639 and 479 from power-up). A host scales its points to them in absolute mode
 * (ooe_usb_mouse_to()). Any pointer may be NULL. @return false without the USB card (absolute false, the limits 0)
 */
bool ooe_usb_mouse_mode(const ooe_machine *m, bool *absolute, uint16_t *max_x, uint16_t *max_y);
/**
 * The USB card's own Caps Lock (0.10.0): true while it is on. The OO-1's card and the OO-2's before firmware 1.2 keep
 * one, on from power-up and turned over only by the Caps Lock key (or, with firmware 1.1, LOCKS); firmware 1.2 keeps
 * none, so false. A letter the card cooks comes out a capital when Shift differs from it. False without the USB card.
 */
bool ooe_usb_caps_lock(const ooe_machine *m);

/* --- the serial card's joysticks --------------------------------------------------------------------- */

bool ooe_has_joysticks(const ooe_machine *m);
/** Stick n (0 or 1): bit 0 up, 1 down, 2 left, 3 right, 4 fire; held through power cycles. */
void ooe_set_joystick(ooe_machine *m, unsigned n, uint8_t bits);
uint8_t ooe_joystick(const ooe_machine *m, unsigned n);
/** 0.3.0: the USB card has gamepads (its revision 2, the OO-2's). */
bool ooe_has_pads(const ooe_machine *m);
/** Gamepad n (0-3), plugged in by that number if it isn't: bit 0 up, 1 down, 2 left, 3 right, 4 A, 5 B, 6 X,
 *  7 Y, 8 L, 9 R, 10 Select, 11 Start; held through power cycles. */
void ooe_set_pad(ooe_machine *m, unsigned n, uint16_t bits);
/** Gamepad n unplugged. */
void ooe_unplug_pad(ooe_machine *m, unsigned n);
/** Gamepad n's buttons as the card has them (0: none, or not plugged in). */
uint16_t ooe_pad(const ooe_machine *m, unsigned n);

/* --- the SD card's slot ------------------------------------------------------------------------------ */

bool ooe_has_sd(const ooe_machine *m);
/** A card image (whole 512-byte sectors), copied and held in memory; the old card goes first.
 *  @return false, with ooe_error() */
bool ooe_insert_sd(ooe_machine *m, const uint8_t *bytes, size_t length, const char *name);
void ooe_eject_sd(ooe_machine *m);
/** -1 an empty slot, else bit 0 written to since it went in or was last saved, bit 1 write-protected. */
int ooe_sd_info(const ooe_machine *m);
uint64_t ooe_sd_sectors(const ooe_machine *m);
/** A copy of the image (*length its bytes), which counts as saved; NULL for none. Good until the next
 *  ooe_sd_save(). */
const uint8_t *ooe_sd_save(ooe_machine *m, size_t *length);
void ooe_set_sd_write_protect(ooe_machine *m, bool on);
/** -1 without the card, else its STATUS register. */
int ooe_sd_status(const ooe_machine *m);
/** The commands the card has started (a light: one between two frames is activity). */
uint64_t ooe_sd_commands(const ooe_machine *m);

/* --- the sound card ---------------------------------------------------------------------------------- */

/** Make the card's sound at `rate` samples a second (0: none), kept across power cycles. */
void ooe_set_audio_rate(ooe_machine *m, uint32_t rate);
/** What was made since the last call, left and right interleaved, into out[2 * max_frames].
 *  @return the frames (pairs) written */
size_t ooe_take_audio(ooe_machine *m, float *out, size_t max_frames);
ooe_sound_cpu ooe_sound_cpu_state(const ooe_machine *m);
/** A voice's envelope: bits 0-7 the level, 8-9 the phase, bit 10 held at 0; -1 without the card. */
int ooe_sound_voice(const ooe_machine *m, unsigned chip, unsigned voice);
ooe_sound_device ooe_sound_device_state(ooe_machine *m);
/** Both SIDs' registers into out[OOE_SID_REGS]. @return OOE_SID_REGS, or 0 without the card */
size_t ooe_sound_sids(const ooe_machine *m, uint8_t *out);
/** A tune plays. */
bool ooe_sound_running(const ooe_machine *m);
/** A `.sid` tune on the card (song 0: its start song). @return false, with ooe_error() */
bool ooe_load_sid(ooe_machine *m, const uint8_t *bytes, size_t length, unsigned song);
bool ooe_sid_song(ooe_machine *m, unsigned song);
void ooe_stop_sid(ooe_machine *m);
ooe_sid_info ooe_sid_info_state(ooe_machine *m);

/* --- the real-time clock and the north bridge -------------------------------------------------------- */

/** Set the DS3231 from the host: milliseconds since 1970 on the local wall clock, the fraction its phase. */
void ooe_set_rtc(ooe_machine *m, double ms);
/** Keep it with the host's clock (the same clock). */
void ooe_sync_rtc(ooe_machine *m, double ms);
/** @return OOE_RTC_BYTES into out, or 0 without the bridge */
size_t ooe_rtc(const ooe_machine *m, uint8_t *out);
/** @return OOE_TIMEBASE_BYTES into out, taking no latch, or 0 without the bridge */
size_t ooe_timebase(const ooe_machine *m, uint8_t *out);
/** @return OOE_RANDOM_BYTES into out, taking no byte, or 0 without the bridge */
size_t ooe_random(const ooe_machine *m, uint8_t *out);

/* --- Apple II mode ----------------------------------------------------------------------------------- */

/**
 * The owner's IIe ROM (16 KB) and character ROM (4 or 8 KB) into the system flash's image 0 and set 0 (ROM A's on the
 * OO-1, in pages 4 and 5 on the OO-2; written only when their bytes change, Session::set_cartridge()), and the Disk II
 * card's PROMs, as files; NULL or "" for one leaves it out (all of them: taken out). A power cycle.
 * @return false, with ooe_error(); the old ones and the flash stay
 */
bool ooe_load_cartridge(ooe_machine *m, const char *rom, const char *chars, const char *boot, const char *sequencer);
bool ooe_apple_mode(const ooe_machine *m);
/** OOE_APPLE_* bits, or -1 without the bridge. */
int32_t ooe_apple_switches(const ooe_machine *m);

/* --- the Disk II's drives (0 and 1) ------------------------------------------------------------------ */

/** A .woz, .dsk, .do or .po file's bytes (name only breaks a tie). @return false, with ooe_error() */
bool ooe_insert_disk(ooe_machine *m, unsigned drive, const uint8_t *bytes, size_t length, const char *name);
void ooe_eject_disk(ooe_machine *m, unsigned drive);
/** -1 for none, else bit 0 changed, bit 1 write-protected, bits 4-5 the format (0 WOZ, 1 DOS, 2 ProDOS). */
int ooe_disk_info(const ooe_machine *m, unsigned drive);
uint64_t ooe_disk_writes(const ooe_machine *m, unsigned drive);
/** The disk as "woz", "dsk" or "po" (*length its bytes); NULL with ooe_error(). Good until the next call. */
const uint8_t *ooe_save_disk(ooe_machine *m, unsigned drive, const char *format, size_t *length);
void ooe_set_write_protect(ooe_machine *m, unsigned drive, bool on);
/** -1 without the card, else bit 0 motor, 1 spinning, 2 drive 2, 3 Q6, 4 Q7, 8-15 data, 16-19 phases. */
int32_t ooe_disk_status(const ooe_machine *m);
/** The drive's head, in quarter tracks (0-159). */
unsigned ooe_disk_quarter(const ooe_machine *m, unsigned drive);

#ifdef __cplusplus
}
#endif
