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

#include <fstream>
#include <iterator>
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

    /// The monitor's key loop (mon.s's GETCH), from the label file ld65 wrote beside the ROM; 0 without one.
    unsigned getch_of(const char *rom)
    {
        std::string path = rom;
        path.replace(path.size() - 4, 4, ".lbl"); // a1mon.rom: a1mon.lbl
        std::ifstream in(path);
        const std::string lbl((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const size_t at = lbl.find(" .GETCH\n");
        if (at == std::string::npos || at < 6)
            return 0;
        return static_cast<unsigned>(std::stoul(lbl.substr(at - 6, 6), nullptr, 16));
    }

    /// Run `m` from reset, typing `keys` (CR as '\r'); return the screen text.
    /// The screen is serviced throughout: without that the ROM waits on the display's
    /// busy bit at its first character and nothing after it is exercised.
    ///
    /// Stops once every key is consumed and the monitor waits for the next in its key loop (the CPU at
    /// `getch`, no key strobed in KBDCR) with all it printed taken; or, as a failure, after `max_steps`
    /// instructions, which nothing needs.
    std::string session(Machine &m, const std::string &keys, unsigned getch, long max_steps = 40'000'000)
    {
        apple1::Io io(*m.find_as<Pia6821>(apple1::TERMINAL_PIA));
        Cpu6502 c(m.bus(), m.cpu() == "w65c02s" ? Cpu6502::Model::W65C02S : Cpu6502::Model::Nmos6502);
        c.reset();

        std::string screen;
        size_t next_key = 0;
        bool waiting = false; // the CPU at GETCH with no key strobed, since the last output was taken
        for (long steps = 0; steps < max_steps; steps += 16)
        {
            for (int i = 0; i < 16; ++i)
            {
                c.step();
                if (c.regs().pc == getch && !(m.bus().peek(0xD011) & 0x80)) // KBDCR: no key strobed in
                    waiting = true;
            }

            uint8_t ch = 0;
            if (io.output(ch))
            {
                screen += ch == '\r' ? '\n' : static_cast<char>(ch);
                waiting = false;
            }
            else if (next_key == keys.size() && waiting)
                return screen;

            // One key at a time; io.key() refuses while the last is unread.
            if (next_key < keys.size() && steps % 4096 == 0 && io.key(static_cast<uint8_t>(keys[next_key])))
            {
                ++next_key;
                waiting = false;
            }
        }
        ::ooe::test::fail(__FILE__, __LINE__, "the monitor not waiting for a key after " + std::to_string(max_steps) +
                                                  " instructions, " + std::to_string(next_key) + " of " +
                                                  std::to_string(keys.size()) + " keys taken");
        return screen;
    }

    std::string session(const char *rom, const std::string &keys, bool w65c02s = false)
    {
        const unsigned getch = getch_of(rom);
        if (!getch)
            return "<no GETCH label>";
        auto m = apple1_with(rom, w65c02s);
        return m ? session(*m, keys, getch) : "<build failed>";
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
    const std::string screen = session(EMU_A1MON_ROM, "");
    CHECK(contains(screen, "OOE TEST ROM (6821)\n#"));
}

TEST(monitor_examines_memory)
{
    // FF00 is the reset entry's first byte: CLD.
    const std::string screen = session(EMU_A1MON_ROM, "M FF00\r");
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
    const std::string screen = session(*m, "", getch_of(EMU_A1MON_ROM));
    REQUIRE(contains(screen, "\n#")); // reached the prompt, so input was polled
    CHECK_EQ(m->bus().read(0x0200), 0xEE);
}

TEST(lower_case_keys_arrive_upper_case)
{
    // The keyboard is upper case only: apple1::Io raises what the host types.
    const std::string screen = session(EMU_A1MON_ROM, "m ff00\r");
    CHECK(contains(screen, "#M FF00\nFF00=D8\n#"));
}

TEST(a_program_typed_in_runs)
{
    // LDA #$5A; STA $0310; RTS, written and called through the monitor.
    auto m = apple1_with(EMU_A1MON_ROM);
    REQUIRE(m != nullptr);
    const std::string screen = session(*m, "W 0300 A9 5A 8D 10 03 60\rG 0300\rM 0310\r", getch_of(EMU_A1MON_ROM));
    CHECK(contains(screen, "0310=5A\n#"));
    CHECK_EQ(m->bus().read(0x0310), 0x5A);
}

TEST(runs_on_the_w65c02s)
{
    // NMOS code on the real board's CPU: the Replica-1 configuration.
    const std::string screen =
        session(EMU_A1MON_ROM, "W 0300 A9 5A 8D 10 03 60\rG 0300\rM 0310\r", true);
    CHECK(contains(screen, "OOE TEST ROM (6821)\n#"));
    CHECK(contains(screen, "0310=5A\n#"));
}

int main()
{
    return run_all();
}
