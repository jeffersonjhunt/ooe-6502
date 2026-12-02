/**
 * @file test_rom_boot.cpp
 * @brief Boot the Apple-1 headless on our test monitor, type at it, read the screen.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * End to end through what the app uses: the built-in Apple-1 description,
 * the decoder and devices, the core, and apple1::Io for the keyboard and
 * screen. Only the host terminal is swapped, for a scripted keyboard and a
 * captured screen.
 *
 * The ROM is our own test monitor (roms/mon.s, committed built as
 * roms/a1mon.rom): reset at $FF00, a banner, a '#' prompt, and M (show a
 * byte), W (write bytes) and G (call) over the 6821. What is checked is the
 * emulator: the reset path, the PIA's keyboard and display handshakes, and
 * the CPU and bus running a program typed in, on both CPUs.
 */

#include "harness.h"
#include "test_support.h"

#include "apple1.h"
#include "machine.h"
#include "pia6821.h"

#include <memory>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    /// The built-in Apple-1, or the same with `cpu w65c02s` (a Replica-1).
    std::unique_ptr<Machine> apple1_with(const char *rom, bool w65c02s = false)
    {
        MachineOptions opt;
        opt.rom_override = rom;
        std::string error;
        std::string text = apple1::default_machine();
        if (w65c02s)
            text += "\ncpu w65c02s\n";
        auto m = Machine::build(text, "apple1.machine", opt, error);
        if (!m)
            std::printf("  build failed: %s\n", error.c_str());
        return m;
    }

    /// Run `m` from reset, typing `keys` (CR as '\r'); return the screen text.
    /// The screen is serviced throughout: without that the ROM waits on the display's
    /// busy bit at its first character and nothing after it is exercised.
    ///
    /// Stops after `max_steps` instructions, or once every key is consumed and
    /// `settle` more instructions have run with nothing new printed.
    std::string session(Machine &m, const std::string &keys, long max_steps = 40'000'000,
                        long settle = 2'000'000)
    {
        apple1::Io io(*m.find_as<Pia6821>(apple1::TERMINAL_PIA));
        Cpu6502 c(m.bus(), m.cpu() == "w65c02s" ? Cpu6502::Model::W65C02S : Cpu6502::Model::Nmos6502);
        c.reset();

        std::string screen;
        size_t next_key = 0;
        long quiet = 0;
        for (long steps = 0; steps < max_steps; steps += 16)
        {
            for (int i = 0; i < 16; ++i)
                c.step();

            uint8_t ch = 0;
            if (io.output(ch))
            {
                screen += ch == '\r' ? '\n' : static_cast<char>(ch);
                quiet = 0;
            }
            else if (next_key == keys.size() && (quiet += 16) > settle)
                break;

            // One key at a time; io.key() refuses while the last is unread.
            if (next_key < keys.size() && steps % 4096 == 0 && io.key(static_cast<uint8_t>(keys[next_key])))
                ++next_key;
        }
        return screen;
    }

    std::string session(const char *rom, const std::string &keys, long max_steps = 40'000'000,
                        long settle = 2'000'000, bool w65c02s = false)
    {
        auto m = apple1_with(rom, w65c02s);
        return m ? session(*m, keys, max_steps, settle) : "<build failed>";
    }

    /// True if `screen` contains `needle`; if not, prints the screen so the
    /// failure shows what the ROM did instead.
    bool contains(const std::string &screen, const char *needle)
    {
        if (screen.find(needle) != std::string::npos)
            return true;
        std::printf("  --- screen (wanted \"%s\") ---\n%s\n  ---\n", needle, screen.c_str());
        return false;
    }
} // namespace

TEST(boots_to_the_prompt)
{
    const std::string screen = session(EMU_A1MON_ROM, "", 400'000, 200'000);
    CHECK(contains(screen, "OOE TEST ROM (6821)\n#"));
}

TEST(monitor_examines_memory)
{
    // FF00 is the reset entry's first byte: CLD.
    const std::string screen = session(EMU_A1MON_ROM, "M FF00\r", 2'000'000, 200'000);
    CHECK(contains(screen, "#M FF00\nFF00=D8\n#"));
}

TEST(no_phantom_key_at_reset)
{
    // The monitor writes its control registers with bit 7 (read-only, "a key
    // has come") set. If that write set key-ready, the monitor would read a
    // $00 "key" into its line at $0200 before any typing.
    auto m = apple1_with(EMU_A1MON_ROM);
    REQUIRE(m != nullptr);
    m->bus().poke(0x0200, 0xEE);
    const std::string screen = session(*m, "", 400'000, 200'000);
    REQUIRE(contains(screen, "\n#")); // reached the prompt, so input was polled
    CHECK_EQ(m->bus().read(0x0200), 0xEE);
}

TEST(lower_case_keys_arrive_upper_case)
{
    // The keyboard is upper case only: apple1::Io raises what the host types.
    const std::string screen = session(EMU_A1MON_ROM, "m ff00\r", 2'000'000, 200'000);
    CHECK(contains(screen, "#M FF00\nFF00=D8\n#"));
}

TEST(a_program_typed_in_runs)
{
    // LDA #$5A; STA $0310; RTS, written and called through the monitor.
    auto m = apple1_with(EMU_A1MON_ROM);
    REQUIRE(m != nullptr);
    const std::string screen = session(*m, "W 0300 A9 5A 8D 10 03 60\rG 0300\rM 0310\r", 4'000'000, 200'000);
    CHECK(contains(screen, "0310=5A\n#"));
    CHECK_EQ(m->bus().read(0x0310), 0x5A);
}

TEST(runs_on_the_w65c02s)
{
    // NMOS code on the real board's CPU: the Replica-1 configuration.
    const std::string screen =
        session(EMU_A1MON_ROM, "W 0300 A9 5A 8D 10 03 60\rG 0300\rM 0310\r", 4'000'000, 200'000, true);
    CHECK(contains(screen, "OOE TEST ROM (6821)\n#"));
    CHECK(contains(screen, "0310=5A\n#"));
}

int main()
{
    return run_all();
}
