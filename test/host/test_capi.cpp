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
 */

#include "harness.h"

#include "ooe_c.h"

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
    CHECK_EQ(ooe_sd_info(m.get()), -1);
    size_t n = 1;
    ooe_take_output(m.get(), &n);
    CHECK_EQ(n, size_t{0});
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
    for (int i = 0; i < 60; ++i) // a second: the ROM's checks, then its banner drawn on the card
        out += frame(m.get());
    CHECK(ooe_video_frames(m.get()) > frames);
    const uint8_t *f = ooe_video_frame(m.get());
    REQUIRE(f != nullptr);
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

int main()
{
    if (!std::ifstream(MACHINE))
    {
        std::printf("SKIP: %s is not there\n", MACHINE.c_str());
        return 77;
    }
    return run_all();
}
