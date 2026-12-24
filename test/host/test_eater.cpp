/**
 * @file test_eater.cpp
 * @brief Our test ROMs on the Eater machines, headless.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Small programs of our own (roms/, committed built) run on the machine
 * files the app uses, as the end-to-end check of the 6522, the 6551, the
 * LCD and the PS/2 keyboard together:
 *
 * - lcd8.rom: the LCD on 8 lines (eater-lcd8.machine), every write after
 *   polling the busy flag through port B with DDRB switched to input.
 * - lcd4.rom: 4-bit mode with RS/RW/E on PB5-7, a wiring no shipped
 *   machine has, so it is described inline; busy polled two nibbles a read.
 * - kbd.rom: PS/2 scan codes through CA1 interrupts onto the LCD. Every
 *   printable character is typed and must come back off the LCD, which
 *   checks the keyboard's scan codes against the ROM's own set-2 keymap.
 * - sermon.rom: the test monitor over the 6551: examine and store through
 *   the serial line.
 * - blink.rom: a bit walking up port B.
 */

#include "harness.h"
#include "test_support.h"

#include "acia6551.h"
#include "console.h"
#include "hd44780.h"
#include "machine.h"
#include "ps2_keyboard.h"
#include "via6522.h"

#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    std::string rom(const char *name) { return std::string(EMU_TEST_ROMS "/") + name + ".rom"; }

    /// The most a wait here runs before it gives up as a failure (4 s at 1 MHz): never a time anything needs.
    constexpr uint64_t LIMIT = 4'000'000;

    /// A machine, its console and CPU, reset and ready.
    struct Board
    {
        Board(const std::string &description, const std::string &origin, const std::string &image)
        {
            MachineOptions opt;
            opt.rom_override = image;
            std::string error;
            machine = Machine::build(description, origin, opt, error);
            if (machine)
                console = make_console(*machine, error);
            if (!console)
            {
                std::printf("  %s: %s\n", origin.c_str(), error.c_str());
                return;
            }
            cpu = std::make_unique<Cpu6502>(machine->bus(), Cpu6502::Model::W65C02S);
            cpu->reset();
        }

        static Board from_file(const char *machine_file, const char *program)
        {
            const std::string path = std::string(EMU_MACHINE_DIR "/") + machine_file;
            std::ifstream in(path);
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return Board(text, path, rom(program));
        }

        bool ok() const { return cpu != nullptr; }

        /// One instruction, an interrupt taken; then, once 64 cycles have passed since the last (by elapsed
        /// cycles), the console served and what it printed added to `out`. @return whether it was served
        bool step(std::string &out)
        {
            cpu->step();
            if (machine->bus().irq())
                cpu->irq();
            if (cpu->cycles() - last_service < 64)
                return false;
            last_service = cpu->cycles();
            console->service();
            uint8_t ch = 0;
            while (console->output(ch))
                out += static_cast<char>(ch);
            return true;
        }

        /// The PS/2 keyboard on the 6522, if the machine has one.
        Ps2Keyboard *keyboard() const { return machine->find_peripheral<Ps2Keyboard>(KEYBOARD); }

        /// A key given and not yet taken: the 6551's byte unread, or the keyboard's scan codes not all presented.
        bool key_waiting() const
        {
            const Acia6551 *acia = machine->find<Acia6551>();
            const Ps2Keyboard *kbd = keyboard();
            return (acia && (acia->peek(1) & Acia6551::STATUS_RDRF)) || (kbd && !kbd->idle());
        }

        /// Run until `done()`, offering `keys` one at a time, each once the last has been taken (key_waiting()),
        /// and checking `done()` once the last has been. What the console printed is added to `out`.
        /// @return whether `done()` came within `limit` cycles (a failure if not, said with what came)
        template <typename F> bool run_until(F done, const std::string &keys, std::string &out, uint64_t limit = LIMIT)
        {
            size_t next = 0;
            const uint64_t end = cpu->cycles() + limit;
            for (;;)
            {
                if (next == keys.size() && !key_waiting() && done())
                    return true;
                if (cpu->cycles() >= end)
                    break;
                if (step(out) && next < keys.size() && !key_waiting() &&
                    console->key(static_cast<uint8_t>(keys[next])))
                    ++next;
            }
            ::ooe::test::fail(__FILE__, __LINE__, "not within " + std::to_string(limit) + " cycles, " +
                                                      std::to_string(next) + " of " + std::to_string(keys.size()) +
                                                      " keys given; printed '" + out + "'");
            return false;
        }
        template <typename F> bool run_until(F done, const std::string &keys = "")
        {
            std::string out;
            return run_until(done, keys, out);
        }

        /// `keys` typed (as run_until() offers them), then run until what the console printed ends with `text` (a
        /// monitor's prompt after its answer). @return what the console printed
        std::string until(const std::string &text, const std::string &keys = "")
        {
            std::string out;
            run_until(
                [&] {
                    return out.size() >= text.size() && out.compare(out.size() - text.size(), text.size(), text) == 0;
                },
                keys, out);
            return out;
        }

        /// `keys` typed (as run_until() offers them), then run until the LCD's row `row` begins with `text`.
        bool lcd_until(unsigned row, const std::string &text, const std::string &keys = "")
        {
            return run_until([&] { return lcd(row).compare(0, text.size(), text) == 0; }, keys);
        }

        std::string lcd(unsigned row) const { return machine->find_peripheral<ViaLcd>(LCD)->lcd().line(row); }

        std::unique_ptr<Machine> machine;
        std::unique_ptr<Console> console;
        std::unique_ptr<Cpu6502> cpu;
        /// The cycle count at the console's last service: run() serves it once 64 cycles have passed since,
        /// whatever the count's phase. 64 back from 0 (modulo 2^64), so the first instruction serves it.
        uint64_t last_service{~uint64_t{63}};
    };

} // namespace

TEST(lcd_8_bit_busy_polling)
{
    Board b = Board::from_file("eater-lcd8.machine", "lcd8");
    REQUIRE(b.ok());
    b.lcd_until(1, "8-bit, busy read"); // both lines written
    CHECK_EQ(b.lcd(0), std::string("OOE TEST ROM    "));
    CHECK_EQ(b.lcd(1), std::string("8-bit, busy read"));
}

TEST(lcd_4_bit_wiring_inline)
{
    const std::string machine = "cpu w65c02s\n"
                                "ram 0000-3FFF\n"
                                "via6522 6000-7FFF name=via\n"
                                "rom 8000-FFFF x.rom\n"
                                "hd44780 name=lcd via=via data=PB0-3 rs=PB5 rw=PB6 e=PB7\n";
    Board b(machine, "4pin.machine", rom("lcd4"));
    REQUIRE(b.ok());
    b.lcd_until(1, "4-bit, busy read"); // both lines written
    CHECK_EQ(b.lcd(0), std::string("OOE TEST ROM    "));
    CHECK_EQ(b.lcd(1), std::string("4-bit, busy read"));
}

TEST(keyboard_types_every_printable_character)
{
    Board b = Board::from_file("eater.machine", "kbd");
    REQUIRE(b.ok());
    b.run_until([&] { return b.keyboard()->listening(); }); // LCD set up, CA1 interrupt enabled
    b.lcd_until(1, "there", "Hi\nthere");
    CHECK_EQ(b.lcd(0), std::string("Hi              "));
    CHECK_EQ(b.lcd(1), std::string("there           ")); // Enter: the second line

    // Every printable character but '~' (an arrow in the LCD's ROM), 16 at a
    // time between Escapes (which clear the display).
    std::string all;
    for (int c = 0x20; c <= 0x7D; ++c)
        all += static_cast<char>(c);
    for (size_t at = 0; at < all.size(); at += 16)
    {
        const std::string chunk = all.substr(at, 16);
        b.lcd_until(0, chunk, "\x1b" + chunk);
        const std::string shown = b.lcd(0).substr(0, chunk.size());
        if (shown != chunk)
            std::printf("  typed '%s', LCD shows '%s'\n", chunk.c_str(), shown.c_str());
        CHECK_EQ(shown, chunk);
    }
}

TEST(monitor_over_the_serial_port)
{
    Board b = Board::from_file("eater.machine", "sermon");
    REQUIRE(b.ok());
    std::string out = b.until("#"); // the prompt
    CHECK_EQ(out, std::string("OOE TEST ROM (6551)\r#"));
    out = b.until("#", "M FF00\r");
    CHECK_EQ(out, std::string("M FF00\rFF00=D8\r#")); // the keys echoed, then the byte: CLD
    out = b.until("#", "w 300 12 34\rm 301\r");
    CHECK(out.find("0301=34") != std::string::npos);
    CHECK_EQ(b.machine->bus().peek(0x0300), 0x12);
    CHECK_EQ(b.machine->bus().peek(0x0301), 0x34);
}

TEST(blink_walks_port_b)
{
    Board b = Board::from_file("eater-lcd8.machine", "blink");
    REQUIRE(b.ok());
    std::vector<uint8_t> seen;
    b.machine->find_as<Via6522>("via")->listen([&](Via6522::Port port, uint8_t out, uint8_t) {
        if (port == Via6522::Port::B && seen.size() < 10)
            seen.push_back(out);
    });
    b.run_until([&] { return seen.size() == 10; });
    // DDRB first (ORB still 0), then one bit walking up, and round again.
    CHECK(seen == (std::vector<uint8_t>{0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x01}));
}

int main()
{
    return run_all();
}
