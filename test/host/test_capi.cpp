/**
 * @file test_capi.cpp
 * @brief The C API (components/capi, ooe_c.h), driven as the Mac app drives it: C calls and nothing else.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The OO-1 1.0 kit's machine, opened by its file alone (the BIOS found beside it, as the app finds it), run in
 * 60 Hz frames at its own clock. What the app relies on: the greeting on the serial line, a key on the USB
 * keyboard reaching the monitor, the video card's frames, the sound card's samples, an SD card in and out,
 * power and START, the debugger's disassembly and labels, and a machine that isn't open answering quietly. The Mac runs the same calls through
 * Swift (apps/mac's tests); this holds the C side in the Linux gate. And the OO-2 proof machine (machines/oo2-proof)
 * as the app opens it (0.4.0): its banner on COM1, its frames, and the 65816's registers, disassembly and labels.
 * And 0.5.0's, on the OO-2's kit oo2/0.11 opened by its file to the ROM's monitor: the panel's A20-A23 and TOPRAM
 * after an EXAM, the USB keyboard's Caps Lock light on from power-up and turned over by the key, and the trace's bank
 * on a fetch; and what each says on the OO-1. And 0.6.0's ooe_speeds(): the kits' default list and a machine file's
 * own `speeds` line. And 0.7.0's ooe_usb_mouse_mode(): the USB card's mode and limits as the program set them, on
 * the OO-1 ($C580) and the OO-2 ($F8B000) alike, with the machine's own monitor setting and reading the card. And
 * 0.8.0's ooe_video_width() and ooe_video_height(): the frame's size, 640 x 480 on both until a program chooses
 * another screen mode (test_dpvideo shows 800 x 600's frame), 0 with no machine. And 0.9.0's ooe_set_ooap() and
 * ooe_ooap(): the OO-AP switch, off by default, fitting the latest kit's (oo2/0.15's) `ooap` line at the next open.
 * And 0.10.0's ooe_usb_caps_lock(): the card's own Caps Lock, on from power-up on the OO-1 and firmware 1.1, none on
 * firmware 1.2. 0.11.0's ooe_send_break() is a Session's send_break() (test_session holds the break's order and its
 * bit); here, only that a machine not open takes it quietly. And 0.14.0's breakpoints (ooe-6502 issue 127), on kit
 * oo2/0.16 (the north bridge's revision 6, whose ROM fetches the Console card's own compare never sees with MONSEL 0):
 * c_api_breakpoint_halts_at_a_rom_address, one armed by ooe_add_breakpoint() at the ROM's putc halting the machine
 * there when the monitor echoes a key, the card's hit and the PC on it, and CONT running on past it. Guards an API
 * that doesn't reach the Session's Debugger816 (the Mac app's breakpoints never firing on 0.16).
 * c_api_breakpoint_halts_either_cpu_with_cpu1_fitted (R131-3): with CPU 1 fitted, one breakpoint at putc, which both
 * CPUs run (CPU 0 echoing a command, CPU 1 by BIOS_PUTC in a program CPU 0 starts): each CPU's fetch there halts the
 * machine, ooe_breakpoint_hit() names the CPU that fetched, and CONT runs on. Guards breakpoints asked for one CPU
 * only, or a hit that names the wrong CPU.
 */

#include "harness.h"

#include "ooe_c.h"
#include "scratch.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;

namespace
{
    const std::string MACHINE = EMU_OO1_KIT "/backplane.machine";
    const std::string GREETING = "\rBACKPLANE BIOS 0.26\r\\\r";

    struct Freer
    {
        void operator()(ooe_machine *m) const { ooe_free(m); }
    };
    using Machine = std::unique_ptr<ooe_machine, Freer>;

    Machine opened()
    {
        Machine m(ooe_new());
        if (m && !ooe_open(m.get(), MACHINE.c_str(), nullptr, nullptr))
            std::printf("  %s\n", ooe_error(m.get()));
        return m;
    }

    std::string take(ooe_machine *m)
    {
        size_t n = 0;
        const char *text = ooe_take_output(m, &n);
        return std::string(text, n);
    }

    /// One 60 Hz frame at the machine's own clock; @return the serial text it wrote
    std::string frame(ooe_machine *m)
    {
        ooe_run(m, ooe_native_hz(m) / 60);
        return take(m);
    }

    /// Frames until the text (accumulated in `out`) holds `want`.
    bool until(ooe_machine *m, std::string &out, const std::string &want, int limit = 120)
    {
        for (int i = 0; i < limit; ++i)
        {
            out += frame(m);
            if (out.find(want) != std::string::npos)
                return true;
        }
        std::printf("  never saw '%s' in '%s'\n", want.c_str(), out.c_str());
        return false;
    }

    Machine booted()
    {
        Machine m = opened();
        std::string out;
        if (!m || !ooe_is_open(m.get()) || !until(m.get(), out, GREETING))
            return nullptr;
        return m;
    }

    /// HID usages for the monitor's few characters, as apps/mac's keyboard sends them.
    uint8_t usage(char c)
    {
        if (c >= 'A' && c <= 'F')
            return static_cast<uint8_t>(0x04 + c - 'A');
        if (c >= '1' && c <= '9')
            return static_cast<uint8_t>(0x1E + c - '1');
        if (c == '0')
            return 0x27;
        if (c == '.')
            return 0x37;
        return 0x28; // Return
    }
} // namespace

TEST(the_version_is_the_headers)
{
    char want[32];
    std::snprintf(want, sizeof want, "%d.%d.%d", OOE_C_VERSION_MAJOR, OOE_C_VERSION_MINOR, OOE_C_VERSION_PATCH);
    CHECK_EQ(std::string(ooe_version()), std::string(want));
}

TEST(the_kit_boots_to_the_greeting_from_its_machine_file_alone)
{
    Machine m = opened();
    REQUIRE(m && ooe_is_open(m.get()));
    CHECK(ooe_has_card(m.get()) && ooe_has_video(m.get()) && ooe_has_usb(m.get()) && ooe_has_sd(m.get()));
    CHECK(ooe_native_hz(m.get()) > 1'000'000);
    std::string out;
    CHECK(until(m.get(), out, GREETING, 30));
    CHECK_EQ(ooe_run(m.get(), 1000), static_cast<int>(OOE_STOP_BUDGET));
    CHECK(ooe_last_cycles(m.get()) >= 1000);
}

TEST(a_key_on_the_usb_keyboard_reaches_the_monitor)
{
    Machine m = booted();
    REQUIRE(m != nullptr);
    for (char c : std::string("C680.C684\r"))
    {
        ooe_usb_key(m.get(), usage(c), true);
        ooe_usb_key(m.get(), usage(c), false);
    }
    CHECK(ooe_usb_queued(m.get()) > 0); // queued at the keyboard's pace, not taken at once
    std::string out;
    CHECK(until(m.get(), out, "C680: 00 01 02 7F 7F"));
    CHECK_EQ(ooe_usb_queued(m.get()), 0u);
}

TEST(the_serial_line_goes_both_ways)
{
    Machine m = booted();
    REQUIRE(m != nullptr);
    const std::string keys = "C680.C684\r";
    ooe_send(m.get(), keys.data(), keys.size());
    std::string out;
    CHECK(until(m.get(), out, "C680: 00 01 02 7F 7F"));
}

TEST(the_video_card_finishes_frames_the_app_can_draw)
{
    Machine m = booted();
    REQUIRE(m != nullptr);
    const uint64_t before = ooe_video_frames(m.get());
    for (int i = 0; i < 60; ++i)
        frame(m.get()); // a second: the splash is drawn by then
    CHECK(ooe_video_frames(m.get()) >= before + 59); // a frame a frame, at the machine's own clock
    const uint8_t *pixels = ooe_video_frame(m.get());
    REQUIRE(pixels != nullptr);
    CHECK_EQ(ooe_video_width(m.get()), unsigned{OOE_VIDEO_WIDTH}); // the OO-1's card: its one size
    CHECK_EQ(ooe_video_height(m.get()), unsigned{OOE_VIDEO_HEIGHT});
    bool lit = false;
    for (size_t i = 0; i < size_t{OOE_VIDEO_WIDTH} * OOE_VIDEO_HEIGHT * 4 && !lit; i += 4)
        lit = pixels[i] | pixels[i + 1] | pixels[i + 2];
    CHECK(lit); // the BIOS's screen, not a black one
}

TEST(the_sound_card_makes_samples_at_the_rate_asked)
{
    Machine m = booted();
    REQUIRE(m != nullptr);
    std::vector<float> out(2 * 48'000);
    CHECK_EQ(ooe_take_audio(m.get(), out.data(), 48'000), size_t{0}); // not asked for: none
    ooe_set_audio_rate(m.get(), 48'000);
    for (int i = 0; i < 15; ++i)
        frame(m.get()); // a quarter second
    const size_t frames = ooe_take_audio(m.get(), out.data(), 48'000);
    CHECK(frames >= 11'900 && frames <= 12'100);
}

TEST(an_sd_card_goes_in_comes_out_and_saves)
{
    Machine m = booted();
    REQUIRE(m != nullptr);
    CHECK_EQ(ooe_sd_info(m.get()), -1);
    std::vector<uint8_t> card(64 * 512, 0);
    card[510] = 0x55; // something to see again
    REQUIRE(ooe_insert_sd(m.get(), card.data(), card.size(), "blank.img"));
    CHECK_EQ(ooe_sd_sectors(m.get()), uint64_t{64});
    CHECK_EQ(ooe_sd_info(m.get()) & 2, 0);
    size_t n = 0;
    const uint8_t *saved = ooe_sd_save(m.get(), &n);
    REQUIRE(saved != nullptr && n == card.size());
    CHECK_EQ(saved[510], 0x55);
    ooe_eject_sd(m.get());
    CHECK_EQ(ooe_sd_info(m.get()), -1);
    CHECK(!ooe_insert_sd(m.get(), card.data(), 100, "short.img")); // less than a sector
    CHECK(std::strlen(ooe_error(m.get())) > 0);
}

TEST(power_and_start_boot_again)
{
    Machine m = booted();
    REQUIRE(m != nullptr);
    REQUIRE(ooe_power_cycle(m.get()));
    std::string out;
    CHECK(until(m.get(), out, GREETING, 30));
    ooe_start(m.get());
    out.clear();
    CHECK(until(m.get(), out, GREETING, 30));
}

TEST(a_machine_not_open_answers_quietly)
{
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    CHECK(!ooe_is_open(m.get()));
    CHECK_EQ(ooe_run(m.get(), 1000), static_cast<int>(OOE_STOP_BUDGET));
    CHECK(ooe_video_frame(m.get()) == nullptr);
    CHECK_EQ(ooe_video_width(m.get()), 0u);
    CHECK_EQ(ooe_video_height(m.get()), 0u);
    CHECK_EQ(ooe_sd_info(m.get()), -1);
    size_t n = 1;
    ooe_take_output(m.get(), &n);
    CHECK_EQ(n, size_t{0});
    ooe_send_break(m.get()); // 0.11.0: nothing to break
    ooe_send_break(nullptr);
    char text[16] = "x";
    CHECK_EQ(ooe_disassemble(m.get(), 0xC000, text, sizeof text), 0u);
    CHECK(ooe_symbol_at(m.get(), 0xC000) == nullptr);
    CHECK(!ooe_open(m.get(), "no_such.machine", nullptr, nullptr));
    CHECK(std::string(ooe_error(m.get())).find("no_such.machine") != std::string::npos);
    CHECK(!ooe_is_open(m.get()));
}

TEST(the_debugger_disassembles_with_the_kits_labels)
{
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    const std::string labels = EMU_OO1_KIT "/bios.rom.lbl";
    REQUIRE(ooe_open(m.get(), MACHINE.c_str(), nullptr, labels.c_str()));
    const int32_t echo = ooe_resolve(m.get(), "ECHO");
    REQUIRE(echo >= 0);
    CHECK_EQ(std::string(ooe_symbol_at(m.get(), static_cast<uint16_t>(echo))), std::string("ECHO"));
    CHECK(ooe_symbol_at(m.get(), static_cast<uint16_t>(echo + 1)) == nullptr);

    // Each instruction's length is its opcode's, walking on from ECHO; the text is ca65's, lower case.
    char text[64];
    uint16_t pc = static_cast<uint16_t>(echo);
    for (int i = 0; i < 8; ++i)
    {
        const unsigned n = ooe_disassemble(m.get(), pc, text, sizeof text);
        CHECK(n >= 1 && n <= 3);
        CHECK(std::strlen(text) >= 3);
        pc = static_cast<uint16_t>(pc + n);
    }
    // A short buffer is cut and still ended; none at all is no answer.
    char tiny[3];
    CHECK(ooe_disassemble(m.get(), static_cast<uint16_t>(echo), tiny, sizeof tiny) >= 1);
    CHECK_EQ(std::strlen(tiny), size_t{2});
    CHECK_EQ(ooe_disassemble(m.get(), static_cast<uint16_t>(echo), nullptr, 0), 0u);
}

TEST(the_oo2s_gamepads_reach_the_usb_card)
{
    // 0.3.0: the USB card's revision 2's pads, on the OO-2 proof machine; the OO-1's card has none.
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    if (!ooe_open(m.get(), EMU_OO2_PROOF, nullptr, nullptr))
        std::printf("  %s\n", ooe_error(m.get()));
    CHECK(ooe_has_pads(m.get()));
    ooe_set_pad(m.get(), 1, 0x0811);
    CHECK_EQ(ooe_pad(m.get(), 1), 0x0811);
    ooe_unplug_pad(m.get(), 1);
    CHECK_EQ(ooe_pad(m.get(), 1), 0);
    Machine one = opened();
    CHECK(!ooe_has_pads(one.get()));
    ooe_set_pad(one.get(), 0, 0x0001);
    CHECK_EQ(ooe_pad(one.get(), 0), 0);
}

TEST(the_oo2_proof_machine_runs_and_its_65816_shows_in_the_debugger)
{
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    REQUIRE(ooe_open(m.get(), EMU_OO2_PROOF, nullptr, nullptr));
    CHECK_EQ(std::string(ooe_cpu(m.get())), std::string("w65c816s"));
    CHECK(ooe_regs816(m.get()).e); // out of reset in emulation mode
    CHECK(ooe_has_video(m.get()));
    CHECK(ooe_has_card(m.get())); // M5's Console card, revision 2
    // The 6502's calls have nothing to say of a 65816; the 65816's say it.
    char text[64];
    CHECK_EQ(ooe_disassemble(m.get(), 0xFFFC, text, sizeof text), 0u);
    std::string out;
    REQUIRE(until(m.get(), out, "OO-2 proof ROM", 30));
    const uint64_t frames = ooe_video_frames(m.get());
    REQUIRE(until(m.get(), out, "ready\r\n")); // the ROM's checks done, its banner drawn on the card,
    for (int i = 0; i < 10 && ooe_video_frames(m.get()) < frames + 2; ++i) // and a whole frame shown since
        out += frame(m.get());
    CHECK(ooe_video_frames(m.get()) > frames);
    const uint8_t *f = ooe_video_frame(m.get());
    REQUIRE(f != nullptr);
    CHECK_EQ(ooe_video_width(m.get()), unsigned{OOE_VIDEO_WIDTH}); // entry 0, the default screen mode
    CHECK_EQ(ooe_video_height(m.get()), unsigned{OOE_VIDEO_HEIGHT});
    bool lit = false;
    for (size_t i = 0; i < size_t{OOE_VIDEO_WIDTH} * OOE_VIDEO_HEIGHT * 4 && !lit; i += 4)
        lit = f[i] | f[i + 1] | f[i + 2];
    CHECK(lit);

    // Native, in ROM_FIXED's bank: the PC carries PBR in A16-A23, and the instruction there disassembles at the
    // CPU's own widths, read as the CPU would read it.
    const ooe_registers816 r = ooe_regs816(m.get());
    CHECK(!r.e);
    CHECK_EQ(r.pc >> 16, uint32_t{r.pbr});
    const bool m8 = r.e || (r.p & 0x20), x8 = r.e || (r.p & 0x10);
    uint32_t pc = r.pc;
    for (int i = 0; i < 6; ++i)
    {
        const unsigned n = ooe_disassemble_long(m.get(), pc, m8, x8, text, sizeof text);
        CHECK(n >= 1 && n <= 4);
        CHECK(std::strlen(text) >= 3);
        pc = (pc & 0xFF0000) | ((pc + n) & 0xFFFF); // the bytes wrap in the bank, as the CPU fetches them
    }
    CHECK_EQ(ooe_peek_long(m.get(), 0xFFFFFC), ooe_peek_long(m.get(), 0xFFFFFC));
    CHECK_EQ(ooe_resolve_long(m.get(), "FF:1234"), 0xFF1234);
    CHECK_EQ(ooe_resolve_long(m.get(), "$FF1234"), 0xFF1234);
    CHECK_EQ(ooe_resolve_long(m.get(), "not a label"), -1);
    CHECK(ooe_symbol_at_long(m.get(), r.pc) == nullptr); // no labels given

    // One instruction a step: a budget of one cycle runs exactly one, as the app's Step does.
    const uint64_t before = ooe_cycles(m.get());
    ooe_run(m.get(), 1);
    CHECK(ooe_cycles(m.get()) > before);
    // (A long store's own cycles with the bus's wait states: 9 at FF:0395.)
    CHECK(ooe_last_cycles(m.get()) >= 1 && ooe_last_cycles(m.get()) <= 16);

    // Power and reset: a cold start, and the Console card's START; the banner again each time.
    REQUIRE(ooe_power_cycle(m.get()));
    out.clear();
    CHECK(until(m.get(), out, "OO-2 proof ROM", 30));
    ooe_start(m.get());
    out.clear();
    CHECK(until(m.get(), out, "OO-2 proof ROM", 30));
    CHECK(ooe_regs816(m.get()).pc >> 16 == ooe_regs816(m.get()).pbr);
}

TEST(the_oo2_proof_roms_labels_are_24_bit)
{
    // The proof ROM's label file (test/host/roms/oo2proof.lbl, as the Mac app opens the machine): its labels are in
    // the flash's banks, read and named whole.
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    REQUIRE(ooe_open(m.get(), EMU_OO2_PROOF, nullptr, EMU_OO2_PROOF_LBL));
    const int32_t entry = ooe_resolve_long(m.get(), "entry");
    CHECK_EQ(entry, 0xFFF800);
    REQUIRE(ooe_symbol_at_long(m.get(), 0xFFF800) != nullptr);
    CHECK_EQ(std::string(ooe_symbol_at_long(m.get(), 0xFFF800)), std::string("entry"));
    CHECK(ooe_symbol_at_long(m.get(), 0x00F800) == nullptr); // bank 0's address isn't the flash's
    char text[64];
    CHECK(ooe_disassemble_long(m.get(), 0xFFF800, true, true, text, sizeof text) >= 1);
}

TEST(a_6502_machine_answers_the_65816s_calls_quietly)
{
    Machine m = opened();
    REQUIRE(m != nullptr);
    CHECK_EQ(std::string(ooe_cpu(m.get())), std::string("w65c02s"));
    char text[16] = "x";
    CHECK_EQ(ooe_disassemble_long(m.get(), 0xFFFC, true, true, text, sizeof text), 0u);
    CHECK(ooe_regs816(m.get()).e); // the 65816's defaults
    Machine none(ooe_new());
    CHECK_EQ(std::string(ooe_cpu(none.get())), std::string(""));
    CHECK_EQ(ooe_resolve_long(none.get(), "FF1234"), -1);
    CHECK(ooe_symbol_at_long(none.get(), 0xFF1234) == nullptr);
    CHECK_EQ(ooe_peek_long(none.get(), 0xFF1234), 0);
}

// --- 0.5.0: the OO-2's lamps, its keyboard's lights and the trace's bank, on kit oo2/0.11 as the app opens it ---

namespace
{
    const std::string OO2_MONITOR = "monitor: ? for its commands\r\n*";

    /// Kit oo2/0.11 opened by its file alone, booted with no card to the ROM's monitor.
    Machine oo2_at_the_monitor()
    {
        Machine m(ooe_new());
        if (!m || !ooe_open(m.get(), EMU_OO2_KIT, nullptr, nullptr))
        {
            std::printf("  %s\n", m ? ooe_error(m.get()) : "out of memory");
            return nullptr;
        }
        std::string out;
        return until(m.get(), out, OO2_MONITOR, 300) ? std::move(m) : nullptr;
    }

    /// Halted by the panel's HALT switch: the lamps show the latched cycle, EXAM's.
    bool halt(ooe_machine *m)
    {
        ooe_set_panel(m, true, false);
        for (int i = 0; i < 10 && !ooe_halted(m); ++i)
            ooe_run(m, 1000);
        ooe_run(m, 1); // the stop cycle latched, so EXAM's shows after it
        return ooe_halted(m);
    }

    /// LOAD ADRS at `addr`, then EXAM.
    void exam(ooe_machine *m, uint32_t addr)
    {
        ooe_set_switches(m, addr);
        ooe_press(m, OOE_KEY_LOAD);
        ooe_press(m, OOE_KEY_EXAM);
        ooe_run(m, 1); // halted: time stands still, and the lamps keep EXAM's cycle
    }

    constexpr uint8_t CONSOLE_CTRL = 0x06, CTRL_TOPRAM = 0x10; // console_card.h: revision 2's EXAM drives /TOPRAM
    constexpr uint8_t HID_CAPS_LOCK = 0x39;

    /// Keys typed until the USB card has reported them all (its Caps Lock and light change as it reports the key).
    void typed(ooe_machine *m)
    {
        for (int i = 0; i < 30 && ooe_usb_queued(m) > 0; ++i)
            frame(m);
    }
} // namespace

TEST(the_oo2s_panel_lamps_carry_a20_a23_and_topram)
{
    // The panel's 24 lamps and TOPRAM (the Mac's M8): ooe_lights() stops at A19; ooe_lights816() goes on.
    Machine m = oo2_at_the_monitor();
    REQUIRE(m != nullptr);
    REQUIRE(halt(m.get()));
    float lamps[OOE_LIGHTS_816], old[OOE_LIGHTS];
    exam(m.get(), 0x123456);
    REQUIRE(ooe_lights816(m.get(), lamps) == size_t{OOE_LIGHTS_816});
    REQUIRE(ooe_lights(m.get(), old) == size_t{OOE_LIGHTS});
    for (unsigned i = 0; i < 20; ++i)
        CHECK_EQ(lamps[i], static_cast<float>(0x123456 >> i & 1));
    for (unsigned i = 0; i < OOE_LIGHTS; ++i)
        CHECK_EQ(lamps[i], old[i]); // the 32 are ooe_lights()'s, in its order
    CHECK_EQ(lamps[32], 1.0f);      // A20
    CHECK_EQ(lamps[33] + lamps[34] + lamps[35], 0.0f);
    CHECK_EQ(lamps[36], 0.0f); // TOPRAM dark: an EXAM without it

    // EXAM in the top megabyte with CTRL's TOPRAM: A20-A23 lit, and the TOPRAM lamp last.
    ooe_card_write(m.get(), CONSOLE_CTRL, static_cast<uint8_t>(ooe_card_read(m.get(), CONSOLE_CTRL) | CTRL_TOPRAM));
    exam(m.get(), 0xF01234);
    REQUIRE(ooe_lights816(m.get(), lamps) == size_t{OOE_LIGHTS_816});
    CHECK_EQ(lamps[32] + lamps[33] + lamps[34] + lamps[35], 4.0f);
    CHECK_EQ(lamps[36], 1.0f);
}

TEST(the_oo2s_caps_lock_light_is_lit_from_power_up_and_a_key_puts_it_out)
{
    // USB firmware 1.1 (this kit's) starts with Caps Lock on and drives its light.
    Machine m = oo2_at_the_monitor();
    REQUIRE(m != nullptr);
    CHECK_EQ(ooe_usb_leds(m.get()), static_cast<int>(OOE_USB_LED_CAPS));
    ooe_usb_key(m.get(), HID_CAPS_LOCK, true);
    ooe_usb_key(m.get(), HID_CAPS_LOCK, false);
    typed(m.get());
    CHECK_EQ(ooe_usb_leds(m.get()), 0);
    ooe_usb_key(m.get(), HID_CAPS_LOCK, true);
    ooe_usb_key(m.get(), HID_CAPS_LOCK, false);
    typed(m.get());
    CHECK_EQ(ooe_usb_leds(m.get()), static_cast<int>(OOE_USB_LED_CAPS));
}

TEST(the_oo2s_trace_rows_carry_the_bank)
{
    // The monitor waits for a key in the ROM's bank $FF: one instruction's fetch is PBR:PC, its stack in bank 0.
    Machine m = oo2_at_the_monitor();
    REQUIRE(m != nullptr);
    const uint32_t pc = ooe_regs816(m.get()).pc;
    REQUIRE((pc >> 16) != 0); // a bank to see
    ooe_set_trace(m.get(), true, 64);
    ooe_run(m.get(), 1);
    ooe_trace_row_long rows[64];
    ooe_trace_row old[64];
    const size_t n = ooe_trace_long(m.get(), rows, 64);
    REQUIRE(n >= 1);
    CHECK(rows[0].flags & 2); // SYNC: the opcode's fetch
    CHECK_EQ(static_cast<uint32_t>(rows[0].bank) << 16 | rows[0].cpu, pc);
    REQUIRE(ooe_trace(m.get(), old, 64) == n); // the same rows as ooe_trace()'s, the bank besides
    for (size_t i = 0; i < n; ++i)
    {
        CHECK_EQ(rows[i].cycle, old[i].cycle);
        CHECK_EQ(rows[i].physical, old[i].physical);
        CHECK_EQ(rows[i].cpu, old[i].cpu);
        CHECK_EQ(rows[i].data, old[i].data);
        CHECK_EQ(rows[i].flags, old[i].flags);
    }
}

TEST(the_oo1_answers_the_0_5_calls)
{
    // The OO-1's Console card (revision 1) has no A20-A23 or TOPRAM, its USB card no Caps Lock light of its own, and
    // its 6502 no bank.
    Machine m = booted();
    REQUIRE(m != nullptr);
    REQUIRE(halt(m.get()));
    exam(m.get(), 0x12345);
    float lamps[OOE_LIGHTS_816], old[OOE_LIGHTS];
    REQUIRE(ooe_lights816(m.get(), lamps) == size_t{OOE_LIGHTS_816});
    REQUIRE(ooe_lights(m.get(), old) == size_t{OOE_LIGHTS});
    for (unsigned i = 0; i < OOE_LIGHTS; ++i)
        CHECK_EQ(lamps[i], old[i]);
    CHECK_EQ(lamps[0] + lamps[2], 2.0f); // $12345 latched
    CHECK_EQ(lamps[32] + lamps[33] + lamps[34] + lamps[35] + lamps[36], 0.0f);

    ooe_set_panel(m.get(), false, false);
    ooe_press(m.get(), OOE_KEY_CONT);
    for (int i = 0; i < 10 && ooe_halted(m.get()); ++i) // the BIOS running again
        frame(m.get());
    CHECK(!ooe_halted(m.get()));
    CHECK_EQ(ooe_usb_leds(m.get()), 0); // LEDS as the program wrote it: the BIOS doesn't
    ooe_usb_key(m.get(), HID_CAPS_LOCK, true);
    ooe_usb_key(m.get(), HID_CAPS_LOCK, false);
    typed(m.get());
    CHECK_EQ(ooe_usb_leds(m.get()), 0); // the light is the program's, not Caps Lock's

    ooe_set_trace(m.get(), true, 64);
    ooe_run(m.get(), 1000);
    ooe_trace_row_long rows[64];
    ooe_trace_row old_rows[64];
    const size_t n = ooe_trace_long(m.get(), rows, 64);
    REQUIRE(n > 0);
    REQUIRE(ooe_trace(m.get(), old_rows, 64) == n);
    for (size_t i = 0; i < n; ++i)
    {
        CHECK_EQ(rows[i].bank, 0);
        CHECK_EQ(rows[i].cpu, old_rows[i].cpu);
        CHECK_EQ(rows[i].physical, old_rows[i].physical);
    }

    Machine none(ooe_new());
    CHECK_EQ(ooe_lights816(none.get(), lamps), size_t{0});
    CHECK_EQ(ooe_usb_leds(none.get()), -1);
    CHECK_EQ(ooe_trace_long(none.get(), rows, 64), size_t{0});
}

int main()
{
    if (!std::ifstream(MACHINE))
    {
        std::printf("SKIP: %s is not there\n", MACHINE.c_str());
        return 77;
    }
    return run_all();
}

// 0.6.0's ooe_speeds() (the owner, 2026-12-07): the Mac app's Speed menu. The kits have no `speeds` line, so each
// offers the default, 1.02 MHz, Native and Max; a machine file with the line offers its own, in its order.
TEST(ooe_speeds_gives_the_kits_default_and_a_files_own_list)
{
    const std::vector<uint32_t> fallback{1'020'484, OOE_SPEED_NATIVE, OOE_SPEED_MAX};
    for (const char *path : {MACHINE.c_str(), EMU_OO2_KIT})
    {
        Machine m(ooe_new());
        REQUIRE(m && ooe_open(m.get(), path, nullptr, nullptr));
        std::vector<uint32_t> got(8, 7);
        got.resize(ooe_speeds(m.get(), got.data(), got.size()));
        CHECK(got == fallback);
    }

    static const ScratchDir dir("test_capi");
    const std::string file = dir.file("speeds.machine");
    std::ofstream(file) << "cpu w65c02s\nclock cpu hz=2000000\nspeeds native 1000000 max\nram 0000-FFFF\n"
                       "acia6551 8000-8003 name=terminal\n";
    Machine m(ooe_new());
    if (m && !ooe_open(m.get(), file.c_str(), nullptr, nullptr))
        std::printf("  %s\n", ooe_error(m.get()));
    REQUIRE(m && ooe_is_open(m.get()));
    uint32_t out[2] = {7, 7};
    CHECK_EQ(ooe_speeds(m.get(), out, 2), size_t{3}); // cut at two: the count is the whole list's
    CHECK_EQ(out[0], OOE_SPEED_NATIVE);
    CHECK_EQ(out[1], 1'000'000u);
    CHECK_EQ(ooe_speeds(m.get(), nullptr, 0), size_t{3});
    CHECK_EQ(ooe_native_hz(m.get()), 2'000'000u);

    Machine none(ooe_new());
    CHECK_EQ(ooe_speeds(none.get(), out, 2), size_t{0});
}

// 0.7.0's ooe_usb_mouse_mode() (the owner, 2026-12-10): the Mac app scales its pointer to the card's mode and limits.
// The app read them by ooe_peek_io() at the OO-1's offsets, which on the OO-2 (its card at $F8B000) are nothing, $FF:
// absolute mode with limits of 65535, so every point landed in the corner. Here each machine's own monitor sets the
// card through the bus, and the call says what the card holds; a point sent then is where the program reads it.
namespace
{
    /// A monitor line typed on the serial line, run until it is answered: on the OO-2 the monitor's prompt after
    /// the line's echo; on the OO-1 (the Woz Monitor) its answer after the echo ("\rADDR: ...") and the next line
    /// begun (its CR). @return what the monitor said
    std::string monitor(ooe_machine *m, const std::string &line)
    {
        const std::string text = line + "\r";
        ooe_send(m, text.c_str(), text.size());
        const bool oo2 = std::string(ooe_cpu(m)) == "w65c816s";
        std::string out;
        const auto answered = [&] {
            const size_t echo = out.find(line);
            if (echo == std::string::npos)
                return false;
            if (oo2)
                return out.find("\r\n*", echo + line.size()) != std::string::npos;
            const size_t answer = out.find(':', echo + line.size());
            return answer != std::string::npos && out.find('\r', answer) != std::string::npos;
        };
        for (int i = 0; i < 120 && !answered(); ++i)
            out += frame(m);
        if (!answered())
            std::printf("  no answer to '%s' in '%s'\n", line.c_str(), out.c_str());
        return out;
    }

    /// The card's register `reg` at `base`, as the monitor takes an address.
    std::string at(uint32_t base, unsigned reg)
    {
        char text[8];
        std::snprintf(text, sizeof text, "%X", base + reg);
        return text;
    }

    struct Mode
    {
        bool ok, absolute;
        uint16_t max_x, max_y;
    };

    Mode mouse_mode(ooe_machine *m)
    {
        Mode got{false, true, 7, 7};
        got.ok = ooe_usb_mouse_mode(m, &got.absolute, &got.max_x, &got.max_y);
        return got;
    }
} // namespace

TEST(ooe_usb_mouse_mode_is_the_cards_on_the_oo1_and_the_oo2)
{
    Machine oo1 = booted(), oo2 = oo2_at_the_monitor();
    REQUIRE(oo1 != nullptr && oo2 != nullptr);
    const struct
    {
        ooe_machine *m;
        uint32_t card; // the USB card's registers
    } machines[] = {{oo1.get(), 0xC580}, {oo2.get(), 0xF8B000}};
    for (const auto &[m, card] : machines)
    {
        // From power-up: relative, the limits 639 x 479.
        Mode got = mouse_mode(m);
        CHECK(got.ok && !got.absolute);
        CHECK_EQ(got.max_x, 639);
        CHECK_EQ(got.max_y, 479);

        // A program's limits (319 x 239, low byte first) and absolute mode, as EDIT sets them. (No byte starting
        // B or C: the OO-2's monitor would take it for a command.)
        monitor(m, at(card, 0x17) + ": 3F 01 EF 00");
        monitor(m, at(card, 0x10) + ": 01");
        got = mouse_mode(m);
        CHECK(got.ok && got.absolute);
        CHECK_EQ(got.max_x, 319);
        CHECK_EQ(got.max_y, 239);
        // A point in the card's space is where the program reads it: MX, MY latched by the monitor's read.
        ooe_usb_mouse_to(m, 160, 100);
        const std::string said = monitor(m, at(card, 0x12) + "." + at(card, 0x15));
        CHECK(said.find("A0 00 64 00") != std::string::npos);
        if (said.find("A0 00 64 00") == std::string::npos)
            std::printf("  the monitor said '%s'\n", said.c_str());

        // Relative again: the limits stay as the program left them.
        monitor(m, at(card, 0x10) + ": 00");
        got = mouse_mode(m);
        CHECK(got.ok && !got.absolute);
        CHECK_EQ(got.max_x, 319);
        CHECK_EQ(got.max_y, 239);
        bool absolute = true;
        CHECK(ooe_usb_mouse_mode(m, &absolute, nullptr, nullptr) && !absolute); // any pointer may be NULL
    }

    Machine none(ooe_new());
    const Mode got = mouse_mode(none.get());
    CHECK(!got.ok && !got.absolute);
    CHECK_EQ(got.max_x + got.max_y, 0);
}

TEST(ooe_set_ooap_fits_the_oo_ap_at_the_next_open)
{
    // The latest kit's file has the `ooap` line; the switch says whether it is fitted (0.9.0). The ID byte's place,
    // $F8507F, as the CPU would read it: $51 with the card, nothing answering without it.
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    CHECK(!ooe_ooap(m.get())); // off by default
    REQUIRE(ooe_open(m.get(), EMU_OO2_LATEST, nullptr, nullptr));
    CHECK(ooe_peek_long(m.get(), 0xF8507F) != 0x51);

    ooe_set_ooap(m.get(), true);
    CHECK(ooe_ooap(m.get()));
    CHECK(ooe_peek_long(m.get(), 0xF8507F) != 0x51); // the machine open keeps the switch it was opened with
    REQUIRE(ooe_open(m.get(), EMU_OO2_LATEST, nullptr, nullptr));
    CHECK_EQ(ooe_peek_long(m.get(), 0xF8507F), 0x51);
    ooe_set_ooap(m.get(), false);
    REQUIRE(ooe_power_cycle(m.get()));
    CHECK_EQ(ooe_peek_long(m.get(), 0xF8507F), 0x51);

    ooe_set_ooap(nullptr, true); // no machine: nothing
    CHECK(!ooe_ooap(nullptr));
}

TEST(c_api_breakpoint_halts_at_a_rom_address)
{
    // Kit oo2/0.16 at its ROM's monitor (no card), CPU 1 off: the north bridge's revision 6, MONSEL 0.
    const std::string kit = EMU_OO2_KIT_16;
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    REQUIRE(ooe_open(m.get(), (kit + "/oo-2.machine").c_str(), nullptr, (kit + "/bios.rom.lbl").c_str()));
    std::string out;
    REQUIRE(until(m.get(), out, "monitor: ? for its commands\r\n*", 900));
    const int32_t putc = ooe_resolve_long(m.get(), "putc");
    REQUIRE(putc > 0xFFFFF); // in the ROM's bank, $FF

    CHECK(ooe_add_breakpoint(m.get(), static_cast<uint32_t>(putc)));
    CHECK_EQ(ooe_breakpoint_hit(m.get(), nullptr), -1);
    ooe_send(m.get(), "A", 1); // the monitor echoes it through putc
    bool halted = false;
    for (int i = 0; i < 60 && !halted; ++i)
    {
        out += frame(m.get());
        halted = ooe_halted(m.get());
    }
    REQUIRE(halted);
    uint32_t at = 0;
    CHECK_EQ(ooe_breakpoint_hit(m.get(), &at), 0); // CPU 0's
    CHECK_EQ(at, static_cast<uint32_t>(putc));
    const ooe_registers816 r = ooe_regs816(m.get());
    CHECK_EQ(static_cast<uint32_t>(r.pbr) << 16 | r.pc, static_cast<uint32_t>(putc));
    // The Console card's hit, as its own compare's: STATUS's HIT, LADDR the fetch's, LSTAT's SYNC.
    CHECK((ooe_card_read(m.get(), 0x0C) & 0x02) != 0);
    const uint32_t laddr = ooe_card_read(m.get(), 0x10) | ooe_card_read(m.get(), 0x11) << 8 |
                           static_cast<uint32_t>(ooe_card_read(m.get(), 0x12)) << 16;
    CHECK_EQ(laddr, static_cast<uint32_t>(putc));
    CHECK((ooe_card_read(m.get(), 0x14) & 0x01) != 0);

    // CONT runs on past it (the HALT switch at ENABLE): the echo comes, and the hit is over.
    ooe_set_panel(m.get(), false, false);
    ooe_press(m.get(), 0x08); // CONT
    CHECK(until(m.get(), out, "*A", 60));
    CHECK_EQ(ooe_breakpoint_hit(m.get(), nullptr), -1);
    CHECK(!ooe_halted(m.get()));
    CHECK(ooe_remove_breakpoint(m.get(), static_cast<uint32_t>(putc)));
    CHECK(!ooe_remove_breakpoint(m.get(), static_cast<uint32_t>(putc)));
    CHECK(!ooe_add_breakpoint(nullptr, static_cast<uint32_t>(putc))); // no machine: nothing
}

TEST(c_api_breakpoint_halts_either_cpu_with_cpu1_fitted)
{
    const std::string kit = EMU_OO2_KIT_16;
    Machine m(ooe_new());
    REQUIRE(m != nullptr);
    ooe_set_cpu1(m.get(), true);
    REQUIRE(ooe_open(m.get(), (kit + "/oo-2.machine").c_str(), nullptr, (kit + "/bios.rom.lbl").c_str()));
    REQUIRE(ooe_cpu1_fitted(m.get()));
    std::string out;
    REQUIRE(until(m.get(), out, "monitor: ? for its commands\r\n*", 900));

    // CPU 1's program at $3000 (emulation mode from START1): native, its own stack at $3FFF (by TCS, 8-bit A), then
    // 'B' by BIOS_PUTC (JSL $FF0008, to putc), then 1 at $3101, and round for ever. CPU 0's at $2000, run by the
    // monitor's R: START1 $3000, RUN1, and round for ever. Deposited by the monitor before any breakpoint, with no
    // byte the monitor would take for a command (C2, REP, would be C: a call).
    struct Deposit
    {
        uint32_t at;
        std::vector<uint8_t> bytes;
    };
    const Deposit deposits[] = {
        {0x3000, {0x18, 0xFB, 0xA9, 0x3F, 0xEB, 0xA9, 0xFF, 0x1B}}, // clc; xce; lda #$3F; xba; lda #$FF; tcs
        {0x3008, {0xA9, 0x42, 0x22, 0x08, 0x00, 0xFF}},             // lda #'B'; jsl BIOS_PUTC
        {0x300E, {0xA9, 0x01, 0x8D, 0x01, 0x31, 0x80, 0xFE}},       // lda #1; sta $3101; bra *
        {0x3101, {0x00}},
        {0x2000, {0xA9, 0x00, 0x8F, 0x42, 0xD0, 0xF8}}, // lda #0; sta f:START1L
        {0x2006, {0xA9, 0x30, 0x8F, 0x43, 0xD0, 0xF8}}, // lda #$30; sta f:START1H
        {0x200C, {0xA9, 0x01, 0x8F, 0x41, 0xD0, 0xF8}}, // lda #RUN1; sta f:CPUCTL
        {0x2012, {0x80, 0xFE}},                         // bra *
    };
    for (const Deposit &d : deposits)
    {
        char line[64];
        int n = std::snprintf(line, sizeof line, "%04X:", static_cast<unsigned>(d.at));
        for (const uint8_t b : d.bytes)
            n += std::snprintf(line + n, sizeof line - static_cast<size_t>(n), " %02X", b);
        n += std::snprintf(line + n, sizeof line - static_cast<size_t>(n), "\r");
        out.clear();
        ooe_send(m.get(), line, static_cast<size_t>(n));
        REQUIRE(until(m.get(), out, "\r\n*", 60));
        for (size_t i = 0; i < d.bytes.size(); ++i)
            REQUIRE(ooe_peek_long(m.get(), d.at + static_cast<uint32_t>(i)) == d.bytes[i]);
    }
    CHECK_EQ(ooe_peek_long(m.get(), 0x003101), 0x00);
    const int32_t putc = ooe_resolve_long(m.get(), "putc");
    REQUIRE(putc > 0xFFFFF);
    REQUIRE(ooe_add_breakpoint(m.get(), static_cast<uint32_t>(putc)));

    // The command's echo is CPU 0's putc; then its program starts CPU 1, whose BIOS_PUTC is CPU 1's. Each halt is at
    // putc, on the CPU that fetched it, and CONT goes on to the next.
    const char *const run = "2000 R\r";
    ooe_send(m.get(), run, std::strlen(run));
    int hits0 = 0, hits1 = 0;
    for (int halts = 0; halts < 40 && hits1 == 0; ++halts)
    {
        bool halted = false;
        for (int i = 0; i < 60 && !halted; ++i)
        {
            frame(m.get());
            halted = ooe_halted(m.get());
        }
        REQUIRE(halted);
        uint32_t at = 0;
        const int cpu = ooe_breakpoint_hit(m.get(), &at);
        REQUIRE(cpu == 0 || cpu == 1);
        CHECK_EQ(at, static_cast<uint32_t>(putc));
        const ooe_registers816 r = ooe_regs816_cpu(m.get(), static_cast<unsigned>(cpu));
        CHECK_EQ(static_cast<uint32_t>(r.pbr) << 16 | r.pc, static_cast<uint32_t>(putc)); // that CPU is there
        ++(cpu == 0 ? hits0 : hits1);
        if (cpu == 0)
        {
            ooe_set_panel(m.get(), false, false);
            ooe_press(m.get(), 0x08); // CONT
        }
    }
    CHECK(hits0 > 0); // CPU 0's echo halted
    CHECK_EQ(hits1, 1); // and CPU 1's BIOS_PUTC
    REQUIRE(hits1 == 1);
    CHECK_EQ(ooe_peek_long(m.get(), 0x003101), 0x00); // CPU 1 held at putc

    // CONT: CPU 1 runs putc and returns, to its 1 at $3101, and no breakpoint holds the machine.
    ooe_set_panel(m.get(), false, false);
    ooe_press(m.get(), 0x08);
    bool done = false;
    for (int i = 0; i < 60 && !done; ++i)
    {
        out += frame(m.get());
        done = ooe_peek_long(m.get(), 0x003101) == 0x01;
    }
    CHECK(done);
    CHECK(!ooe_halted(m.get()));
    CHECK_EQ(ooe_breakpoint_hit(m.get(), nullptr), -1);
    CHECK(out.find('B') != std::string::npos); // CPU 1's putc wrote it
}

TEST(ooe_usb_caps_lock_is_the_cards_own_on_each_kit)
{
    // 0.10.0: the card's own Caps Lock, which the apps type letters by (ooe-6502 issue 73). On from power-up on the
    // OO-1's card and on firmware 1.1 (oo2/0.11); none on firmware 1.2 (the latest kit, oo2/0.15, as 0.14).
    Machine oo1 = opened(), old(ooe_new()), latest(ooe_new()), none(ooe_new());
    REQUIRE(oo1 && old && latest && none);
    REQUIRE(ooe_open(old.get(), EMU_OO2_KIT, nullptr, nullptr));
    REQUIRE(ooe_open(latest.get(), EMU_OO2_LATEST, nullptr, nullptr));
    CHECK(ooe_usb_caps_lock(oo1.get()));
    CHECK(ooe_usb_caps_lock(old.get()));
    CHECK(!ooe_usb_caps_lock(latest.get()));
    ooe_usb_key(latest.get(), HID_CAPS_LOCK, true); // the key is a key there: still none
    ooe_usb_key(latest.get(), HID_CAPS_LOCK, false);
    typed(latest.get());
    CHECK(!ooe_usb_caps_lock(latest.get()));
    CHECK(!ooe_usb_caps_lock(none.get())); // no machine open
}
