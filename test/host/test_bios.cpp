/**
 * @file test_bios.cpp
 * @brief The backplane BIOS (backplane/bios) on machines/backplane.machine.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The BIOS shadows itself from flash into RAM block 63, points W3 and VEC
 * at the copy and enters the Woz Monitor on the serial card's COM1. These run it
 * headless through the console the app uses, and check the boot from the
 * outside: the banner and prompt, the north bridge's registers as the
 * monitor reads them, a program run with R, the read-only copy, NMI back
 * into the monitor, and the /BOOTSEL boot from an image already in RAM.
 * Then the screen (video.s): the monitor on the video card's text layer,
 * typing and backspace, scrolling by DMA, and a machine with no card. And
 * the video demo (demo.s, C803R) on the video card (hw/video-rev2.md,
 * proposed): tiles, sprites, scroll, fade and the ripple, loaded through the
 * card's port, and back to the monitor's screen as it was on a key, the
 * BIOS's and Apple II mode's card memory untouched. And the USB keyboard (input.s): the monitor takes keys
 * from it, Pause/Break breaks in, and a USB key ends the demo. And Apple
 * II mode's way in (apple.s, C806R), with a stand-in for the owner's IIe
 * ROM: these tests never need Apple's. And the BIOS's recovery: Break (in
 * the demo, or inside the screen code) and BRK back into the monitor with the windows and the screen as the
 * BIOS keeps them, C800R from the flash again (or the RAM image after a
 * /BOOTSEL boot), the cursor kept on the screen whatever its zero page says,
 * and scrolling whole under a DMA burst limit. Break also stops the DMA (a
 * scroll mid-copy too), quiets the cards' interrupts (the VIA's, and a front-panel key
 * already pending, too) and finds the screen
 * from the ID bytes; the BIOS's copies leave CONTROL as they found it, give
 * up with no controller, and run with the master enable off (the demo's
 * too); C806R stops a program's DMA before its fills. And the boot splash
 * (splash.s): the card's logo, and on a revision 3 sound card its boot sound
 * (BOOTSOUND, sent on the vertical blank frame 0 begins on), the boot carrying
 * on behind them, and after 5 s the screen is back; C800R stops a program's
 * sound before it, and Break and the demo stop it early. On revision 3 Break and
 * the demo's end stop every sound on the card (a tune, a stream, paused or not,
 * and a beep: CTRL's RESET), dropping a half-written record; $C818's $A2 BEEP
 * and $A3 STOPALL wait for the card and its reply, with time-outs.
 *
 * The ROM is the OO-1 kit's, as oo-1 built it (cmake/roms.cmake), copied
 * into the build at configure; without it the suite skips.
 */

#include "harness.h"
#include "perf_ledger.h"
#include "test_support.h"

#include "backplane_bridge.h"
#include "console.h"
#include "console_card.h"
#include "machine.h"
#include "bus_cycle.h"
#include "serial_card.h"
#include "sound_card.h"
#include "usb_card.h"
#include "sound_card3.h"
#include "sound_fw.h"
#include "video_card.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    std::string read_file(const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    /// A label's address from the ld65 -Ln file ("al 00C862 .WOZMON"), or 0.
    unsigned label(const std::string &lbl, const std::string &name)
    {
        const size_t at = lbl.find(" ." + name + "\n");
        if (at == std::string::npos || at < 6)
            return 0;
        return static_cast<unsigned>(std::stoul(lbl.substr(at - 6, 6), nullptr, 16));
    }

    /// The kit's labels (bios.rom.lbl, beside the ROM).
    const std::string &bios_labels()
    {
        static const std::string lbl = read_file(EMU_BIOS_ROM ".lbl");
        return lbl;
    }

    /// The most any wait here takes before it gives up as a failure: never a time anything needs. A boot to the
    /// banner is about 2 million cycles; a wait that ends sooner ends when its condition holds.
    constexpr uint64_t LIMIT = 16'000'000;

    /// backplane.machine with the BIOS, its console and CPU, reset and ready.
    ///
    /// The waits (run_until(), until(), command(), type(), type_usb()) end on what the ROM does, never on a count
    /// of cycles: keys are offered one at a time, each once the last has been taken (COM1's receive FIFO, or the
    /// USB card's KEY strobe, empty again) and echoed (the CPU back in the monitor's key loop, input.s's GETKEY),
    /// and the monitor is done with a command when it is back in GETKEY with nothing waiting and everything it
    /// printed read. GETKEY's address is the kit's label (bios.rom.lbl).
    struct Board
    {
        /// `images` and `charsets`: a 16 KB IIe ROM file and a character set for ROM A's image and set n
        /// (MachineOptions::apple_roms and apple_charsets), as `apple_rom` and `apple_chars` give image 0.
        explicit Board(bool bootsel = false, bool video = true, std::vector<std::string> apple_rom = {},
                       std::string apple_chars = "", std::vector<std::string> without = {},
                       std::array<std::string, 4> images = {},
                       std::array<std::string, 4> charsets = {})
        {
            std::string text = read_file(EMU_MACHINE_DIR "/backplane.machine");
            if (!video)
                without.push_back("video");
            for (const std::string &card : without) // the machine without these cards
            {
                const size_t at = text.find("\n" + card + " ");
                if (at != std::string::npos)
                    text.erase(at + 1, text.find('\n', at + 1) - at);
            }
            if (bootsel)
            {
                const std::string line = "northbridge  backplane";
                const size_t at = text.find(line);
                if (at == std::string::npos)
                {
                    std::printf("  backplane.machine has no '%s' line\n", line.c_str());
                    return;
                }
                text.insert(at + line.size(), " bootsel");
            }
            MachineOptions opt;
            opt.rom_override = EMU_BIOS_ROM;
            // The clock starts on a second, not at the host's time: its ticks then fall at the same cycles
            // every run (a whole second of cycles apart), so a test that watches for one, or for none, can't
            // be caught by a tick landing at a moment of the host's choosing.
            opt.rtc_time = Ds3231::Time{2026, 10, 26, 12, 0, 0, 2}; // a Monday
            opt.apple_rom = std::move(apple_rom);
            opt.apple_chars = std::move(apple_chars);
            for (unsigned n = 0; n < 4; ++n)
            {
                if (!images[n].empty())
                    opt.apple_roms[n] = {images[n]};
                opt.apple_charsets[n] = charsets[n];
            }
            std::string error;
            machine = Machine::build(text, "backplane.machine", opt, error);
            if (machine)
                console = make_console(*machine, error);
            if (!console)
            {
                std::printf("  %s\n", error.c_str());
                return;
            }
            getkey = static_cast<uint16_t>(label(bios_labels(), "GETKEY"));
            if (!getkey)
            {
                std::printf("  no GETKEY in %s.lbl\n", EMU_BIOS_ROM);
                return;
            }
            if (SerialCard *serial = machine->find<SerialCard>())
                com1 = &serial->com(0);
            usb = machine->find<UsbCard>();
            cpu = std::make_unique<Cpu6502>(machine->bus(), Cpu6502::Model::W65C02S);
        }

        bool ok() const { return cpu != nullptr; }

        void reset()
        {
            machine->bus().reset();
            cpu->reset();
        }

        /// One instruction as the run loop takes it (Session's): an interrupt taken, Apple II mode's /RESET
        /// pulsed. Then, once 64 cycles have passed since the last (by elapsed cycles), the console served and
        /// what it printed added to `out`. @return whether it was served
        bool step(std::string &out)
        {
            if (on_step)
                on_step();
            cpu->step();
            if (machine->bus().irq())
                cpu->irq();
            if (machine->bus().take_reset()) // the run loop's job, as Session's: Apple II mode's /RESET
            {
                machine->bus().pulse_reset();
                cpu->reset();
            }
            if (cpu->cycles() - last_service < 64)
                return false;
            last_service = cpu->cycles();
            console->service();
            read(out);
            return true;
        }

        /// What the console has printed and not yet given, added to `out`.
        void read(std::string &out)
        {
            uint8_t ch = 0;
            while (console->output(ch))
                out += static_cast<char>(ch);
        }

        /// Run `cycles`, a span of the machine's time (what happens in it is the test's subject).
        /// @return what the console printed
        std::string run(uint64_t cycles)
        {
            std::string out;
            const uint64_t end = cpu->cycles() + cycles;
            while (cpu->cycles() < end)
                step(out);
            return out;
        }
        /// Run for `d` at the machine's clock, as run() does.
        std::string run(const Duration &d) { return run(cycles(d, *this)); }
        /// The CPU's clock (Machine::cpu_hz()): what the tests' durations are converted at.
        uint32_t cpu_hz() const { return machine->cpu_hz(); }

        /// The monitor waits for a key with none to take: the CPU at GETKEY, COM1's receive FIFO empty and the
        /// USB card's KEY strobe clear.
        bool waiting() const { return cpu->regs().pc == getkey && !key_unread(); }

        /// A key given to the machine that the CPU hasn't read yet (on COM1, or in the USB card's KEY).
        bool key_unread() const
        {
            return (com1 && (com1->peek(UartChannel::LSR) & UartChannel::LSR_DR)) ||
                   (usb && (usb->peek(UsbCard::KEY) & 0x80));
        }

        /// Run until `done()`, checked before each instruction once every one of `keys` has been given and the
        /// last taken, offering `keys` on the serial line one at a time: each once the last has been taken and
        /// echoed (the monitor waiting() again). What the console printed is added to `out`.
        /// @return whether `done()` came within `limit` cycles
        template <typename F> bool run_until(F done, uint64_t limit, const std::string &keys, std::string &out)
        {
            size_t next = 0;
            bool unread = false, echoed = true; // the last key given: not yet taken; taken, and the monitor back
            const uint64_t end = cpu->cycles() + limit;
            for (;;)
            {
                if (unread && !key_unread())
                    unread = false, echoed = false;
                if (!unread && !echoed && waiting())
                    echoed = true;
                if (next == keys.size() && !unread)
                {
                    read(out);
                    if (done())
                        return true;
                }
                if (cpu->cycles() >= end)
                    break;
                if (step(out) && next < keys.size() && !unread && echoed &&
                    console->key(static_cast<uint8_t>(keys[next])))
                {
                    ++next;
                    unread = true;
                }
            }
            if (next < keys.size() || unread)
                std::printf("  %zu of %zu keys taken\n", next - (unread ? 1 : 0), keys.size());
            return false;
        }
        template <typename F> bool run_until(F done, uint64_t limit = LIMIT, const std::string &keys = "")
        {
            std::string out;
            return run_until(done, limit, keys, out);
        }

        /// `keys` typed (as run_until() offers them), then run until the console has printed `text` and the monitor
        /// is waiting() again. Not within `limit` cycles: a failure, said with what came.
        /// @return what the console printed
        std::string until(const std::string &text, const std::string &keys = "", uint64_t limit = LIMIT)
        {
            std::string out;
            if (!run_until([&] { return out.find(text) != std::string::npos && waiting(); }, limit, keys, out))
                ::ooe::test::fail(__FILE__, __LINE__, "until: '" + text + "' and the monitor waiting for a key, " +
                                                          "not within " + std::to_string(limit) + " cycles; printed '" +
                                                          out + "'");
            return out;
        }

        /// A monitor command: `keys` typed, done when the monitor is waiting() again with what it printed read.
        /// Not within `limit` cycles: a failure. @return what the console printed
        std::string command(const std::string &keys, uint64_t limit = LIMIT)
        {
            std::string out;
            if (!run_until([&] { return waiting(); }, limit, keys, out))
                ::ooe::test::fail(__FILE__, __LINE__, "command '" + keys + "': the monitor not waiting for a key " +
                                                          "within " + std::to_string(limit) + " cycles; printed '" +
                                                          out + "'");
            return out;
        }

        /// `keys` typed, done once the last is taken (what it starts may never come back to the monitor).
        /// Not within `limit` cycles: a failure. @return what the console printed
        std::string type(const std::string &keys, uint64_t limit = LIMIT)
        {
            std::string out;
            if (!run_until([] { return true; }, limit, keys, out))
                ::ooe::test::fail(__FILE__, __LINE__, "type '" + keys + "': not taken within " +
                                                          std::to_string(limit) + " cycles");
            return out;
        }

        /// Type on the USB keyboard: each character's key down until the BIOS has taken it (KEY's strobe cleared),
        /// up, and the next once the monitor is waiting() again; after the last, once it is waiting() again too
        /// (its answer printed), or with `to_monitor` false only until the last is taken (it starts what doesn't
        /// come back). Letters, digits, space, '.', ':' and CR. Not within LIMIT: a failure.
        /// @return what the console printed
        std::string type_usb(const std::string &text, bool to_monitor = true)
        {
            std::string out;
            for (size_t i = 0; i < text.size(); ++i)
            {
                const char ch = text[i];
                uint8_t usage = 0;
                bool shift = false;
                if (ch >= 'A' && ch <= 'Z')
                    usage = static_cast<uint8_t>(0x04 + ch - 'A');
                else if (ch >= 'a' && ch <= 'z')
                    usage = static_cast<uint8_t>(0x04 + ch - 'a');
                else if (ch >= '1' && ch <= '9')
                    usage = static_cast<uint8_t>(0x1E + ch - '1');
                else if (ch == '0')
                    usage = 0x27;
                else if (ch == ' ')
                    usage = 0x2C;
                else if (ch == '.')
                    usage = 0x37;
                else if (ch == ':')
                    usage = 0x33, shift = true;
                else if (ch == '\r')
                    usage = 0x28;
                if (shift)
                    usb->key(0xE1, true);
                usb->key(usage, true);
                const bool taken = run_until([&] { return !key_unread(); }, LIMIT, "", out);
                usb->key(usage, false);
                if (shift)
                    usb->key(0xE1, false);
                const bool back = !taken || (!to_monitor && i + 1 == text.size()) ||
                                  run_until([&] { return waiting(); }, LIMIT, "", out);
                if (!taken || !back)
                {
                    ::ooe::test::fail(__FILE__, __LINE__, std::string("type_usb: '") + ch + "' " +
                                                              (taken ? "taken, the monitor not back" : "not taken") +
                                                              " within " + std::to_string(LIMIT) + " cycles");
                    break;
                }
            }
            return out;
        }

        const BackplaneBridge &bridge() const { return *machine->find_as<BackplaneBridge>("northbridge"); }

        /// The BIOS's text screen (video memory unit 8), row by row, trailing blanks dropped.
        std::string row(unsigned r) const
        {
            std::string t;
            for (unsigned c = 0; c < 80; ++c)
                t += static_cast<char>(machine->bus().peek_physical(SCREEN + r * 160 + c * 2));
            return t.substr(0, t.find_last_not_of(' ') + 1);
        }
        uint8_t attr(unsigned r, unsigned c) const { return machine->bus().peek_physical(SCREEN + r * 160 + c * 2 + 1); }
        /// The row holding `text`, or -1.
        int find_row(const std::string &text) const
        {
            for (unsigned r = 0; r < 30; ++r)
                if (row(r) == text)
                    return static_cast<int>(r);
            return -1;
        }

        static constexpr uint32_t SCREEN = 0x82000;

        /// Called by step() before each instruction, if set.
        std::function<void()> on_step;
        std::unique_ptr<Machine> machine;
        std::unique_ptr<Console> console;
        std::unique_ptr<Cpu6502> cpu;
        UartChannel *com1{nullptr};
        UsbCard *usb{nullptr};
        uint16_t getkey{0}; ///< the monitor's key loop (input.s's GETKEY)
        /// The cycle count at the console's last service: step() serves it once 64 cycles have passed since,
        /// whatever the count's phase. 64 back from 0 (modulo 2^64), so the first instruction serves it.
        uint64_t last_service{~uint64_t{63}};
    };

    constexpr Duration SPLASH_TIME = ms(5'100); // the boot splash's 5 s (300 frames), and 0.1 s
    const std::string GREETING = "\rBACKPLANE BIOS 0.26\r\\\r";

    /// The card's two-byte register at `offset`, low byte first.
    unsigned reg16(const VideoCard &card, unsigned offset)
    {
        return card.peek(offset) | unsigned{card.peek(offset + 1)} << 8;
    }

    std::string hex(unsigned v)
    {
        char buf[3];
        std::snprintf(buf, sizeof buf, "%02X", v & 0xFF);
        return buf;
    }

    bool has(const std::string &out, const char *want)
    {
        if (out.find(want) != std::string::npos)
            return true;
        std::printf("  wanted '%s' in '%s'\n", want, out.c_str());
        return false;
    }
} // namespace

TEST(boots_from_flash_into_the_monitor)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    CHECK_EQ(b.cpu->regs().pc, 0xC800);
    CHECK_EQ(b.until(GREETING), GREETING);
    CHECK_EQ(b.bridge().window(2), 0x02);  // W2 put back
    CHECK_EQ(b.bridge().window(3), 0x7F);  // RAM block 63, read-only
    CHECK_EQ(b.bridge().vec(), 0x7F);
    // The copy in RAM D matches the flash it came from.
    const std::string flash = read_file(EMU_BIOS_ROM);
    REQUIRE(flash.size() == 0x80000u);
    Device *ram_d = b.machine->find("ram_d");
    REQUIRE(ram_d != nullptr);
    size_t differ = 0;
    for (uint32_t a = 0x0800; a < 0x4000; ++a)
        differ += ram_d->peek(0x3C000 + a) != static_cast<uint8_t>(flash[0x7C000 + a]);
    CHECK_EQ(differ, size_t{0});
}

TEST(monitor_reads_the_north_bridge_and_runs_programs)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    std::string out = b.command("C680.C684\r");
    CHECK(has(out, "C680: 00 01 02 7F 7F"));
    out = b.command("FFFC.FFFD\r");
    CHECK(has(out, "FFFC: 00 C8"));
    // LDA #'A'; JSR ECHO; JMP WOZMON: the BIOS's own routines, from RAM.
    const std::string lbl = read_file(EMU_BIOS_ROM ".lbl");
    const unsigned echo = label(lbl, "ECHO"), wozmon = label(lbl, "WOZMON");
    REQUIRE(echo >= 0xC800 && wozmon >= 0xC800);
    b.command("300: A9 41 20 " + hex(echo) + " " + hex(echo >> 8) + " 4C " + hex(wozmon) + " " + hex(wozmon >> 8) +
              "\r");
    out = b.command("300R\r");
    CHECK(has(out, "0300: A9A\\\r"));
}

TEST(the_shadow_copy_is_read_only)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const uint8_t before = b.machine->bus().peek(0xD000);
    b.command("D000: 55\r");
    CHECK_EQ(b.machine->bus().peek(0xD000), before);
    b.command("C686: 00\r");               // STATUS is read-only too
    CHECK(b.machine->bus().peek(0xC686) & BackplaneBridge::STATUS_POWER_ON);
}

TEST(nmi_enters_the_monitor)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);                     // the prompt: DTR is on (keys before it wait, as on a serial line)
    b.command("300: 80 FE\r");             // BRA * : a program that never returns
    CHECK(b.run_until([&] { return b.cpu->regs().pc == 0x0300; }, LIMIT, "300R\r"));
    CHECK_EQ(b.cpu->regs().pc & 0xFFF0, 0x0300);
    b.cpu->nmi();
    b.until("\\\r"); // the prompt
    CHECK(has(b.command("C683\r"), "C683: 7F"));
}

TEST(bootsel_boots_the_same_image_from_ram)
{
    // As the bus spy would: the image in RAM block 63, /BOOTSEL held, flash erased.
    Board b(true);
    REQUIRE(b.ok());
    const std::string flash = read_file(EMU_BIOS_ROM);
    Device *ram_d = b.machine->find("ram_d");
    Device *rom_a = b.machine->find("rom_a");
    REQUIRE(ram_d != nullptr && rom_a != nullptr && flash.size() == 0x80000u);
    for (uint32_t a = 0; a < 0x4000; ++a)
    {
        ram_d->poke(0x3C000 + a, static_cast<uint8_t>(flash[0x7C000 + a]));
        rom_a->poke(0x7C000 + a, 0xFF);
    }
    b.reset();
    CHECK_EQ(b.bridge().window(3), 0x3F);
    CHECK_EQ(b.until(GREETING), GREETING);
    CHECK_EQ(b.bridge().window(3), 0x7F);
    CHECK(has(b.command("C686\r"), "C686: 43"));   // revision 4, power-on, BOOTSEL
}

TEST(the_monitor_is_on_the_vga_screen_in_the_vga_font)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    CHECK_EQ(b.until(GREETING), GREETING); // the serial line is unchanged
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card != nullptr);
    CHECK_EQ(card->peek(VideoCard::CTRL), 0x03);
    const uint8_t l0 = VideoCard::LAYER0;
    CHECK_EQ(card->peek(l0 + VideoCard::CONFIG), 0x80); // text 80x30, blink
    CHECK_EQ(reg16(*card, l0 + VideoCard::Rev2::MAPBASE), 0x0020); // card $2000
    CHECK_EQ(reg16(*card, l0 + VideoCard::Rev2::TILEBASE), 0x0004); // card $0400
    CHECK_EQ(b.row(0), std::string(""));
    CHECK_EQ(b.row(1), std::string("BACKPLANE BIOS 0.26"));
    CHECK_EQ(b.row(2), std::string("\\"));
    CHECK_EQ(b.row(3), std::string("_"));  // the cursor...
    CHECK_EQ(b.attr(3, 0), 0x87);          // ...blinking
    CHECK_EQ(b.attr(1, 0), 0x07);
    CHECK_EQ(b.attr(29, 79), 0x07);        // the whole screen was cleared
    // The font came from flash block 30, the palette is the CGA's.
    const std::string flash = read_file(EMU_BIOS_ROM);
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x1000; ++i)
        differ += b.machine->bus().peek_physical(0x80400 + i) != static_cast<uint8_t>(flash[0x78000 + i]);
    CHECK_EQ(differ, size_t{0});
    CHECK_EQ(b.machine->bus().peek_physical(0x8000E), 0xAA); // entry 7: $AAA
    CHECK_EQ(b.machine->bus().peek_physical(0x8000F), 0x0A);
    // The boot splash (splash.s) covers it for 5 s, then the card shows its layers by itself.
    CHECK(card->splash_frame() >= 0);
    b.run(SPLASH_TIME);
    CHECK_EQ(card->splash_frame(), -1);
    CHECK_EQ(card->peek(VideoCard::SPLASH), 0x00);
    // And the card draws it: the B of BACKPLANE, row 1, column 0, pixel for pixel.
    const uint32_t fg = VideoCard::rgba(0xAAA), bg = VideoCard::rgba(0x000);
    size_t wrong = 0;
    for (unsigned y = 0; y < 16; ++y)
        for (unsigned x = 0; x < 8; ++x)
        {
            const bool on = (static_cast<uint8_t>(flash[0x78000 + 'B' * 16 + y]) >> (7 - x)) & 1;
            wrong += card->frame()[(16 + y) * 640 + x] != (on ? fg : bg);
        }
    CHECK_EQ(wrong, size_t{0});
}

TEST(typing_shows_on_the_screen_and_backspace_takes_it_back)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C680.C684\r");
    CHECK(b.find_row("C680.C684") >= 0);
    CHECK(b.find_row("C680: 00 01 02 7F 7F") > b.find_row("C680.C684"));
    b.command("12\b3");
    CHECK_EQ(b.row(static_cast<unsigned>(b.find_row("C680: 00 01 02 7F 7F") + 1)), std::string("13_"));
}

TEST(the_screen_scrolls_by_dma_and_keeps_its_colours)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const std::string full(80, '1');       // a whole row: the scroll must copy row 29's last cell too
    std::string keys;
    for (int i = 0; i < 16; ++i)           // three rows each (the line, a blank, the answer): past 30
    {
        keys += "FFFC.FFFD\r";
        if (i == 11)                       // the screen is full: typed on the bottom row, its own wrap
            keys += full + "\r";          // scrolls it, then 4 more commands carry it up 12 rows
    }
    b.command(keys);
    CHECK(b.find_row(full) >= 0);          // scrolled up many times, still whole
    CHECK_EQ(b.find_row("BACKPLANE BIOS 0.26"), -1); // scrolled off the top
    CHECK_EQ(b.row(29), std::string("_"));
    CHECK_EQ(b.row(28), std::string("FFFC: 00 C8"));
    CHECK_EQ(b.row(27), std::string(""));
    CHECK_EQ(b.row(26), std::string("FFFC.FFFD"));
    size_t odd = 0;
    for (unsigned r = 0; r < 30; ++r)
        for (unsigned c = 0; c < 80; ++c)
            odd += b.attr(r, c) != (r == 29 && c == 0 ? 0x87 : 0x07);
    CHECK_EQ(odd, size_t{0});
}

TEST(without_a_video_card_the_bios_still_runs_the_monitor)
{
    Board b(false, false);
    REQUIRE(b.ok());
    REQUIRE(b.machine->find<VideoCard>() == nullptr);
    b.reset();
    CHECK_EQ(b.until(GREETING), GREETING);
    CHECK(has(b.command("C680.C684\r"), "C680: 00 01 02 7F 7F"));
}

namespace
{
    constexpr Duration FRAME = video_frames(1); // a video frame

    /// What the card shows now, as distinct colours.
    size_t colours(const VideoCard &card)
    {
        std::vector<uint32_t> seen;
        for (size_t i = 0; i < size_t{640} * 480; i += 7)
            if (std::find(seen.begin(), seen.end(), card.frame()[i]) == seen.end())
                seen.push_back(card.frame()[i]);
        return seen.size();
    }

    // The demo (demo.s) on the video card: where it puts things in card memory, the programs' region.
    constexpr uint32_t DEMO_PAL = 0x040000, DEMO_FONT = 0x040400, DEMO_TEXT1 = 0x041400, DEMO_TEXT2 = 0x041E00;
    constexpr uint32_t DEMO_TILES = 0x043000, DEMO_MAP = 0x044000, DEMO_BALL = 0x045000, DEMO_SPR = 0x045100;
    constexpr uint32_t DEMO_RIPPLE = 0x050000, RIPPLE_SIZE = 0xF000; // 16 bitmaps of 256 x 240
    constexpr uint8_t CONFIG_TILES = 0x22, CONFIG_RIPPLE = 0x03;     // a 64-wide tile map; bitmap 256

    /// Flash bytes of the demo's block (29) from CPU address `at` (as W1 shows it), `n` of them.
    std::string demo_flash(unsigned at, size_t n)
    {
        static const std::string flash = read_file(EMU_BIOS_ROM);
        return flash.substr(29 * 0x4000 + (at - 0x4000), n);
    }

    std::string card_bytes(const VideoCard &card, uint32_t at, size_t n)
    {
        std::string out;
        for (size_t i = 0; i < n; ++i)
            out += static_cast<char>(card.card_peek(static_cast<uint32_t>(at + i)));
        return out;
    }

    /// Start the demo by C803R and wait for its first frame. `at_entry` runs as the CPU reaches DEMO_MAIN. Typed
    /// on the serial line, or the USB keyboard if `usb`.
    void start_demo(Board &b, bool usb = false, const std::function<void()> &at_entry = {})
    {
        const unsigned main = label(bios_labels(), "DEMO_MAIN");
        bool entered = false;
        b.on_step = [&] {
            if (!entered && b.cpu->regs().pc == main && b.bridge().window(1) == 0xDD)
            {
                entered = true;
                if (at_entry)
                    at_entry();
            }
        };
        std::string out = usb ? b.type_usb("C803R\r", false) : b.type("C803R\r");
        const VideoCard &card = *b.machine->find<VideoCard>();
        for (int f = 0; f < 60 && card.peek(VideoCard::CTRL) != 0x0F; ++f)
            out += b.run(FRAME);
        b.on_step = nullptr;
        CHECK(out.find("C803: 4C\\") == std::string::npos); // C803 took the card
        CHECK(entered);
    }

    /// Run the demo on until its fade is done (the palette's entry 15, the caption's white, at $FFF: the fade's
    /// last level), stopping at the top of its next frame (demo.s's FRAME), between the frame's copies.
    /// @return whether it came
    bool past_fade(Board &b)
    {
        const unsigned frame = label(bios_labels(), "FRAME");
        const VideoCard &card = *b.machine->find<VideoCard>();
        return frame && b.run_until([&] {
            return card.card_peek(DEMO_PAL + 2 * 15) == 0xFF && card.card_peek(DEMO_PAL + 2 * 15 + 1) == 0x0F &&
                   b.cpu->regs().pc == frame && b.bridge().window(1) == 0xDD;
        });
    }

    /// The BIOS's text screen's registers, as Break and the demo's end leave them (VSCREEN: the
    /// card memory layout of hw/video-rev2.md, the font at $000400 and the text at $002000).
    void check_text_screen_registers(const VideoCard &card)
    {
        const uint8_t l0 = VideoCard::LAYER0, l1 = VideoCard::LAYER1;
        using R2 = VideoCard::Rev2;
        CHECK_EQ(card.peek(VideoCard::CTRL), 0x03);
        CHECK_EQ(reg16(card, R2::PALBASE), 0u);
        CHECK_EQ(reg16(card, R2::SPRBASE), 0u);
        CHECK_EQ(card.peek(l0 + VideoCard::CONFIG), 0x80);
        CHECK_EQ(reg16(card, l0 + R2::MAPBASE), 0x0020u);
        CHECK_EQ(reg16(card, l0 + R2::TILEBASE), 0x0004u);
        CHECK_EQ(reg16(card, l0 + R2::HSCROLL), 0u);
        CHECK_EQ(card.peek(l1 + VideoCard::CONFIG), 0);
    }
} // namespace

namespace
{
    /// The sound card (revision 3, the device, sound_card3.h) on a Board, and its firmware.
    SoundCard3 &dev(Board &b) { return *b.machine->find<SoundCard3>(); }
    SoundFw &fw(Board &b) { return b.machine->find<SoundCard3>()->firmware(); }

    /// A command record written to CMD from the host's side, as a bare-metal program writes one.
    void record(Board &b, uint8_t cmd, uint8_t tag, const std::vector<uint8_t> &params = {})
    {
        dev(b).write(SoundCard3::CMD, cmd);
        dev(b).write(SoundCard3::CMD, static_cast<uint8_t>(params.size()));
        dev(b).write(SoundCard3::CMD, tag);
        for (const uint8_t p : params)
            dev(b).write(SoundCard3::CMD, p);
    }

    /// Every record waiting in EVT, read and dropped.
    void drain(Board &b)
    {
        while (dev(b).peek(SoundCard3::EVTLEN))
            dev(b).read(SoundCard3::EVT);
    }

    /// The tags of the REPLYs waiting in EVT, in order (every record read).
    std::vector<uint8_t> replies(Board &b)
    {
        std::vector<uint8_t> tags;
        while (dev(b).peek(SoundCard3::EVTLEN))
        {
            const uint8_t kind = dev(b).read(SoundCard3::EVT), n = dev(b).read(SoundCard3::EVT);
            for (unsigned i = 0; i < n; ++i)
            {
                const uint8_t x = dev(b).read(SoundCard3::EVT);
                if (i == 0 && kind == SoundFw::EV_REPLY)
                    tags.push_back(x);
            }
        }
        return tags;
    }

    /// Run until the card has put a record of `kind` for `tag` (a REPLY's tag, an event's object) in EVT, reading
    /// EVT as records come (every other record read and dropped). Not within `limit` cycles: a failure.
    /// @return its body after the tag (a REPLY's status and results), or nothing
    std::optional<std::vector<uint8_t>> evt_for(Board &b, uint8_t kind, uint8_t tag, uint64_t limit = LIMIT)
    {
        std::optional<std::vector<uint8_t>> got;
        b.run_until(
            [&] {
                while (!got && dev(b).peek(SoundCard3::EVTLEN))
                {
                    const uint8_t k = dev(b).read(SoundCard3::EVT), n = dev(b).read(SoundCard3::EVT);
                    std::vector<uint8_t> body;
                    for (unsigned i = 0; i < n; ++i)
                        body.push_back(dev(b).read(SoundCard3::EVT));
                    if (k == kind && !body.empty() && body[0] == tag)
                        got.emplace(body.begin() + 1, body.end());
                }
                return got.has_value();
            },
            limit);
        if (!got)
            ::ooe::test::fail(__FILE__, __LINE__, "no record $" + hex(kind) + " for tag $" + hex(tag) + " within " +
                                                      std::to_string(limit) + " cycles");
        return got;
    }

    /// The card's REPLY for `tag`, waited for as evt_for() does: its status and results, or nothing.
    std::optional<std::vector<uint8_t>> replied(Board &b, uint8_t tag) { return evt_for(b, SoundFw::EV_REPLY, tag); }

    /// A command's REPLY from the host's side: the record, then its status and results once it comes (every other
    /// record read and dropped); empty with none.
    std::vector<uint8_t> ask(Board &b, uint8_t cmd, uint8_t tag, const std::vector<uint8_t> &params = {})
    {
        drain(b);
        record(b, cmd, tag, params);
        return replied(b, tag).value_or(std::vector<uint8_t>{});
    }

    /// A PSID whose init gates a sawtooth on voice 1 at full volume and whose play does nothing.
    std::vector<uint8_t> saw_psid()
    {
        std::vector<uint8_t> t(0x7C, 0);
        t[0] = 'P', t[1] = 'S', t[2] = 'I', t[3] = 'D', t[5] = 2, t[7] = 0x7C;
        t[0x08] = 0x10, t[0x0A] = 0x10, t[0x0C] = 0x10, t[0x0D] = 0x15, t[0x0F] = 1, t[0x11] = 1, t[0x77] = 0x14;
        const std::vector<uint8_t> code = {0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0xA9, 0x20, 0x8D, 0x01, 0xD4, 0xA9,
                                           0xF0, 0x8D, 0x06, 0xD4, 0xA9, 0x21, 0x8D, 0x04, 0xD4, 0x60, 0x60};
        t.insert(t.end(), code.begin(), code.end());
        return t;
    }

    /// Every kind of sound started on the card from the host's side, loud: a tune (tune slot 0), a raw stream (8 kHz
    /// 8-bit mono, 64 KB of a full-scale square: 8 s), and a beep (1 kHz, 60 s). The tap on, emptied.
    void start_everything(Board &b)
    {
        const std::vector<uint8_t> tune = saw_psid();
        record(b, SoundFw::TUNE_LOAD, 1, {0, static_cast<uint8_t>(tune.size()), 0, 0});
        replied(b, 1);                                         // its transfer open
        for (const uint8_t x : tune)
            dev(b).write(SoundCard3::DATA, x);
        evt_for(b, SoundFw::EV_XFERDONE, 1);                   // the tune in
        record(b, SoundFw::TUNE_PLAY, 2, {0, 0, 0, 0, 0, 0, 0, 0, 0});
        record(b, SoundFw::STREAM_OPEN, 3, {0, 0, 0x40, 0x1F, 0, 0, 0, 0, 0, 0}); // 8,000 Hz
        record(b, SoundFw::STREAM_DATA, 4, {0, 0x00, 0x00, 0x01});                 // 65,536 bytes
        replied(b, 4);                                         // the chunk's transfer open
        for (unsigned i = 0; i < 0x10000; ++i)
            dev(b).write(SoundCard3::DATA, i & 8 ? 0xFF : 0x00);
        record(b, SoundFw::BEEP, 5, {0xE8, 0x03, 0x60, 0xEA, 0}); // 1,000 Hz, 60,000 ms
        CHECK(b.run_until([&] { // every record answered: the tune, the stream and the beep under way
            return fw(b).tune_playing() && fw(b).stream_state(0) == SoundFw::S_PLAYING && fw(b).beeping();
        }));
        drain(b);
        dev(b).set_tap(true);
        dev(b).take_tap();
    }

    /// Whether anything at all plays on the card: the tune, the stream, the beep, the boot sound.
    bool any_sound(Board &b)
    {
        return fw(b).tune_playing() || fw(b).stream_state(0) == SoundFw::S_PLAYING || fw(b).beeping() ||
               fw(b).boot_sound_playing();
    }

    /// The tap's loudest sample, either channel, of what the card made since the last take.
    int loudest_tap(Board &b)
    {
        int most = 0;
        for (const int16_t s : dev(b).take_tap())
            most = std::max(most, std::abs(static_cast<int>(s)));
        return most;
    }

    /// After a QUIET on revision 3 (CTRL's RESET), called at the monitor's prompt that follows it: nothing plays,
    /// IEN 0 (the host's /IRQ high), and from two frames on the card's output is silent (under 1e-3 of full scale).
    ///
    /// The two frames are a span whose time is the subject (kind 1), not a wait for something: QUIET stops every
    /// sound at once, and what is left is the SIDs' output settling after the reset, a smooth decay with nothing
    /// playing. Measured from Break's prompt, the loudest sample of each quarter frame: 176, 116, 76, 50, 33, 22, 14,
    /// 9, 6, 4, 3, 2, 1, 1, 0, 0, under 33 about 1.25 frames after QUIET. Two frames give it that and some to spare;
    /// a sound left playing would still be loud after them.
    void check_quiet(Board &b)
    {
        CHECK(!any_sound(b));
        CHECK_EQ(dev(b).peek(SoundCard3::IEN), 0);
        CHECK(!b.machine->bus().irq());
        b.run(video_frames(2)); // the settling: from the prompt, two frames
        dev(b).take_tap();
        b.run(video_frames(10));
        const int after = loudest_tap(b);
        std::printf("    after: the loudest sample %d\n", after);
        CHECK(after < 33);
    }

    /// Run until the video card's next vertical blank (its frame count up by one), where it latches what was written
    /// to it (SPLASH off: the layers from the frame after). @return whether it came
    bool next_vblank(Board &b)
    {
        const VideoCard &card = *b.machine->find<VideoCard>();
        const uint64_t f = card.frames();
        return b.run_until([&] { return card.frames() > f; });
    }

    /// Boot, then end the splash and its boot sound with a first Break rather than waiting out its 5 s (under ASan
    /// about 50 s of host time a boot): QUIET takes the splash off (gone at the card's next vertical blank) and stops
    /// the sound, and the monitor is at its prompt. The Break a case tests comes after, so it is QUIET's second run.
    bool boot_past_splash(Board &b)
    {
        b.reset();
        b.until(GREETING);
        b.cpu->nmi();
        const bool prompt = has(b.until("\\"), "\\");
        const bool quiet = !b.machine->find<SoundCard3>() || !fw(b).boot_sound_playing();
        return prompt && next_vblank(b) && b.machine->find<VideoCard>()->splash_frame() == -1 && quiet;
    }

    /// The first record written to CMD: the splash's frame and the video card's STATUS at its first byte, and the
    /// bytes written in all.
    struct CmdWatch : CycleObserver
    {
        const VideoCard *card{nullptr};
        unsigned bytes{0};
        uint8_t first{0};
        int frame{-2};
        bool blank{false};
        void on_cycle(const BusCycle &c) override
        {
            if (!c.write || c.dma || c.addr != 0xC500 + SoundCard3::CMD)
                return;
            if (bytes++ == 0)
            {
                first = c.data;
                frame = card->splash_frame();
                blank = card->peek(VideoCard::STATUS) & VideoCard::IN_VBLANK;
            }
        }
    };
} // namespace

TEST(the_splash_sends_bootsound_at_frame_0_s_blank)
{
    // On revision 3 (hw/design.md, "Boot, reset and Apple II mode") the splash sends one record,
    // BOOTSOUND, on the vertical blank its frame 0 begins on, once the card is READY: the firmware plays the boot
    // sound from its flash (the sequence's start, the engine, heard), the boot doesn't wait for it, and after 5 s
    // the monitor has the screen and the sound is over. Must fail with BOOTSOUND sent before the blank.
    Board b;
    REQUIRE(b.ok());
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card != nullptr);
    REQUIRE(b.machine->find<SoundCard3>() != nullptr);
    REQUIRE(dev(b).peek(SoundCard3::ID_REG) == 0xA3);
    dev(b).set_tap(true);
    CmdWatch watch;
    watch.card = card;
    b.cpu->set_observer(&watch);
    b.reset();
    for (unsigned i = 0; i < 2'000 && card->splash_frame() < 0; ++i)
        b.run(1'000);
    CHECK(b.run_until([&] { return watch.bytes >= 3 && fw(b).boot_sound_playing(); })); // sent, and the card on it
    CHECK_EQ(watch.first, SoundFw::BOOTSOUND);
    CHECK_EQ(watch.frame, 0);  // frame 0 had begun ...
    CHECK(watch.blank);        // ... on its vertical blank
    CHECK(fw(b).boot_sound_playing());
    CHECK_EQ(b.until(GREETING), GREETING); // the boot doesn't wait for it
    b.cpu->set_observer(nullptr);
    std::printf("  the first CMD byte $%02X at splash frame %d, %s the blank; %u bytes\n", watch.first, watch.frame,
                watch.blank ? "in" : "outside", watch.bytes);
    CHECK_EQ(watch.bytes, 3u); // one record, n 0, and none after it through the boot
    b.run(video_frames(60));
    CHECK(card->splash_frame() > 60);
    CHECK(fw(b).boot_sound_playing());
    const int engine = loudest_tap(b); // the first second: the engine, heard
    std::printf("  the first second's loudest sample %d\n", engine);
    CHECK(engine > 300);
    b.run(SPLASH_TIME);
    CHECK_EQ(card->splash_frame(), -1); // and both over: the monitor's screen
    CHECK(!fw(b).boot_sound_playing());
    CHECK_EQ(b.row(1), std::string("BACKPLANE BIOS 0.26"));
}

TEST(c800_stops_a_program_s_sound_before_the_splash_plays)
{
    // A program left a sound playing (a 60 s beep) and the monitor's C800R boots again: the splash's CTRL RESET stops
    // it before BOOTSOUND (C800R runs no QUIET). Must fail with the splash's strobe left out (the beep plays on).
    Board b;
    REQUIRE(b.ok());
    REQUIRE(boot_past_splash(b));
    record(b, SoundFw::BEEP, 1, {0xE8, 0x03, 0x60, 0xEA, 0}); // 1,000 Hz, 60,000 ms
    REQUIRE(b.run_until([&] { return fw(b).beeping(); }));
    CHECK(has(b.until(GREETING, "C800R\r"), GREETING.c_str()));
    CHECK(!fw(b).beeping());
    CHECK(fw(b).boot_sound_playing()); // and the boot sound plays again
}

TEST(break_during_the_boot_splash_stops_it_and_its_sound)
{
    Board b;
    REQUIRE(b.ok());
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card != nullptr);
    b.reset();
    b.until(GREETING);
    CHECK(card->splash_frame() >= 0);
    CHECK(fw(b).boot_sound_playing()); // the splash's sound plays
    dev(b).set_tap(true);
    b.cpu->nmi();
    b.until("\\"); // the prompt: QUIET took the splash off on the way...
    CHECK(next_vblank(b));
    CHECK_EQ(card->splash_frame(), -1); // ...and the card drops it at its next vertical blank
    check_quiet(b);
}

TEST(break_stops_every_sound_on_the_card)
{
    // QUIET on revision 3 is one write, CTRL's RESET (the owner's answer 7): a tune, a stream and a beep all playing,
    // and after Break nothing at the tap. Must fail with QUIET's write left out.
    Board b;
    REQUIRE(b.ok());
    REQUIRE(boot_past_splash(b));
    start_everything(b);
    b.run(video_frames(10));
    CHECK(fw(b).tune_playing());
    CHECK_EQ(fw(b).stream_state(0), SoundFw::S_PLAYING);
    CHECK(fw(b).beeping());
    const int before = loudest_tap(b);
    std::printf("    before: the loudest sample %d\n", before);
    CHECK(before > 1'000); // loud: the check after can tell
    b.cpu->nmi();
    b.until("\\"); // the prompt: QUIET ran on the way
    check_quiet(b);
    CHECK(has(b.command("C680.C684\r"), "C680: 00 01 02 7F 7F")); // and the monitor works
}

TEST(the_demos_end_stops_every_sound_on_the_card)
{
    // The demo ends through BREAK, so through QUIET too.
    Board b;
    REQUIRE(b.ok());
    REQUIRE(boot_past_splash(b));
    start_demo(b);
    REQUIRE(b.machine->find<VideoCard>()->peek(VideoCard::CTRL) == 0x0F);
    start_everything(b);
    b.run(video_frames(5));
    CHECK(any_sound(b));
    CHECK(loudest_tap(b) > 1'000);
    b.until("\\", "X"); // a key: the monitor's prompt again
    check_quiet(b);
}

TEST(break_stops_a_paused_stream_and_drops_a_half_written_record)
{
    // A stream paused stops (flushed) as a playing one does; and a record a program had half written when Break came
    // is dropped by the RESET, so the next record parses and is answered.
    Board b;
    REQUIRE(b.ok());
    REQUIRE(boot_past_splash(b));
    start_everything(b);
    REQUIRE(b.run_until([&] { return fw(b).stream_state(0) == SoundFw::S_PLAYING; }));
    REQUIRE(ask(b, SoundFw::STREAM_PAUSE, 6, {0}) == std::vector<uint8_t>{0});
    // (The firmware pauses the stream as it handles the record, before its REPLY: STATUS says so at once.)
    const std::vector<uint8_t> st = ask(b, SoundFw::STREAM_STATUS, 7, {0});
    REQUIRE(st.size() > 1);
    REQUIRE(st[1] == SoundFw::S_PAUSED); // (+0 the status, +1 the state)
    dev(b).write(SoundCard3::CMD, SoundFw::EVENTS); // EVENTS, n 1: its tag and mask never come
    dev(b).write(SoundCard3::CMD, 1);
    b.cpu->nmi();
    b.until("\\"); // the prompt: QUIET ran on the way
    check_quiet(b);
    const std::vector<uint8_t> after = ask(b, SoundFw::STREAM_STATUS, 8, {0});
    REQUIRE(after.size() > 1);
    CHECK(after[1] != SoundFw::S_PAUSED); // flushed: no longer paused
    record(b, SoundFw::NOP, 7);
    CHECK(b.run_until([&] { return dev(b).peek(SoundCard3::EVTLEN) != 0; })); // a record answered: the NOP's, alone
    CHECK(replies(b) == std::vector<uint8_t>{7});
    CHECK_EQ(dev(b).peek(SoundCard3::ERROR), 0);
}

TEST(the_demo_runs_from_c803_tiles_sprites_scroll_and_fade)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card != nullptr);
    start_demo(b);
    REQUIRE(past_fade(b));                             // past the fade
    using R2 = VideoCard::Rev2;
    const uint8_t l0 = VideoCard::LAYER0, l1 = VideoCard::LAYER1;
    CHECK_EQ(card->peek(VideoCard::CTRL), 0x0F); // display, both layers, sprites
    CHECK_EQ(card->peek(l0 + VideoCard::CONFIG), CONFIG_TILES);
    CHECK_EQ(card->peek(l1 + VideoCard::CONFIG), 0x01); // the caption, text 40x30
    CHECK_EQ(reg16(*card, R2::PALBASE), DEMO_PAL / 256);
    CHECK_EQ(reg16(*card, R2::SPRBASE), DEMO_SPR / 256);
    CHECK_EQ(reg16(*card, l0 + R2::MAPBASE), DEMO_MAP / 256);
    CHECK_EQ(reg16(*card, l0 + R2::TILEBASE), DEMO_TILES / 256);
    CHECK_EQ(reg16(*card, l1 + R2::MAPBASE), DEMO_TEXT1 / 256);
    CHECK_EQ(reg16(*card, l1 + R2::TILEBASE), DEMO_FONT / 256);
    CHECK_EQ(b.bridge().window(1), 0xDD);        // flash block 29, read-only, at $4000
    // Loaded through the port: the graphics as flash has them, and the font from block 30.
    const std::string &lbl = bios_labels();
    CHECK(card_bytes(*card, DEMO_TILES, 512) == demo_flash(label(lbl, "TILES"), 512));
    CHECK(card_bytes(*card, DEMO_MAP, 4096) == demo_flash(label(lbl, "MAP"), 4096));
    CHECK(card_bytes(*card, DEMO_BALL, 128) == demo_flash(label(lbl, "BALL"), 128));
    CHECK(card_bytes(*card, DEMO_FONT, 4096) == read_file(EMU_BIOS_ROM).substr(30 * 0x4000, 4096));
    std::string caption;
    for (unsigned c = 1; c < 39; ++c)
        caption += static_cast<char>(card->card_peek(DEMO_TEXT1 + (1 * 40 + c) * 2));
    CHECK_EQ(caption, std::string("OO-1 VIDEO CARD 2: TILES, SPRITES, DMA"));
    // The palette faded all the way in: the caption's white is $FFF.
    CHECK_EQ(card->card_peek(DEMO_PAL + 2 * 15), 0xFF);
    CHECK_EQ(card->card_peek(DEMO_PAL + 2 * 15 + 1), 0x0F);
    CHECK(colours(*card) >= 12);                 // sky, hills, bricks, stars, balls, caption
    // The table the port's DMA keeps: 12 balls between the layers, the ball's image at unit $0450, and they move.
    auto ball0 = [&]() -> unsigned { return unsigned{card->card_peek(DEMO_SPR + 2)} | unsigned{card->card_peek(DEMO_SPR + 4)} << 16; };
    CHECK_EQ(card->card_peek(DEMO_SPR + 11 * 8 + 0), 0x50);
    CHECK_EQ(card->card_peek(DEMO_SPR + 11 * 8 + 1), 0x04);
    CHECK_EQ(card->card_peek(DEMO_SPR + 11 * 8 + 6), 0x18); // the 12th: depth 2, group 1
    CHECK_EQ(card->card_peek(DEMO_SPR + 12 * 8 + 6), 0x00); // no 13th
    CHECK_EQ(card->peek(R2::PCTL), 0);           // DRQ off between the copies
    const unsigned at = ball0(), scroll = card->peek(l0 + R2::HSCROLL);
    b.run(video_frames(10));
    CHECK_NE(ball0(), at);
    CHECK_EQ(static_cast<uint8_t>(card->peek(l0 + R2::HSCROLL) - scroll), 10); // a pixel a frame
}

TEST(the_demos_ripple_is_sixteen_bitmaps_in_card_memory_flipped_by_mapbase)
{
    // The new effect: 960 KB of frames, more than 256 KB. Each row of frame f is a window on
    // the stripes (colours 80-95, a ramp up and down every 32 pixels) at (y / 2 + 2f + sine[4y + 16f]) mod 32.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    VideoCard *card = b.machine->find<VideoCard>();
    start_demo(b);
    const std::string sine = demo_flash(label(bios_labels(), "SINE"), 256);
    auto stripe = [](unsigned x) { return static_cast<uint8_t>(80 + (x % 32 < 16 ? x % 32 : 31 - x % 32)); };
    unsigned wrong = 0, still = 0;
    for (unsigned f = 0; f < 16; ++f)
    {
        for (unsigned y = 0; y < 240; ++y)
        {
            const unsigned o = (y / 2 + 2 * f + static_cast<uint8_t>(sine[(4 * y + 16 * f) & 255])) % 32;
            for (unsigned x = 0; x < 256; ++x)
                wrong += card->card_peek(DEMO_RIPPLE + f * RIPPLE_SIZE + y * 256 + x) != stripe(x + o);
        }
        const uint32_t next = DEMO_RIPPLE + (f + 1) % 16 * RIPPLE_SIZE;
        still += card_bytes(*card, DEMO_RIPPLE + f * RIPPLE_SIZE, RIPPLE_SIZE) == card_bytes(*card, next, RIPPLE_SIZE);
    }
    CHECK_EQ(wrong, 0u);
    CHECK_EQ(still, 0u);                         // every frame differs from the next
    CHECK_EQ(card->card_peek(DEMO_RIPPLE + 16 * RIPPLE_SIZE), 0x00); // and there are 16

    // After 256 frames of tiles, the ripple. CONFIG changes a frame after MAPBASE, as the bases latch at line
    // 480 and CONFIG doesn't: the first frame drawn as a bitmap is the ripple's (not the tile map read as pixels).
    using R2 = VideoCard::Rev2;
    const uint8_t l0 = VideoCard::LAYER0, l1 = VideoCard::LAYER1;
    const uint64_t first = card->frames();
    for (int i = 0; i < 300 * 64 && card->peek(l0 + VideoCard::CONFIG) != CONFIG_RIPPLE; ++i)
        b.run(cycles(FRAME, b) / 64);                       // still in the vertical blank that wrote it, at the end
    REQUIRE(card->peek(l0 + VideoCard::CONFIG) == CONFIG_RIPPLE);
    std::printf("  the ripple after %llu frames of tiles\n", static_cast<unsigned long long>(card->frames() - first));
    std::vector<uint32_t> ramp;
    for (unsigned i = 80; i < 96; ++i)
        ramp.push_back(VideoCard::rgba(static_cast<uint16_t>(card->card_peek(DEMO_PAL + 2 * i) |
                                                             card->card_peek(DEMO_PAL + 2 * i + 1) << 8)));
    auto ramp_share = [&] {
        unsigned in = 0, n = 0;
        for (unsigned y = 80; y < 400; y += 4)       // clear of the caption's rows
            for (unsigned x = 64; x < 576; x += 4, ++n)
                in += std::find(ramp.begin(), ramp.end(), card->frame()[y * VideoCard::WIDTH + x]) != ramp.end();
        return 100 * in / n;
    };
    b.run(FRAME);                                // the first frame drawn with it
    std::printf("  the ripple's first frame: %u%% of the samples are its colours\n", ramp_share());
    CHECK(ramp_share() >= 85);                   // (the balls cover the rest)
    CHECK(colours(*card) >= 12);
    CHECK_EQ(reg16(*card, l1 + R2::MAPBASE), DEMO_TEXT2 / 256); // the caption's second page
    // Then a new bitmap every frame, in order.
    unsigned last = reg16(*card, l0 + R2::MAPBASE), steps = 0;
    for (int f = 0; f < 20; ++f)
    {
        b.run(FRAME);
        const unsigned base = reg16(*card, l0 + R2::MAPBASE);
        CHECK(base >= DEMO_RIPPLE / 256 && base < (DEMO_RIPPLE + 16 * RIPPLE_SIZE) / 256);
        steps += base == (last - DEMO_RIPPLE / 256 + RIPPLE_SIZE / 256) % (16 * RIPPLE_SIZE / 256) + DEMO_RIPPLE / 256;
        last = base;
    }
    CHECK_EQ(steps, 20u);
    CHECK_EQ(card->peek(l0 + VideoCard::CONFIG), CONFIG_RIPPLE);
    // And after 256 frames of it, the tiles again.
    b.run(video_frames(240));
    CHECK_EQ(card->peek(l0 + VideoCard::CONFIG), CONFIG_TILES);
    CHECK_EQ(reg16(*card, l0 + R2::MAPBASE), DEMO_MAP / 256);
    CHECK_EQ(reg16(*card, l1 + R2::MAPBASE), DEMO_TEXT1 / 256);
}

TEST(a_key_ends_the_demo_with_the_monitors_screen_as_it_was)
{
    // The monitor's screen is in card memory, in the BIOS's and OODOS's region below $040000;
    // Apple II mode's is from $1C0000. The demo leaves both as they were: each is filled with a pattern as the
    // demo starts and must still hold it when BREAK takes over (whose VSCREEN writes only registers). Then what
    // was there goes back, for the monitor's checks after.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C680.C684\r");
    const std::string before = b.row(5);
    VideoCard *card = b.machine->find<VideoCard>();
    const std::vector<std::pair<uint32_t, uint32_t>> kept_regions = {{0x000000, 0x040000}, {0x1C0000, 0x200000}};
    auto pattern = [](uint32_t a) { return static_cast<uint8_t>(a * 7 + (a >> 9) + 1); };
    std::vector<uint8_t> was;
    start_demo(b, false, [&] {
        for (const auto &[from, to] : kept_regions)
            for (uint32_t a = from; a < to; ++a)
            {
                was.push_back(card->card_peek(a));
                card->card_poke(a, pattern(a));
            }
    });
    REQUIRE(card->peek(VideoCard::CTRL) == 0x0F);
    REQUIRE(past_fade(b)); // the demo under way, its fade done
    const unsigned brk = label(bios_labels(), "BREAK");
    unsigned changed = ~0u;
    b.on_step = [&] {
        if (b.cpu->regs().pc != brk || changed != ~0u)
            return;
        changed = 0;
        size_t i = 0;
        for (const auto &[from, to] : kept_regions)
            for (uint32_t a = from; a < to; ++a)
            {
                changed += card->card_peek(a) != pattern(a);
                card->card_poke(a, was[i++]);
            }
    };
    const std::string out = b.until("\\", "X");
    b.on_step = nullptr;
    REQUIRE(changed != ~0u);                     // BREAK was reached
    CHECK_EQ(changed, 0u);                       // the BIOS's, OODOS's and Apple II mode's card memory untouched
    CHECK(has(out, "\\"));                     // the monitor's prompt again
    for (unsigned n = 0; n < 4; ++n)             // the aperture's slots as /RESET left them
        CHECK_EQ(reg16(*card, static_cast<uint8_t>(VideoCard::Rev2::SLOT0 + 2 * n)), n);
    check_text_screen_registers(*card);
    CHECK_EQ(b.bridge().window(1), 0x01);        // the windows back
    CHECK_EQ(b.bridge().window(2), 0x02);
    CHECK_EQ(b.row(5), before);                  // the text screen kept
    CHECK(has(b.command("C680.C684\r"), "C680: 00 01 02 7F 7F")); // and the monitor works
}

TEST(without_a_video_card_c803_goes_back_to_the_monitor)
{
    Board b(false, false);
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const std::string out = b.command("C803R\r");
    CHECK(has(out, "C803: 4C\\"));             // R shows the byte, then the prompt at once
    CHECK_EQ(b.bridge().window(1), 0x01);
}

TEST(printing_through_a_scroll_puts_back_slot_0_and_the_ports_settings)
{
    // VPUTC borrows aperture slot 0 and puts it back, and a clear or a scroll (PORTJOBS) puts back the port's
    // PADDR, PSTEP and PCTL (video.s; the Technical Reference, chapter 6), so a program that prints keeps its own.
    // A program's settings, none of them the BIOS's: slot 0 on page 7, PADDR mid-card, a step of 160, stepping down,
    // no DRQ. Then a CR on the bottom row, which scrolls.
    Board b;
    REQUIRE(b.ok());
    REQUIRE(boot_past_splash(b));
    VideoCard *card = b.machine->find<VideoCard>();
    using R2 = VideoCard::Rev2;
    constexpr uint32_t TEXT = 0x002000;
    const std::string mark = "MARK";
    for (size_t c = 0; c < mark.size(); ++c)
        card->card_poke(static_cast<uint32_t>(TEXT + 10 * 160 + c * 2), static_cast<uint8_t>(mark[c]));
    b.machine->bus().write_physical(0x000E2, 0);               // VCOL, VROW (BIOS_ZP + 2, + 3): the bottom row
    b.machine->bus().write_physical(0x000E3, 29);
    card->write(R2::SLOT0, 0x07);
    card->write(R2::SLOT0 + 1, 0x00);
    card->write(R2::PADDR, 0x56);
    card->write(R2::PADDR + 1, 0x34);
    card->write(R2::PADDR + 2, 0x12);
    card->write(R2::PSTEP, 0xA0);
    card->write(R2::PSTEP + 1, 0x00);
    card->write(R2::PCTL, R2::PCTL_DOWN);
    REQUIRE(reg16(*card, R2::SLOT0) == 0x0007);
    const std::string out = b.command("\r");                  // the monitor: its echo and GETLINE's, two CRs
    CHECK(has(out, "\r\r"));
    auto card_row = [&](unsigned r) {
        std::string t;
        for (unsigned c = 0; c < mark.size(); ++c)
            t += static_cast<char>(card->card_peek(TEXT + r * 160 + c * 2));
        return t;
    };
    CHECK_EQ(card_row(10), std::string("    "));               // scrolled: the mark is two rows up
    CHECK_EQ(card_row(8), mark);
    CHECK_EQ(reg16(*card, R2::SLOT0), 0x0007u);                // and all four as the program left them
    CHECK_EQ(card->peek(R2::PADDR) | unsigned{card->peek(R2::PADDR + 1)} << 8 |
                 unsigned{card->peek(R2::PADDR + 2)} << 16,
             0x123456u);
    CHECK_EQ(reg16(*card, R2::PSTEP), 0x00A0u);
    CHECK_EQ(card->peek(R2::PCTL), R2::PCTL_DOWN);
}

TEST(the_monitor_takes_keys_from_the_usb_keyboard)
{
    Board b;
    REQUIRE(b.ok());
    REQUIRE(b.machine->find<UsbCard>() != nullptr);
    b.reset();
    b.until(GREETING);
    CHECK_EQ(b.machine->find<UsbCard>()->peek(UsbCard::KBCFG), 0x80); // KINIT: Pause/Break breaks in
    CHECK(has(b.type_usb("C680.C684\r"), "C680.C684\r\rC680: 00 01 02 7F 7F"));
    UsbCard *usb = b.machine->find<UsbCard>();
    usb->key(0x39, true);                        // Caps Lock off: the BIOS makes capitals anyway
    usb->key(0x39, false);
    REQUIRE(!usb->caps_lock());
    CHECK(has(b.type_usb("fffc.fffd\r"), "FFFC: 00 C8"));
    CHECK(has(b.command("C680\r"), "C680: 00"));       // and the serial line still works
}

TEST(pause_break_on_the_usb_keyboard_enters_the_monitor)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.type_usb("C680");                          // half a line...
    UsbCard *usb = b.machine->find<UsbCard>();
    usb->key(UsbCard::PAUSE, true);
    std::string out;
    for (int i = 0; i < 1000 && out.find("\\") == std::string::npos; ++i)
    {
        b.cpu->step();
        if (usb->take_nmi())                     // the run loop's job (Session, the app)
            b.cpu->nmi();
        b.console->service();
        uint8_t ch = 0;
        while (b.console->output(ch))
            out += static_cast<char>(ch);
    }
    usb->key(UsbCard::PAUSE, false);
    CHECK(b.run_until([&] { return b.waiting(); }, LIMIT, "", out)); // the rest of Break's output: the monitor's
    CHECK(has(out, "\\"));                     // ...abandoned: a fresh prompt
    CHECK(has(b.type_usb("C680.C680\r"), "C680: 00"));
}

TEST(a_usb_key_ends_the_demo)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    start_demo(b, true);
    REQUIRE(past_fade(b)); // the demo under way, its fade done
    REQUIRE(b.machine->find<VideoCard>()->peek(VideoCard::CTRL) == 0x0F);
    const std::string out = b.type_usb(" ");
    CHECK(has(out, "\\"));
    check_text_screen_registers(*b.machine->find<VideoCard>());
    CHECK_EQ(b.bridge().window(1), 0x01);
}

namespace
{
    /// A stand-in for the owner's IIe ROM: 16 KB as at $C000-$FFFF, a IIe's
    /// ID byte at $FBB3, a reset vector, and a pattern to recognise it by;
    /// its reset code stores `mark` at $0300, to tell one image from another.
    std::string fake_iie_rom(const std::string &path, uint8_t id = 0x06, uint8_t mark = 0xA5)
    {
        std::string image(0x4000, '\0');
        for (size_t i = 0; i < image.size(); ++i)
            image[i] = static_cast<char>(i * 13 + 5);
        image[0xFBB3 - 0xC000] = static_cast<char>(id);
        image[0xFFFC - 0xC000] = 0x62; // $FA62, the IIe's reset
        image[0xFFFD - 0xC000] = static_cast<char>(0xFA);
        // ...which here stores $A5 at $0300 and stops: LDA #$A5; STA $0300; JMP *
        const uint8_t reset[] = {0xA9, mark, 0x8D, 0x00, 0x03, 0x4C, 0x67, 0xFA};
        for (size_t i = 0; i < sizeof reset; ++i)
            image[0xFA62 - 0xC000 + i] = static_cast<char>(reset[i]);
        std::ofstream(path, std::ios::binary) << image;
        return path;
    }

    /// `keys` typed (as Board::run_until() offers them), then run until the board is in Apple II mode with the
    /// stand-in's reset code done: at its JMP * ($FA67). @return whether it came
    bool to_apple(Board &b, const std::string &keys)
    {
        return b.run_until([&] { return b.bridge().apple() && b.cpu->regs().pc == 0xFA67; }, LIMIT, keys);
    }
} // namespace

TEST(c806_without_a_iie_rom_says_so_and_goes_back_to_the_monitor)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const std::string out = b.command("C806R\r");
    CHECK(has(out, "NO APPLE IIE ROM IN FLASH IMAGES 0-3\\"));  // then the monitor's prompt
    CHECK_EQ(b.bridge().window(1), 0x01);
    CHECK(has(b.command("C680\r"), "C680: 00"));          // the monitor carries on
    const std::string plus = fake_iie_rom("test_ii_plus.rom", 0xEA); // an Apple II Plus's ROM: not a IIe's
    Board p(false, true, {plus});
    std::remove(plus.c_str());
    REQUIRE(p.ok());
    p.reset();
    p.until(GREETING);
    CHECK(has(p.command("C806R\r"), "NO APPLE IIE ROM IN FLASH IMAGES 0-3\\"));
}

TEST(c806_without_a_video_card_says_so_and_stays_in_the_native_map)
{
    // Apple II mode needs the video card (its character ROM goes in through the card's port): with a IIe ROM in
    // ROM A but no card, C806R refuses before it touches anything, and the monitor carries on.
    const std::string rom = fake_iie_rom("test_novideo_iie.rom");
    Board b(false, false, {rom});
    std::remove(rom.c_str());
    REQUIRE(b.ok());
    REQUIRE(b.machine->find<VideoCard>() == nullptr);
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    bus.write_physical(0x2ABCD, 0x5A);                        // what the fills would clear
    const std::string out = b.command("C806R\r");
    CHECK(has(out, "APPLE II MODE NEEDS THE VIDEO CARD\\")); // then the monitor's prompt
    CHECK(!b.bridge().apple());                                // still the native map
    CHECK_EQ(bus.peek_physical(0x2ABCD), 0x5A);                // nothing cleared
    CHECK(bus.peek_physical(0xEFFFC) != 0x62 || bus.peek_physical(0xEFFFD) != 0xFA); // no IIe ROM copied to bank E
    CHECK_EQ(b.bridge().window(1), 0x01);
    CHECK_EQ(b.bridge().window(2), 0x02);
    CHECK(has(b.command("C680.C684\r"), "C680: 00 01 02 7F 7F")); // the monitor carries on
}

TEST(c806_copies_the_iie_rom_to_bank_e_clears_the_iies_memory_and_writes_mode)
{
    const std::string rom = fake_iie_rom("test_fake_iie.rom");
    Board b(false, true, {rom});
    std::remove(rom.c_str());
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    for (uint32_t a : {0x10000u, 0x2ABCDu, 0x3FFFFu, 0x0C000u, 0x4D000u, 0x5DFFFu, 0x41234u})
        bus.write_physical(a, 0x5A);                          // something to clear (and one to keep)
    REQUIRE(bus.peek_physical(0x2ABCD) == 0x5A);
    const std::string flash = read_file(EMU_BIOS_ROM);
    CHECK(to_apple(b, "C806R\r"));
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x4000; ++i)
        differ += bus.peek_physical(0xEC000 + i) != static_cast<uint8_t>(i * 13 + 5) &&
                  i != 0xFBB3 - 0xC000 && i != 0xFFFC - 0xC000 && i != 0xFFFD - 0xC000 &&
                  !(i >= 0xFA62 - 0xC000 && i < 0xFA6A - 0xC000);
    CHECK_EQ(differ, size_t{0});                               // the IIe ROM, in bank E
    CHECK_EQ(bus.peek_physical(0xEFFFC), 0x62);
    size_t left = 0;
    for (uint32_t a = 0; a < 0x40000; a += 0x101)
        left += bus.peek_physical(a) != 0 && a != 0x00300 && (a < 0x00100 || a >= 0x00200); // (not its store, nor the stack)
    CHECK_EQ(left, size_t{0});                                 // banks 0-3: all zero
    CHECK_EQ(bus.peek_physical(0x3FFFF), 0);
    CHECK_EQ(bus.peek_physical(0x4D000), 0);                   // the second $D000 bank, main...
    CHECK_EQ(bus.peek_physical(0x5DFFF), 0);                   // ...and auxiliary
    CHECK_EQ(bus.peek_physical(0x41234), 0x5A);                // the rest of bank 4 untouched
    CHECK_EQ(bus.peek_physical(0xFC800), static_cast<uint8_t>(flash[0x7C800])); // the BIOS's own copy kept
    // MODE: Apple II mode, a /RESET pulse, and the CPU running the IIe ROM's reset code in bank E
    REQUIRE(b.machine->find_as<BackplaneBridge>("northbridge") != nullptr);
    CHECK(b.machine->find_as<BackplaneBridge>("northbridge")->apple());
    CHECK_EQ(b.cpu->regs().pc, 0xFA67);                        // its JMP *
    CHECK_EQ(bus.peek_physical(0x00300), 0xA5);                // its store, to bank 0
}

TEST(rom_a_takes_16_kb_or_two_halves_and_a_4_or_8_kb_character_rom)
{
    std::string text = read_file(EMU_MACHINE_DIR "/backplane.machine");
    std::string error;
    const std::string rom = fake_iie_rom("test_cart.rom");
    {
        std::ofstream("test_cd.rom", std::ios::binary) << read_file(rom).substr(0, 0x2000);
        std::ofstream("test_ef.rom", std::ios::binary) << read_file(rom).substr(0x2000);
        std::ofstream("test_chars.rom", std::ios::binary) << std::string(0x1000, '\x11');
        std::ofstream("test_bad.rom", std::ios::binary) << std::string(0x3000, '\0');
    }
    auto build = [&](std::vector<std::string> parts, std::string chars = "") {
        MachineOptions opt;
        opt.rom_override = EMU_BIOS_ROM;
        opt.apple_rom = std::move(parts);
        opt.apple_chars = std::move(chars);
        error.clear();
        return Machine::build(text, "backplane.machine", opt, error);
    };
    auto whole = build({rom});
    REQUIRE(whole != nullptr);
    auto halves = build({"test_cd.rom", "test_ef.rom"}, "test_chars.rom");
    REQUIRE(halves != nullptr);
    size_t differ = 0;
    Device *a = whole->find("rom_a"), *c = halves->find("rom_a");
    REQUIRE(a != nullptr && c != nullptr);
    for (uint32_t i = 0; i < 0x4000; ++i)
        differ += a->peek(i) != c->peek(i);
    CHECK_EQ(differ, size_t{0});
    CHECK_EQ(c->peek(0x10000), 0x11);                          // the character ROM: set 0, at $10000
    CHECK_EQ(a->peek(0x10000), 0xFF);                          // erased without one
    CHECK_EQ(a->peek(0x4000), 0xFF);                           // image 1 untouched
    CHECK(build({"test_bad.rom"}) == nullptr);
    CHECK(error.find("want 16 KB") != std::string::npos);
    CHECK(build({rom}, "test_bad.rom") == nullptr);
    CHECK(error.find("4 or 8 KB") != std::string::npos);
    CHECK(build({"no_such.rom"}) == nullptr);
    CHECK(error.find("no_such.rom") != std::string::npos);
    const size_t at = text.find("name=rom_a");               // no flash line named rom_a: renamed, not
    REQUIRE(at != std::string::npos);                         // erased, so rom_override still lands on ROM A
    text.replace(at, 10, "name=rom_x");
    CHECK(build({rom}) == nullptr);
    CHECK(error.find("rom_a") != std::string::npos);
    for (const char *f : {"test_cart.rom", "test_cd.rom", "test_ef.rom", "test_chars.rom", "test_bad.rom"})
        std::remove(f);
}

TEST(c806_puts_the_character_rom_in_card_memory_or_makes_one_from_the_vga_font)
{
    const std::string rom = fake_iie_rom("test_chars_iie.rom");
    {
        std::string chars(0x1000, '\0');
        for (size_t i = 0; i < chars.size(); ++i)
            chars[i] = static_cast<char>(i * 3 + 1);
        std::ofstream("test_chars.chr", std::ios::binary) << chars;
    }
    Board with(false, true, {rom}, "test_chars.chr");
    Board without(false, true, {rom});
    std::remove("test_chars.chr");
    std::remove(rom.c_str());
    REQUIRE(with.ok() && without.ok());
    for (Board *b : {&with, &without})
    {
        b->reset();
        b->until(GREETING);
        CHECK(to_apple(*b, "C806R\r"));
    }
    // In the card's memory at $1E0000 (hw/video-rev2.md's layout), where it draws Apple text from.
    constexpr uint32_t CHARS = VideoCard::APPLE_CHARS;
    const VideoCard &with_card = *with.machine->find<VideoCard>();
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x800; ++i)
        differ += with_card.card_peek(CHARS + i) != static_cast<uint8_t>(i * 3 + 1);
    CHECK_EQ(differ, size_t{0});                                // set 0's, its first 2 KB
    // Without one: each glyph from the VGA font (flash block 30), 16 rows folded to 8,
    // 7 dots reversed, normal codes inverted. Check A both ways: $C1 normal, $01 inverse.
    const VideoCard &card = *without.machine->find<VideoCard>();
    const std::string flash = read_file(EMU_BIOS_ROM);
    REQUIRE(flash.size() == 0x80000u);
    size_t wrong = 0;
    for (unsigned r = 0; r < 8; ++r)
    {
        const uint8_t vga = static_cast<uint8_t>(flash[0x78000 + 'A' * 16 + 2 * r] | flash[0x78000 + 'A' * 16 + 2 * r + 1]);
        uint8_t dots = 0;
        for (unsigned b = 0; b < 7; ++b)
            dots = static_cast<uint8_t>(dots | ((vga >> (7 - b)) & 1) << b);
        wrong += card.card_peek(CHARS + 0xC1 * 8 + r) != static_cast<uint8_t>(~dots);
        wrong += card.card_peek(CHARS + 0x01 * 8 + r) != dots;
    }
    CHECK_EQ(wrong, size_t{0});
    size_t blank = 0;
    for (unsigned r = 0; r < 8; ++r)
        blank += card.card_peek(CHARS + 0xC1 * 8 + r) == 0xFF;
    CHECK(blank < 8);                                           // something to see: A is not empty
}

// --- ROM A's IIe images (B5; hw/design.md, "ROM A's layout" and "$C806 on the new bus") --------------------

namespace
{
    /// A character set of `size` bytes, byte i = i x `mul` + `add`, in a file at `path`.
    std::string charset(const std::string &path, uint32_t mul, uint32_t add, size_t size = 0x1000)
    {
        std::string chars(size, '\0');
        for (size_t i = 0; i < chars.size(); ++i)
            chars[i] = static_cast<char>(i * mul + add);
        std::ofstream(path, std::ios::binary) << chars;
        return path;
    }

    /// C806R from the monitor; the board then in Apple II mode at its image's JMP *, or not.
    void c806(Board &b)
    {
        b.reset();
        b.until(GREETING);
        CHECK(to_apple(b, "C806R\r"));
    }

    /// The card's Apple characters made from the VGA font, checked by A both ways ($C1 normal, $01 inverse).
    size_t vga_a_wrong(const VideoCard &card)
    {
        const std::string flash = read_file(EMU_BIOS_ROM);
        size_t wrong = 0;
        for (unsigned r = 0; r < 8; ++r)
        {
            const uint8_t vga = static_cast<uint8_t>(flash[0x78000 + 'A' * 16 + 2 * r] | flash[0x78000 + 'A' * 16 + 2 * r + 1]);
            uint8_t dots = 0;
            for (unsigned bit = 0; bit < 7; ++bit)
                dots = static_cast<uint8_t>(dots | ((vga >> (7 - bit)) & 1) << bit);
            wrong += card.card_peek(VideoCard::APPLE_CHARS + 0xC1 * 8 + r) != static_cast<uint8_t>(~dots);
            wrong += card.card_peek(VideoCard::APPLE_CHARS + 0x01 * 8 + r) != dots;
        }
        return wrong;
    }
} // namespace

TEST(apple_rom_and_apple_chars_n_place_image_n_at_n_x_4000_and_set_n_at_10000_plus_n_x_2000)
{
    const std::string text = read_file(EMU_MACHINE_DIR "/backplane.machine");
    const std::string zero = fake_iie_rom("test_img0.rom", 0x06, 0xB0), two = fake_iie_rom("test_img2.rom", 0x06, 0xB2);
    const std::string set2 = charset("test_set2.chr", 7, 3, 0x2000);
    MachineOptions opt;
    opt.rom_override = EMU_BIOS_ROM;
    opt.apple_rom = {zero};                                   // image 0, as every caller had it
    opt.apple_roms[2] = {two};
    opt.apple_charsets[2] = set2;
    std::string error;
    auto m = Machine::build(text, "backplane.machine", opt, error);
    REQUIRE(m != nullptr);
    const Device *a = m->find("rom_a");
    REQUIRE(a != nullptr);
    const std::string img0 = read_file(zero), img2 = read_file(two), chars = read_file(set2);
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x4000; ++i)
        differ += a->peek(i) != static_cast<uint8_t>(img0[i]) || a->peek(0x8000 + i) != static_cast<uint8_t>(img2[i]);
    for (uint32_t i = 0; i < 0x2000; ++i)
        differ += a->peek(0x14000 + i) != static_cast<uint8_t>(chars[i]);
    CHECK_EQ(differ, size_t{0});                              // image 0 at 0, image 2 at $8000, set 2 at $14000
    size_t erased = 0;
    for (uint32_t i = 0; i < 0x4000; ++i)
        erased += a->peek(0x4000 + i) == 0xFF && a->peek(0xC000 + i) == 0xFF; // images 1 and 3 not given
    for (uint32_t i = 0; i < 0x2000; ++i)
        erased += a->peek(0x10000 + i) == 0xFF && a->peek(0x16000 + i) == 0xFF; // sets 0 and 3 not given
    CHECK_EQ(erased, size_t{0x6000});
    opt.apple_chars = set2;                                   // set 0 by both names
    opt.apple_charsets[0] = set2;
    CHECK(Machine::build(text, "backplane.machine", opt, error) == nullptr);
    CHECK(error.find("set 0: given twice") != std::string::npos);
    for (const std::string &f : {zero, two, set2})
        std::remove(f.c_str());
}

TEST(c806_takes_image_2_when_image_0_is_erased)
{
    const std::string two = fake_iie_rom("test_c806_2.rom", 0x06, 0xB2);
    Board b(false, true, {}, "", {}, {"", "", two, ""});
    std::remove(two.c_str());
    REQUIRE(b.ok());
    REQUIRE(b.machine->find("rom_a")->peek(0x3BB3) == 0xFF);  // image 0 erased
    c806(b);
    CHECK(b.bridge().apple());
    CHECK_EQ(b.cpu->regs().pc, 0xFA67);                       // the stand-in's JMP *
    CHECK_EQ(b.machine->bus().peek_physical(0x00300), 0xB2);  // image 2's own mark
}

TEST(c806_takes_the_first_good_image_of_two)
{
    const std::string one = fake_iie_rom("test_first_1.rom", 0x06, 0xB1), two = fake_iie_rom("test_first_2.rom", 0x06, 0xB2);
    Board b(false, true, {}, "", {}, {"", one, two, ""});
    std::remove(one.c_str());
    std::remove(two.c_str());
    REQUIRE(b.ok());
    c806(b);
    CHECK(b.bridge().apple());
    CHECK_EQ(b.machine->bus().peek_physical(0x00300), 0xB1);  // image 1's, not image 2's
}

TEST(c806_draws_with_the_images_own_set_or_the_vga_font_never_set_0)
{
    const std::string two = fake_iie_rom("test_set_img2.rom");
    const std::string set0 = charset("test_set0.chr", 0, 0x11), set2 = charset("test_set2b.chr", 5, 3, 0x2000);
    Board with(false, true, {}, set0, {}, {"", "", two, ""}, {"", "", set2, ""});
    Board without(false, true, {}, set0, {}, {"", "", two, ""});  // set 2 erased, set 0 there
    for (const std::string &f : {two, set0, set2})
        std::remove(f.c_str());
    REQUIRE(with.ok() && without.ok());
    c806(with);
    c806(without);
    REQUIRE(with.bridge().apple() && without.bridge().apple());
    const VideoCard &card = *with.machine->find<VideoCard>();
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x800; ++i)
        differ += card.card_peek(VideoCard::APPLE_CHARS + i) != static_cast<uint8_t>(i * 5 + 3);
    CHECK_EQ(differ, size_t{0});                              // set 2's first 2 KB
    CHECK_EQ(vga_a_wrong(*without.machine->find<VideoCard>()), size_t{0}); // made from the VGA font, not set 0's
}

TEST(c806_with_no_good_image_of_the_four_says_so_with_w1_put_back)
{
    std::array<std::string, 4> plus;                          // an Apple II Plus's ROM in every image: not a IIe's
    for (unsigned n = 0; n < 4; ++n)
        plus[n] = fake_iie_rom("test_plus_" + std::to_string(n) + ".rom", 0xEA);
    Board b(false, true, {}, "", {}, plus);
    for (const std::string &f : plus)
        std::remove(f.c_str());
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    CHECK(has(b.command("C806R\r"), "NO APPLE IIE ROM IN FLASH IMAGES 0-3\\"));
    CHECK(!b.bridge().apple());
    CHECK_EQ(b.bridge().window(1), 0x01);
    CHECK(has(b.command("C680.C681\r"), "C680: 00 01"));    // the monitor carries on
}

namespace
{
    /// `code` at $0300, put straight into RAM block 0 (W0) once the monitor is up.
    void put_program(Board &b, const std::vector<uint8_t> &code)
    {
        for (size_t i = 0; i < code.size(); ++i)
            b.machine->bus().write_physical(static_cast<uint32_t>(0x300 + i), code[i]);
    }

    /// A program's call of the dispatching entry with the token (Y = $5A, X = `x`) and A = `a`, W1 on RAM block 7
    /// and W2 on block 9 first, carry clear; after it returns, A, X, Y, P, W1 and W2 at $0310-$0315, then BRK.
    std::vector<uint8_t> c818_call(uint8_t a, uint8_t x, uint8_t y = 0x5A)
    {
        return {0xA9, 0x07, 0x8D, 0x81, 0xC6,  // LDA #7; STA NB_WIN1
                0xA9, 0x09, 0x8D, 0x82, 0xC6,  // LDA #9; STA NB_WIN2
                0xA9, a, 0xA2, x, 0xA0, y,     // LDA #a; LDX #x; LDY #y
                0x18, 0x20, 0x18, 0xC8,        // CLC; JSR $C818
                0x08, 0x8D, 0x10, 0x03,        // PHP; STA $0310
                0x8E, 0x11, 0x03, 0x8C, 0x12, 0x03, // STX $0311; STY $0312
                0x68, 0x8D, 0x13, 0x03,        // PLA; STA $0313
                0xAD, 0x81, 0xC6, 0x8D, 0x14, 0x03, // LDA NB_WIN1; STA $0314
                0xAD, 0x82, 0xC6, 0x8D, 0x15, 0x03, // LDA NB_WIN2; STA $0315
                0x00};                         // BRK: the monitor
    }

    /// Images 0 and 2 good, each storing its own mark ($B0, $B2) at $0300 from its reset code.
    struct TwoImages
    {
        std::string zero = fake_iie_rom("test_c818_0.rom", 0x06, 0xB0), two = fake_iie_rom("test_c818_2.rom", 0x06, 0xB2);
        Board b{false, true, {}, "", {}, {zero, "", two, ""}};
        TwoImages()
        {
            std::remove(zero.c_str());
            std::remove(two.c_str());
            if (b.ok())
            {
                b.reset();
                b.until(GREETING);
            }
        }
    };
} // namespace

TEST(c818_with_the_token_and_function_a1_is_apple_ii_mode_with_image_a)
{
    TwoImages t;
    REQUIRE(t.b.ok());
    put_program(t.b, c818_call(2, 0xA1));
    CHECK(to_apple(t.b, "300R\r"));
    CHECK(t.b.bridge().apple());
    CHECK_EQ(t.b.cpu->regs().pc, 0xFA67);                         // the stand-in's JMP *
    CHECK_EQ(t.b.machine->bus().peek_physical(0x00300), 0xB2);    // image 2's, though image 0 is good too
}

TEST(c818_with_function_a1_but_y_not_5a_is_the_menu)
{
    TwoImages t;
    REQUIRE(t.b.ok());
    put_program(t.b, c818_call(2, 0xA1, 0x00));                    // half the token: X but not Y
    const std::string out = t.b.command("300R\r");
    CHECK(has(out, "APPLE II MODE, ANY OTHER KEY MONITOR "));
    CHECK(!t.b.bridge().apple());
    CHECK(has(t.b.command("X"), "X\r\\"));                        // another key: the monitor
    CHECK(!t.b.bridge().apple());
}

TEST(c818_with_the_token_refuses_an_unknown_function_the_update_and_an_image_over_3)
{
    // Back, carry set, with A, X, Y and the windows as they were: X = $A7, $AF (reserved), $A0 (the flash
    // update, the menu's alone, Q18) and $A1 with A = 4 (block 4 is the character sets', not an image).
    for (const auto &[a, x] :
         {std::pair<uint8_t, uint8_t>{4, 0xA1}, {1, 0xA7}, {0, 0xA0}, {3, 0xAF}})
    {
        TwoImages t;
        REQUIRE(t.b.ok());
        for (uint32_t i = 0x310; i < 0x316; ++i)
            t.b.machine->bus().write_physical(i, 0xEE);
        put_program(t.b, c818_call(a, x));
        t.b.command("300R\r");
        Decoder &bus = t.b.machine->bus();
        CHECK(!t.b.bridge().apple());
        CHECK_EQ(bus.peek_physical(0x310), a);
        CHECK_EQ(bus.peek_physical(0x311), x);
        CHECK_EQ(bus.peek_physical(0x312), 0x5A);
        CHECK_EQ(bus.peek_physical(0x313) & 0x01, 0x01);          // carry set
        CHECK_EQ(bus.peek_physical(0x314), 0x07);                 // W1 and W2 as the program left them
        CHECK_EQ(bus.peek_physical(0x315), 0x09);
    }
}

namespace
{
    /// A $C818 call (c818_call) run from the monitor and timed from its JSR to its return: whether it returned
    /// within a second, its time in ms, and what it left at $0310-$0315 (A, X, Y, P, W1, W2). With `spin` the
    /// program ends in a JMP to itself, not BRK, whose way into the monitor (QUIET) would stop the card's sound.
    struct Timed
    {
        bool returned{false};
        double ms{0};
        uint8_t a{0}, x{0}, y{0}, p{0}, w1{0}, w2{0};
    };
    Timed c818_timed(Board &b, uint8_t a, uint8_t x, bool spin = false)
    {
        for (uint32_t i = 0x310; i < 0x316; ++i)
            b.machine->bus().write_physical(i, 0xEE);
        std::vector<uint8_t> code = c818_call(a, x);
        const unsigned last = 0x300 + static_cast<unsigned>(code.size()) - 1; // the BRK, or the JMP * for it
        if (spin)
        {
            code.back() = 0x4C; // JMP *
            code.push_back(static_cast<uint8_t>(last));
            code.push_back(static_cast<uint8_t>(last >> 8));
        }
        put_program(b, code);
        uint64_t c0 = 0, c1 = 0;
        b.on_step = [&] {
            const uint16_t pc = b.cpu->regs().pc;
            if (pc == 0x311 && !c0) // JSR $C818
                c0 = b.cpu->cycles();
            else if (pc == 0x314 && c0 && !c1) // back
                c1 = b.cpu->cycles();
        };
        b.run_until([&] { return c0 != 0; }, LIMIT, "300R\r"); // the keys taken, the JSR reached
        for (int i = 0; i < 60 && !c1; ++i)
            b.run(FRAME);
        if (c1) // its stores, then the spin, or the BRK into the monitor, waiting for a key
            b.run_until([&] { return spin ? b.cpu->regs().pc == last : b.waiting(); });
        b.on_step = nullptr;
        const Decoder &bus = b.machine->bus();
        Timed t;
        t.returned = c1 != 0;
        t.ms = c1 ? ms_of(c1 - c0, b) : 0;
        t.a = bus.peek_physical(0x310), t.x = bus.peek_physical(0x311), t.y = bus.peek_physical(0x312);
        t.p = bus.peek_physical(0x313), t.w1 = bus.peek_physical(0x314), t.w2 = bus.peek_physical(0x315);
        return t;
    }
} // namespace

TEST(swait_s_millisecond_is_the_clock_s)
{
    FILE_CLOCK_ONLY(); // SWAIT's loop is timed for 8.18 MHz
    // The 8.18 MHz switch (phase 2, step 6): SWAIT (the sound card's waits, $C818's and the splash's) counts Y ms
    // of 256 passes each, a pass 1/256 ms of the clock to the nearest cycle (28 at 7.16 MHz, 32 at 8.18). With a
    // mask STATUS never meets (A = 0), Y = 10 takes 10 ms within 1%. Seen failing with the pass left at 28 cycles
    // (8.75 ms at 8.18 MHz).
    Board b;
    REQUIRE(b.ok());
    REQUIRE(boot_past_splash(b));
    const unsigned swait = label(bios_labels(), "SWAIT");
    put_program(b, {0xA9, 0x00, 0xA0, 10,                                                 // LDA #0; LDY #10
                    0x20, static_cast<uint8_t>(swait), static_cast<uint8_t>(swait >> 8), // JSR SWAIT
                    0x00});                                                              // BRK
    uint64_t c0 = 0, c1 = 0;
    b.on_step = [&] {
        const uint16_t pc = b.cpu->regs().pc;
        if (pc == 0x304 && !c0)
            c0 = b.cpu->cycles();
        else if (pc == 0x307 && c0 && !c1)
            c1 = b.cpu->cycles();
    };
    b.run_until([&] { return c1 != 0; }, LIMIT, "300R\r"); // SWAIT back
    b.on_step = nullptr;
    REQUIRE(c1 > c0);
    const double took = ms_of(c1 - c0, b);
    std::printf("  SWAIT, Y = 10: %llu cycles, %.3f ms\n", static_cast<unsigned long long>(c1 - c0), took);
    CHECK(std::fabs(took - 10) < 0.1);
}

TEST(c818_beep_and_stopall)
{
    FILE_CLOCK_ONLY(); // $C818's time-outs are the ROM's loops, timed for 8.18 MHz
    // $C818's $A2, BEEP (800 Hz for A x 10 ms, A = 0 250 ms: the owner's answer 8), and $A3, STOPALL, on a revision
    // 3 card: back with carry clear once the card's REPLY is in, A, X, Y and the windows as they were; the beep at
    // its pitch for its length. With no card, carry set at once; with a card that never comes READY (250 ms) or never
    // answers (100 ms), carry set within 250 + 100 ms. Must fail with the waits' time-out left out (no return).
    for (const auto &[a, want_ms] : {std::pair<uint8_t, double>{20, 200}, {0, 250}})
    {
        std::printf("  BEEP, A = %u\n", a);
        Board b;
        REQUIRE(b.ok());
        REQUIRE(boot_past_splash(b));
        dev(b).set_tap(true, SoundFw::SRC_BEEP);
        dev(b).take_tap();
        const Timed t = c818_timed(b, a, 0xA2, true);
        std::printf("    back in %.3f ms\n", t.ms);
        CHECK(t.returned);
        CHECK_EQ(t.p & 0x01, 0); // carry clear
        CHECK_EQ(t.a, a);
        CHECK_EQ(t.x, 0xA2);
        CHECK_EQ(t.y, 0x5A);
        CHECK_EQ(t.w1, 0x07);
        CHECK_EQ(t.w2, 0x09);
        CHECK(t.ms < 5);
        b.run(video_frames(60));
        const std::vector<int16_t> tap = dev(b).take_tap();
        size_t on = 0, off = 0;
        std::vector<size_t> rises;
        for (size_t i = 0; i < tap.size(); i += 2)
        {
            if (tap[i] != 0)
                off = i / 2 + 1, on = on ? on : i / 2 + 1;
            if (i >= 2 && tap[i - 2] < 0 && tap[i] >= 0)
                rises.push_back(i / 2);
        }
        REQUIRE(rises.size() > 10);
        const double len = static_cast<double>(off - on) / 48.0;
        const double hz = static_cast<double>(rises.size() - 1) * 48'000.0 / static_cast<double>(rises.back() - rises.front());
        std::printf("    %.1f ms at %.2f Hz\n", len, hz);
        CHECK(std::fabs(len - want_ms) < 2);
        CHECK(std::fabs(hz - 800) < 2);
    }
    {
        std::printf("  STOPALL\n");
        Board b;
        REQUIRE(b.ok());
        REQUIRE(boot_past_splash(b));
        record(b, SoundFw::BEEP, 1, {0xE8, 0x03, 0x60, 0xEA, 0}); // 1,000 Hz, 60 s
        REQUIRE(b.run_until([&] { return fw(b).beeping(); }));
        drain(b);
        const Timed t = c818_timed(b, 0x37, 0xA3, true);
        CHECK(t.returned);
        CHECK_EQ(t.p & 0x01, 0);
        CHECK_EQ(t.a, 0x37);
        CHECK_EQ(t.x, 0xA3);
        CHECK(!fw(b).beeping());
    }
    for (const unsigned fault : {0u, 1u, 2u}) // no card; never READY; never a reply
    {
        static const char *const what[] = {"no sound card", "a card that never comes READY", "a card that never answers"};
        std::printf("  %s\n", what[fault]);
        Board b = fault == 0 ? Board(false, true, {}, "", {"sound"}) : Board();
        REQUIRE(b.ok());
        REQUIRE(boot_past_splash(b));
        if (fault == 1)
        {
            fw(b).set_startup_ms(10'000);
            dev(b).write(SoundCard3::CTRL, SoundCard3::CTRL_FWRESTART);
        }
        else if (fault == 2)
            fw(b).set_latency_us(10'000'000);
        for (const uint8_t x : {uint8_t{0xA2}, uint8_t{0xA3}})
        {
            const Timed t = c818_timed(b, 5, x);
            std::printf("    $%02X: %s in %.3f ms\n", x, t.returned ? "back" : "NOT back", t.ms);
            CHECK(t.returned);
            CHECK_EQ(t.p & 0x01, 0x01); // carry set
            CHECK_EQ(t.a, 5);
            CHECK_EQ(t.x, x);
            CHECK_EQ(t.y, 0x5A);
            const double lo = fault == 0 ? 0 : fault == 1 ? 240 : 95, hi = fault == 0 ? 1 : fault == 1 ? 260 : 110;
            CHECK(t.ms >= lo);
            CHECK(t.ms < hi);
        }
    }
    {
        // Review T6: another's REPLY waiting in EVT when $C818 is called (after a power-on without Break, the
        // splash's BOOTSOUND reply, tag $FE, is never read), on a card that then never answers: the call must
        // drop it and wait for its own, carry set at 100 ms. Must fail with SREAD taking any REPLY for $C818's.
        std::printf("  a card that never answers, another's reply waiting\n");
        Board b;
        REQUIRE(b.ok());
        REQUIRE(boot_past_splash(b));
        record(b, SoundFw::NOP, 0xFE);
        REQUIRE(b.run_until([&] { return dev(b).peek(SoundCard3::EVTLEN) > 0; })); // the premise: its reply waits
        fw(b).set_latency_us(10'000'000);
        const Timed t = c818_timed(b, 5, 0xA2);
        std::printf("    $A2: %s in %.3f ms\n", t.returned ? "back" : "NOT back", t.ms);
        CHECK(t.returned);
        CHECK_EQ(t.p & 0x01, 0x01);
        CHECK(t.ms >= 95);
        CHECK(t.ms < 110);
    }
}

TEST(c818r_is_the_menu_a_digit_apple_ii_mode_with_that_image_another_key_the_monitor)
{
    TwoImages t;
    REQUIRE(t.b.ok());
    const std::string menu = t.b.command("C818R\r");
    CHECK(has(menu, "\rROM: "));
    CHECK(has(menu, "0-3 APPLE II MODE, ANY OTHER KEY MONITOR "));
    const size_t line = menu.find("\rROM: ");
    CHECK(line != std::string::npos && menu.find('\r', line + 1) == std::string::npos &&
          menu.size() - line - 1 <= 80);                          // one line of the 80-column screen
    CHECK(to_apple(t.b, "2"));
    CHECK(t.b.bridge().apple());
    CHECK_EQ(t.b.machine->bus().peek_physical(0x00300), 0xB2);    // image 2, not the ASCII code's

    TwoImages u;
    REQUIRE(u.b.ok());
    u.b.command("C818R\r");
    CHECK(has(u.b.command("Q"), "Q\r\\"));                        // any other key: the monitor
    CHECK(!u.b.bridge().apple());
    CHECK(has(u.b.command("C680.C681\r"), "C680: 00 01"));        // and it carries on
}

TEST(c818_with_image_a_erased_says_so_and_goes_back_to_the_monitor)
{
    TwoImages t;
    REQUIRE(t.b.ok());
    put_program(t.b, c818_call(1, 0xA1));                          // image 1: erased
    const std::string out = t.b.command("300R\r");
    CHECK(has(out, "\rNO APPLE IIE ROM IN FLASH IMAGE 1\\"));     // then the monitor's prompt
    CHECK(!t.b.bridge().apple());
    CHECK_EQ(t.b.bridge().window(1), 0x01);
    CHECK(has(t.b.command("C680.C681\r"), "C680: 00 01"));
}

TEST(the_build_splits_rom_a_into_its_even_chip_and_its_odd)
{
    // b5-plan.md case 24: a file for each SST39SF020A, as a programmer writes it: even[i] = rom[2i], odd[i] = rom[2i + 1].
    const std::string rom = read_file(EMU_BIOS_ROM), even = read_file(EMU_BIOS_EVEN), odd = read_file(EMU_BIOS_ODD);
    REQUIRE(rom.size() == 0x80000u);
    REQUIRE(even.size() == 0x40000u && odd.size() == 0x40000u);
    size_t differ = 0;
    for (size_t i = 0; i < even.size(); ++i)
        differ += even[i] != rom[2 * i] || odd[i] != rom[2 * i + 1];
    CHECK_EQ(differ, size_t{0});
    CHECK(even != odd);                                       // two halves, not one copied
}

TEST(break_during_the_demo_puts_the_windows_and_the_screen_back)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    start_demo(b);
    REQUIRE(past_fade(b)); // the demo under way, its fade done
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card->peek(VideoCard::CTRL) == 0x0F);
    REQUIRE(b.run_until([&] { return card->beam_line() == VideoCard::HEIGHT / 2; })); // the beam half way down
    b.cpu->nmi();                                // Pause/Break, mid-frame
    b.until("\\"); // the prompt
    check_text_screen_registers(*card);
    CHECK_EQ(b.bridge().window(0), 0x00);
    CHECK_EQ(b.bridge().window(1), 0x01);
    CHECK_EQ(b.bridge().window(2), 0x02);
    CHECK(has(b.command("C680.C684\r"), "C680: 00 01 02 7F 7F"));
    CHECK(b.find_row("C680: 00 01 02 7F 7F") >= 0); // on the screen too
}

TEST(break_inside_vputc_puts_w2_back)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    bool caught = false;                         // a key's echo, with W2 on video memory
    bool offered = false;
    for (int i = 0; i < 2'000'000 && !caught; ++i)
    {
        b.cpu->step();
        b.console->service();
        uint8_t ch = 0;
        while (b.console->output(ch))
            ;
        if (!offered)
            offered = b.console->key('A');
        caught = b.bridge().window(2) == 0 && b.bridge().winh(2) == 0x0E; // slot 0 at $E00000
    }
    REQUIRE(caught);
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK_EQ(b.bridge().window(2), 0x02);        // the monitor's echo found it put back
    CHECK_EQ(b.bridge().winh(2), 0);             // and WIN2H with it
    CHECK(has(b.command("C682\r"), "C682: 02"));
}

TEST(brk_enters_the_monitor)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("300: 00 00\r");
    CHECK(has(b.command("300R\r"), "0300: 00\\\r"));
    CHECK(has(b.command("C680.C682\r"), "C680: 00 01 02"));
}

TEST(c800_puts_the_windows_and_the_screen_back_and_copies_the_flash_again)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const std::string lbl = read_file(EMU_BIOS_ROM ".lbl");
    const unsigned greeting = label(lbl, "GREETING");
    REQUIRE(greeting >= 0xC800);
    Device *ram_d = b.machine->find("ram_d");
    REQUIRE(ram_d != nullptr);
    ram_d->poke(0x3C000 + greeting + 1 - 0xC000, 'X'); // the RAM copy spoilt: "XACKPLANE"
    b.command("C681: 05\r");
    b.command("C483: 07\r");                     // layer 0 scrolled
    CHECK(has(b.until(GREETING, "C800R\r"), GREETING.c_str()));
    CHECK_EQ(b.bridge().window(1), 0x01);
    CHECK_EQ(b.bridge().window(3), 0x7F);
    CHECK_EQ(reg16(*b.machine->find<VideoCard>(), VideoCard::LAYER0 + VideoCard::Rev2::HSCROLL), 0);
}

TEST(the_cursor_stays_on_the_screen_whatever_is_in_its_zero_page)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("E3: 28\r");                       // VROW 40, past the bottom
    CHECK(b.machine->bus().peek(0xE3) < 30);
    b.command("C680\r");
    CHECK(b.find_row("C680: 00") >= 0);
}

TEST(the_screen_scrolls_whole_with_a_burst_limit)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C47E: 11\r");                     // DMA: a cycle back to the CPU every 2 bytes
    std::string keys;
    for (int i = 0; i < 12; ++i)
        keys += "FFFC.FFFD\r";
    b.command(keys);
    CHECK_EQ(b.row(29), std::string("_"));
    CHECK_EQ(b.row(28), std::string("FFFC: 00 C8"));
    CHECK_EQ(b.row(27), std::string(""));
    CHECK_EQ(b.row(26), std::string("FFFC.FFFD"));
    CHECK_EQ(b.row(25), std::string("FFFC: 00 C8"));
    size_t odd = 0;
    for (unsigned r = 0; r < 30; ++r)
        for (unsigned c = 0; c < 80; ++c)
            odd += b.attr(r, c) != (r == 29 && c == 0 ? 0x87 : 0x07);
    CHECK_EQ(odd, size_t{0});
}

TEST(the_demo_balls_bounce_off_the_bottom)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    start_demo(b);
    REQUIRE(past_fade(b)); // the demo under way, its fade done
    REQUIRE(b.machine->find<VideoCard>()->peek(VideoCard::CTRL) == 0x0F);
    const VideoCard *card = b.machine->find<VideoCard>();
    auto y = [&](unsigned n) { return int{card->card_peek(DEMO_SPR + n * 8 + 4)}; };
    std::vector<int> last;
    for (unsigned n = 0; n < 12; ++n)
        last.push_back(y(n));
    int lowest = 0, jump = 0;
    for (int f = 0; f < 60; ++f)
    {
        b.run(FRAME);
        for (unsigned n = 0; n < 12; ++n)
        {
            lowest = std::max(lowest, y(n));
            jump = std::max(jump, std::abs(y(n) - last[n]));
            last[n] = y(n);
        }
    }
    CHECK(lowest >= 224);                        // some reached the bottom...
    CHECK(jump <= 2);                            // ...and none jumped to the top
}

TEST(c800_after_a_bootsel_boot_starts_the_image_in_ram_again)
{
    Board b(true);
    REQUIRE(b.ok());
    const std::string flash = read_file(EMU_BIOS_ROM);
    Device *ram_d = b.machine->find("ram_d");
    Device *rom_a = b.machine->find("rom_a");
    REQUIRE(ram_d != nullptr && rom_a != nullptr && flash.size() == 0x80000u);
    for (uint32_t a = 0; a < 0x4000; ++a)
    {
        ram_d->poke(0x3C000 + a, static_cast<uint8_t>(flash[0x7C000 + a]));
        rom_a->poke(0x7C000 + a, 0xFF);        // no flash to go back to
    }
    b.reset();
    CHECK_EQ(b.until(GREETING), GREETING);
    CHECK(has(b.until(GREETING, "C800R\r"), GREETING.c_str()));
    CHECK_EQ(b.bridge().window(3), 0x7F);
    CHECK(has(b.command("C680.C684\r"), "C680: 00 01 02 7F 7F"));
}

TEST(break_stops_the_dma_and_quiets_what_would_interrupt)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    b.machine->find<UsbCard>()->key(0xE1, true);      // Shift: a USB key event, but no character
    b.machine->find<UsbCard>()->key(0xE1, false);
    const std::string keys = "C47E: 71\r"        // the master on
                             "C41D: 02\r"        // IEN: channel 1's terminal count interrupts...
                             "C418: 00 10 00\r"  // ...channel 1's block: a byte to $01000...
                             "C410: 00 00 00 00 01 00 0A 03\r" // ...memory to memory, at once
                             "C406: 01 01\r"     // channel 0's block: armed, as for the SD card
                             "C5B0: 01\r";       // USB: the key event interrupts
    b.command(keys);
    record(b, SoundFw::NOP, 1);                  // the sound card: a REPLY waiting, its event interrupt on
    dev(b).write(SoundCard3::IEN, SoundCard3::INT_EVT);
    REQUIRE(b.run_until([&] { return dev(b).irq(); }));
    REQUIRE(bus.irq());
    REQUIRE(b.machine->find<DmaController>()->peek_channel(0, DmaController::CTRL) & 1);
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK(!bus.irq());
    CHECK_EQ(bus.peek(0xC40D), 0);               // no terminal count left (STATUS)
    CHECK_EQ(b.machine->find<DmaController>()->peek_channel(0, DmaController::CTRL) & 1, 0);    // channel 0 stopped
    CHECK_EQ(bus.peek(0xC41D), 0);               // and channel 1's interrupt off (IEN)
    CHECK_EQ(bus.peek(0xC5B0), 0);
    CHECK_EQ(bus.peek(0xC50C), 0);               // the sound card's interrupt off (its RESET: IEN 0)
    // CLI; LDA #'Z'; JSR ECHO; SEI; JMP WOZMON: runs, rather than living in IRQ and RTI.
    const std::string lbl = read_file(EMU_BIOS_ROM ".lbl");
    const unsigned echo = label(lbl, "ECHO"), wozmon = label(lbl, "WOZMON");
    REQUIRE(echo >= 0xC800 && wozmon >= 0xC800);
    b.command("300: 58 A9 5A 20 " + hex(echo) + " " + hex(echo >> 8) + " 78 4C " + hex(wozmon) + " " +
              hex(wozmon >> 8) + "\r");
    CHECK(has(b.command("300R\r"), "0300: 58Z"));
}

namespace
{
    /// CLI; LDA #'Z'; JSR ECHO; SEI; JMP WOZMON at $0300, run with R: it prints, rather than living in IRQ
    /// and RTI, only if nothing is left interrupting.
    bool cli_runs(Board &b)
    {
        const std::string lbl = read_file(EMU_BIOS_ROM ".lbl");
        const unsigned echo = label(lbl, "ECHO"), wozmon = label(lbl, "WOZMON");
        if (echo < 0xC800 || wozmon < 0xC800)
            return false;
        b.command("300: 58 A9 5A 20 " + hex(echo) + " " + hex(echo >> 8) + " 78 4C " + hex(wozmon) + " " +
                  hex(wozmon >> 8) + "\r");
        return has(b.command("300R\r"), "0300: 58Z");
    }
} // namespace

TEST(break_turns_the_vias_interrupts_off)
{
    // A program's VIA timer left running and enabled: Break must leave it unable to interrupt (todo item 13).
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    const std::string keys = "C34B: 40\r"     // ACR: timer 1 free-running
                             "C34E: C0\r"     // IER: set timer 1's
                             "C344: 00 10\r"; // T1 $1000: writing the high byte starts it
    b.command(keys);
    REQUIRE(b.run_until([&] { return bus.irq(); })); // the timer's first time-out
    REQUIRE(bus.peek(0xC34E) == 0xC0);
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK(!bus.irq());
    CHECK_EQ(bus.peek(0xC34E), 0x80); // IER: none enabled (bit 7 reads 1)
    CHECK(bus.peek(0xC34D) & 0x40);   // the timer runs on: its flag is set, but can't interrupt
    CHECK(cli_runs(b));
}

TEST(break_clears_a_front_panel_key_already_pending)
{
    // The console card pulls /IRQ while ISR is set, whatever IEN says: Break clears it (todo item 13).
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    ConsoleCard *panel = b.machine->find<ConsoleCard>();
    REQUIRE(panel != nullptr);
    b.command("C718: 01\r");            // IEN: a key interrupts
    panel->press(ConsoleCard::LOAD_ADRS);
    REQUIRE(bus.irq());
    REQUIRE(bus.peek(0xC719) == 1);
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK(!bus.irq());
    CHECK_EQ(bus.peek(0xC719), 0);
    CHECK_EQ(bus.peek(0xC718), 0);
    CHECK(cli_runs(b));
}

TEST(break_clears_the_clocks_tick_and_the_time_runs_on)
{
    // The 1 Hz TICK is a flag (RTCCTL's TIE reads 0): Break's QUIET clears it, and the clock counts on.
    Board b;
    REQUIRE(b.ok());
    BackplaneBridge *bridge = b.machine->find<BackplaneBridge>();
    REQUIRE(bridge != nullptr);
    b.machine->bus().set_cpu_rate(1'000'000); // a second in a million cycles
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    b.run(1'100'000);                 // a second: TICK
    REQUIRE((bus.peek(0xC687) & 0x80) == 0x80);
    const uint8_t sec = bus.peek(0xC690);
    b.cpu->nmi();
    const unsigned wozmon = label(bios_labels(), "WOZMON");
    REQUIRE(b.run_until([&] { return b.cpu->regs().pc == wozmon; })); // Break's QUIET done, on its way to the prompt
    CHECK(!bus.irq());
    CHECK_EQ(bus.peek(0xC687) & 0x80, 0); // TICK cleared
    b.until("\\");                       // the prompt
    b.run(1'100'000);
    CHECK_NE(bus.peek(0xC690), sec);      // still counting
}

TEST(break_turns_the_bridge_s_tick_off)
{
    // N6 (hw/design.md, "Power-on, resets, Apple II mode and Break"): a program turns on revision 3's tick interrupt (TBCTL's MSIE)
    // and spins with interrupts off; Break (the ROM's QUIET) writes TBCTL $C0: MSIE off and both flags cleared, so
    // the monitor runs with no tick interrupting. Must fail with QUIET's TBCTL write removed.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    put_program(b, {0x78,                         // SEI
                    0xA9, 0x20, 0x8D, 0xA8, 0xC6, // LDA #MSIE; STA NB_TBCTL
                    0x4C, 0x06, 0x03});           // JMP *
    REQUIRE(b.run_until([&] { return b.cpu->regs().pc == 0x0306 && b.machine->bus().irq(); }, LIMIT, "300R\r"));
    REQUIRE((b.bridge().tbctl() & BackplaneBridge::TB_MSIE) != 0); // spinning, the tick interrupting
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK_EQ(b.bridge().tbctl() & BackplaneBridge::TB_MSIE, 0); // (MSF and OVR come back with the ticks: nothing acknowledges)
    CHECK(!b.machine->bus().irq());
    CHECK(cli_runs(b));
}

TEST(break_turns_the_mirror_off_and_the_divider_to_1)
{
    // North bridge revision 4: a program turns the millisecond mirror on (MIRCTL's MIRE) and sets the tick hook's
    // divider to 5, and spins with interrupts off; Break (the ROM's QUIET) puts MIRCTL to 0 and TBDIV to 1, as any
    // reset leaves them, so the monitor runs with no mirror request and MSF at every tick. Must fail with QUIET's
    // two writes removed.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    put_program(b, {0x78,                         // SEI
                    0xA9, 0x80, 0x8D, 0xAF, 0xC6, // LDA #MIRE; STA NB_MIRCTL
                    0xA9, 0x05, 0x8D, 0xB0, 0xC6, // LDA #5; STA NB_TBDIVL
                    0x9C, 0xB1, 0xC6,             // STZ NB_TBDIVH
                    0x4C, 0x0E, 0x03});           // JMP *
    REQUIRE(b.run_until([&] { return b.cpu->regs().pc == 0x030E; }, LIMIT, "300R\r"));
    REQUIRE(b.bridge().mirctl() & BackplaneBridge::MIR_MIRE); // (MLATE too: no channel takes the request)
    REQUIRE(b.bridge().tbdiv() == 5);
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK_EQ(b.bridge().mirctl(), 0);
    CHECK_EQ(b.bridge().tbdiv(), 1);
    CHECK(!b.bridge().mirror_request());
}

TEST(break_turns_the_window_shadow_off)
{
    // North bridge revision 4's shadow: a program sets SHCTL's SHE and spins with interrupts off; Break (the ROM's
    // QUIET) puts SHCTL to 0, so the monitor's IRQ (BRK) switches no window. Must fail with QUIET's SHCTL write
    // removed.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    put_program(b, {0x78,                         // SEI
                    0xA9, 0x80, 0x8D, 0xB2, 0xC6, // LDA #SHE; STA NB_SHCTL
                    0x4C, 0x06, 0x03});           // JMP *
    REQUIRE(b.run_until([&] { return b.cpu->regs().pc == 0x0306; }, LIMIT, "300R\r"));
    REQUIRE(b.bridge().shctl() & BackplaneBridge::SH_SHE);
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK_EQ(b.bridge().shctl() & BackplaneBridge::SH_SHE, 0);
    CHECK(cli_runs(b));
}

TEST(break_finds_the_screen_whatever_its_zero_page_says)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("E4: 00\r");                       // VOK: a program said there's no screen
    b.cpu->nmi();
    b.until("\\"); // the prompt
    CHECK_EQ(b.machine->bus().peek(0xE4), 0xFF);
    b.command("C680\r");
    CHECK(b.find_row("C680: 00") >= 0);
}

TEST(a_scroll_with_no_dma_controller_gives_up_rather_than_hangs)
{
    Board b(false, true, {}, "", {"dma"});
    REQUIRE(b.ok());
    b.reset();
    CHECK_EQ(b.until(GREETING), GREETING);
    b.command("E3: 1D FF\r");                    // the bottom row, and VOK set by a program
    CHECK(has(b.command("C680\r"), "C680: 00")); // a scroll that hung would never come back
}

TEST(break_during_a_burst_limited_scroll_stops_it)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C47E: 01\r");                     // a cycle back to the CPU every byte
    b.command("E3: 1D\r");                       // the cursor on the bottom row
    Decoder &bus = b.machine->bus();
    const DmaController &dma = *b.machine->find<DmaController>();
    REQUIRE(b.run_until([&] { return (dma.peek_channel(1, DmaController::CTRL) & 1) != 0; }, LIMIT,
                        "\r")); // a scroll under way (the port's channel 1)
    b.cpu->nmi();
    const unsigned wozmon = label(read_file(EMU_BIOS_ROM ".lbl"), "WOZMON");
    REQUIRE(b.run_until([&] { return b.cpu->regs().pc == wozmon; }));
    CHECK_EQ(dma.peek_channel(1, DmaController::CTRL) & 1, 0); // stopped by Break, not left to run
    CHECK_EQ(bus.peek(0xC4BE), 0);               // and the port's DRQ off
    b.until("\\"); // the monitor's prompt: SERSET, WOZMON's first, empties COM1's FIFO, so no key before it
    CHECK(has(b.command("C680\r"), "C680: 00"));
    CHECK_EQ(b.row(29), std::string("_"));
    CHECK_EQ(b.row(28), std::string("C680: 00"));
}

TEST(a_scroll_leaves_the_dma_master_enable_as_it_was)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C47E: 70\r");                     // DMA off, as a program may leave it
    b.command("E3: 1D\r");
    b.command("C680\r");
    CHECK_EQ(b.machine->bus().peek(0xC47E), 0x70);
    CHECK_EQ(b.row(29), std::string("_"));
    CHECK_EQ(b.row(28), std::string("C680: 00"));
}

TEST(the_demo_runs_with_the_dma_master_enable_off)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C47E: 70\r");
    start_demo(b);
    REQUIRE(past_fade(b)); // the demo under way, its fade done
    REQUIRE(b.machine->find<VideoCard>()->peek(VideoCard::CTRL) == 0x0F);
    CHECK_EQ(b.machine->find<VideoCard>()->card_peek(DEMO_SPR + 11 * 8 + 6), 0x18); // the sprite table, by port DMA
    CHECK_EQ(b.machine->find<VideoCard>()->card_peek(DEMO_RIPPLE + 239 * 256 + 255) & 0xF0, 0x50); // the ripple, too
    b.until("\\", "X"); // a key: the monitor's prompt
    CHECK_EQ(b.machine->bus().peek(0xC47E), 0x70);
}

TEST(c806_stops_a_programs_dma_before_its_fills)
{
    const std::string rom = fake_iie_rom("test_dma_iie.rom");
    Board b(false, true, {rom});
    std::remove(rom.c_str());
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C47E: 01\r");                     // a burst limit, so the monitor still runs...
    b.command("C420: 00 00 02 00 00 00 45 01\r");   // ...beside channel 2 feeding the sound card for ever
    REQUIRE(b.machine->find<DmaController>()->peek_channel(2, DmaController::CTRL) & 1);
    CHECK(to_apple(b, "C806R\r"));
    CHECK(b.bridge().apple());
    CHECK_EQ(b.cpu->regs().pc, 0xFA67);          // the IIe ROM's reset code ran
}

TEST(c806_stops_a_programs_channel_5_copy_before_its_fills)
{
    // B3, the owner's answer 11 (chapter 13: the clear aborts every channel, all eight, first). A program's
    // channel 5, memory to memory with AUTO, started by REQ while its master enable is off, is armed when C806
    // starts: ABORT $FF must stop it before C806 turns the master on for its fills. Must fail with apple.s's
    // ABORT cut to $0F: the copy then runs as the master comes on, over the fill's zero byte ($EBFFF), and
    // every fill writes its $A5 into the IIe's memory.
    const std::string rom = fake_iie_rom("test_dma_iie5.rom");
    Board b(false, true, {rom});
    std::remove(rom.c_str());
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    Decoder &bus = b.machine->bus();
    for (uint32_t i = 0; i < 16; ++i)
        bus.write_physical(0x60000 + i, 0xA5);  // the program's data, in bank 6 (the clear leaves it)
    b.command("C47E: 00\r");                     // BURST 0, the master off
    b.command("C458: F0 BF 0E\r");               // channel 5's DEST $0EBFF0: 16 bytes up to the fill's zero byte
    b.command("C450: 00 00 06 00 10 00 48 03\r");   // ADDR $060000, COUNT 16, AUTO memory to memory, REQ
    DmaController &dma = *b.machine->find<DmaController>();
    REQUIRE(dma.peek_channel(5, DmaController::CTRL) == (DmaController::ENABLE | DmaController::REQ));
    const unsigned apple = label(bios_labels(), "APPLE");
    bool entered = false, armed = false;
    b.on_step = [&] {
        if (!entered && b.cpu->regs().pc == apple)
        {
            entered = true;
            armed = dma.peek_channel(5, DmaController::CTRL) == (DmaController::ENABLE | DmaController::REQ) &&
                    bus.peek_physical(0xEBFF0) != 0xA5;
        }
    };
    CHECK(to_apple(b, "C806R\r"));
    b.on_step = nullptr;
    REQUIRE(entered && armed);                   // the premise: still armed, nothing copied, as C806 starts
    REQUIRE(b.bridge().apple());
    REQUIRE(b.cpu->regs().pc == 0xFA67);
    for (const uint32_t at : {0x02000u, 0x0FFFFu, 0x10000u, 0x23456u, 0x3FFFFu, 0x4D000u, 0x5DFFFu})
        CHECK_EQ(bus.peek_physical(at), 0x00);   // cleared
    CHECK_EQ(bus.peek_physical(0xEBFFF), 0x00);  // the fill's zero byte, untouched
}

TEST(a_scroll_and_break_leave_a_programs_control_as_they_found_it)
{
    // The scroll's port DMA (PORTJOB, channel 1: CONTROL saved for its master enable) and Break's QUIET (revision
    // 3: CONTROL not written) each leave CONTROL whole. Must fail if PORTJOB's restore is dropped, or QUIET writes
    // CONTROL: a program's BURST and master enable changed under it.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C47E: 50\r");                     // BURST 5, the master off: a program's
    b.command("E3: 1D\r");                       // the cursor on the bottom row
    b.command("C680\r");                         // so this scrolls the screen
    CHECK_EQ(b.row(29), std::string("_"));
    CHECK_EQ(b.row(28), std::string("C680: 00"));
    CHECK_EQ(b.machine->bus().peek(0xC47E), 0x50);
    b.cpu->nmi();                                // Break
    b.until("\\"); // the prompt
    CHECK_EQ(b.machine->bus().peek(0xC47E), 0x50);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(b.machine->find<DmaController>()->peek_channel(n, DmaController::CARD), DmaController::CARD_RESET[n]);
}

TEST(break_stops_and_clears_channels_4_to_7)
{
    // B3: Break's QUIET, seen to hold for channels 4-7. Channel 6 given a real terminal count (a 1-byte copy:
    // STATUS bit 6), channel 5 armed as a card channel with its IEN bit (single, CARD $05, which no card answers:
    // it waits). Break: channel 5 stopped (CTRL 0), IEN 0, every CARD at reset, STATUS 0, CONTROL as it was.
    // Must fail with QUIET's CARD loop from channel 3, its ABORT cut to $0F, or its STATUS write cut to $0F.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    DmaController &dma = *b.machine->find<DmaController>();
    b.command("C47E: 01\r");                     // BURST 0, the master on
    b.command("C468: 00 30 00\r");               // channel 6's DEST $003000
    b.command("C460: 00 31 00 00 01 00 08 03\r");   // ADDR $003100, COUNT 1, memory to memory, REQ: it runs
    REQUIRE(dma.peek(DmaController::STATUS) & 0x40); // (bit 1 too, by now: the scroll's port DMA, channel 1)
    REQUIRE(dma.peek_channel(6, DmaController::MODE) == DmaController::MEM_TO_MEM);
    b.command("C45C: 05\r");                     // channel 5's CARD: module 5, which no card answers
    b.command("C41D: 20\r");                     // IEN: channel 5's terminal count interrupts
    b.command("C450: 00 40 00 00 10 00 00 01\r");   // ADDR $4000, COUNT 16, single, card to memory; armed
    REQUIRE(dma.peek_channel(5, DmaController::CTRL) == DmaController::ENABLE);
    REQUIRE(dma.peek(DmaController::IEN) == 0x20);
    REQUIRE(dma.peek_channel(5, DmaController::CARD) == 0x05);
    REQUIRE(dma.peek(DmaController::STATUS) & 0x40);
    const uint8_t control = dma.peek(DmaController::CONTROL);
    b.cpu->nmi();                                // Break
    b.until("\\"); // the prompt
    CHECK_EQ(dma.peek_channel(5, DmaController::CTRL), 0x00);
    CHECK_EQ(dma.peek(DmaController::IEN), 0x00);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(dma.peek_channel(n, DmaController::CARD), DmaController::CARD_RESET[n]);
    CHECK_EQ(dma.peek(DmaController::STATUS), 0x00);
    CHECK_EQ(dma.peek(DmaController::CONTROL), control);
}

TEST(break_leaves_the_controller_idle)
{
    // DMA revision 3 (hw/design.md, "The DMA controller, revision 3": Break as revision 2's, the controller idle). Every channel armed,
    // IEN set for all eight and the millisecond mirror on before Break; after it ACTIVE 0, IEN 0, every CARD at its
    // reset module, MIRCTL reading 0 (QUIET's write of $40: the mirror off, MLATE cleared). Must fail with QUIET's
    // IEN write dropped (an enable a program left interrupting the monitor at the next terminal count).
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    DmaController &dma = *b.machine->find<DmaController>();
    Decoder &bus = b.machine->bus();
    // Between instructions, as a program would (the monitor's own scrolls use channel 1): the master off, so nothing
    // armed runs; every channel demand mode, card to memory, CARD module 5, ENABLE.
    bus.write(0xC47E, 0x70);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
    {
        const uint16_t at = static_cast<uint16_t>(0xC400 + DmaController::BLOCK_SIZE * n);
        bus.write(static_cast<uint16_t>(at + DmaController::MODE), DmaController::DEMAND | DmaController::TO_MEMORY);
        bus.write(static_cast<uint16_t>(at + DmaController::CARD), 0x05);
        bus.write(static_cast<uint16_t>(at + DmaController::CTRL), DmaController::ENABLE);
    }
    bus.write(0xC41D, 0xFF);                     // IEN: every channel
    bus.write(0xC6AF, 0x80);                     // MIRCTL: MIRE, the mirror on
    REQUIRE(dma.peek(DmaController::ACTIVE) == 0xFF);
    REQUIRE(dma.peek(DmaController::IEN) == 0xFF);
    REQUIRE(bus.peek(0xC6AF) & 0x80);
    b.cpu->nmi();                                // Break
    b.until("\\"); // the prompt
    CHECK_EQ(dma.peek(DmaController::ACTIVE), 0x00);
    CHECK_EQ(dma.peek(DmaController::IEN), 0x00);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(dma.peek_channel(n, DmaController::CARD), DmaController::CARD_RESET[n]);
    CHECK_EQ(bus.peek(0xC6AF), 0x00);
}

namespace
{
    /// The DMA controller as the bus's master, with the cycles it takes counted.
    struct CountingMaster : BusMaster
    {
        explicit CountingMaster(DmaController &d) : dma(d) {}
        unsigned take_bus(Decoder &bus) override
        {
            const unsigned c = dma.take_bus(bus);
            stolen += c;
            return c;
        }
        void reset() override { dma.reset(); }
        DmaController &dma;
        uint64_t stolen{0};
    };
} // namespace

TEST(apple_ii_mode_starts_with_the_dma_controller_as_reset_and_losing_no_cycle_to_it)
{
    // b2-plan.md §4 item 14 (chapter 13: Apple II mode takes no cycle for DMA). After C806R the /RESET pulse
    // leaves CONTROL $70 (the master off), every CARD at its reset module and REQ 0, and a card's request
    // costs nothing. Must fail if pulse_reset() leaves the poll's state, or a
    // request costs cycles with the master off.
    const std::string rom = fake_iie_rom("test_dma_apple.rom");
    Board b(false, true, {rom});
    std::remove(rom.c_str());
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    DmaController &dma = *b.machine->find<DmaController>();
    b.command("C47E: 01\r");                     // a burst limit, so the monitor still runs:
    b.command("C40C: 05\r");                     // channel 0's CARD moved to module 5, which no card answers
    b.command("C420: 00 00 02 00 00 00 45 01\r");   // channel 2 feeding the sound card for ever

    REQUIRE(dma.peek_channel(2, DmaController::CTRL) & 1);
    REQUIRE(dma.peek_channel(0, DmaController::CARD) == 0x05);
    CHECK(to_apple(b, "C806R\r"));
    REQUIRE(b.bridge().apple());
    REQUIRE(b.cpu->regs().pc == 0xFA67);
    CHECK_EQ(dma.peek(DmaController::CONTROL), 0x70);
    CHECK_EQ(dma.peek(DmaController::REQ_REG), 0x00);
    CHECK_EQ(dma.peek(DmaController::STATUS), 0x00);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
    {
        CHECK_EQ(dma.peek_channel(n, DmaController::CARD), DmaController::CARD_RESET[n]);
        CHECK_EQ(dma.peek_channel(n, DmaController::CTRL), 0x00);
    }
    Decoder &bus = b.machine->bus();
    CountingMaster counted(dma);
    bus.set_master(&counted);
    const uint64_t c0 = b.cpu->cycles();
    // A span, not a wait: the observation window, an Apple II frame (65 x 262 cycles) with the stand-in already at
    // its JMP *. Nothing is to happen in it (no cycle taken by DMA), so no condition can end it sooner.
    b.run(17'030);
    bus.set_master(&dma);
    std::printf("  Apple II mode: %llu cycles run, %llu taken by DMA\n",
                static_cast<unsigned long long>(b.cpu->cycles() - c0), static_cast<unsigned long long>(counted.stolen));
    CHECK_EQ(counted.stolen, uint64_t{0});
    CHECK_EQ(b.cpu->regs().pc, 0xFA67);          // the IIe ROM's loop, undisturbed
}

// --- golden frames (hw/video-rev2.md, "Emulator changes": the BIOS screen and the demo) -----------------
//
// Whole frames, hashed (FNV-1a over the pixels, as test_video's splash frames): any change to what the card
// draws for them, the BIOS's screen or the renderer, shows here. The hashes come from this emulator, never from a
// fixture. Each is taken at a fixed frame number, not a cycle count, so a BIOS that merely runs faster or slower
// keeps them; the cursor's and the caption's blink depend on that number too. The monitor's leaves out the banner,
// so a new BIOS version keeps it. A change that should change the picture fails it: look at the PPM the failure
// writes beside the test, and if it is right, put the hash it printed here. The demo's are a demo's pixels, a
// measurement: taken and compared only with OOE_MEASURE=1 (perf_ledger.h's measuring()), printed, never failing.

namespace
{
    /// From line `top` down (0: the whole frame).
    uint32_t frame_hash(const VideoCard &card, unsigned top = 0)
    {
        uint32_t h = 2166136261u;
        for (unsigned i = top * VideoCard::WIDTH; i < VideoCard::WIDTH * VideoCard::HEIGHT; ++i)
            h = (h ^ card.frame()[i]) * 16777619u;
        return h;
    }

    /// Run until the card has finished frame `n` (and not the next): frame() is that one.
    void run_to_frame(Board &b, uint64_t n)
    {
        const VideoCard &card = *b.machine->find<VideoCard>();
        while (card.frames() < n)
            b.run(cycles(FRAME, b) / 64);
    }

    /// The frame's hash is `want`; if not, say the new one and write the frame as golden-`name`.ppm to look at.
    bool golden(const VideoCard &card, const char *name, uint32_t want, unsigned top = 0)
    {
        const uint32_t got = frame_hash(card, top);
        if (got == want)
            return true;
        const std::string ppm = std::string("golden-") + name + ".ppm";
        std::printf("  golden frame %s: hash 0x%08X, want 0x%08X; the frame is in %s\n", name, got, want,
                    write_ppm(card, ppm) ? ppm.c_str() : "(not written)");
        return false;
    }

    constexpr uint64_t MONITOR_FRAME = 360;   // after the splash's 300, the cursor lit (frame / 16 even)
    /// The monitor's screen below the banner: text rows 0 (blank) and 1 (BACKPLANE BIOS n.nn) are lines 0-31,
    /// so a new version number leaves the hash alone.
    constexpr unsigned BELOW_BANNER = 2 * 16;
    constexpr uint32_t MONITOR_HASH = 0x4751DA17;
    constexpr uint32_t DEMO_FIRST_HASH = 0xA8005DC5;   // the demo's first frame, whole: the fade's level 0, black
    constexpr uint32_t DEMO_LIGHT_HASH = 0xA6F79AEF;   // the next: level 1, the first light
    constexpr uint32_t DEMO_SETTLED_HASH = 0x19C080E1; // 30 frames on: faded in, the balls under way

    /// With OOE_MEASURE=1, a demo frame's hash against the one recorded, printed (and the frame written if it
    /// differs); never a failure. Unset, nothing.
    void measure_frame(const VideoCard &card, const char *name, uint32_t recorded)
    {
        if (!measuring())
            return;
        if (golden(card, name, recorded))
            std::printf("  golden frame %s: as recorded\n", name);
    }
} // namespace

TEST(golden_frame_the_monitors_text_screen)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    CHECK_EQ(b.until(GREETING), GREETING);
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card != nullptr);
    REQUIRE(b.run_until([&] { return card->splash_frame() == -1; }, cycles(SPLASH_TIME, b))); // the splash's 5 s over
    REQUIRE(card->frames() < MONITOR_FRAME);
    run_to_frame(b, MONITOR_FRAME);
    CHECK_EQ(b.row(1), std::string("BACKPLANE BIOS 0.26"));
    CHECK(golden(*card, "monitor", MONITOR_HASH, BELOW_BANNER)); // rows 2-29: the prompt, the cursor, the rest
}

TEST(the_demos_screen_starts_in_a_blank_whole_and_in_colour)
{
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    const VideoCard *card = b.machine->find<VideoCard>();
    REQUIRE(card != nullptr);
    // CTRL turning $0F (display, both layers, sprites) starts the demo's screen. The demo writes it in a vertical
    // blank, where the bases it wrote before latch (line 480), so no frame is torn: the one before is black from
    // top to bottom (CTRL 0, the display off, since the demo started), and the next is the demo's, whole.
    bool on = false;
    uint64_t at = 0;
    unsigned line = 0;
    std::vector<uint32_t> before;
    b.on_step = [&] {
        if (!on && card->peek(VideoCard::CTRL) == 0x0F)
        {
            on = true;
            at = card->frames();
            line = card->beam_line();
            before.assign(card->frame(), card->frame() + VideoCard::WIDTH * VideoCard::HEIGHT);
        }
    };
    std::string out = b.type("C803R\r");
    for (int f = 0; f < 60 && !on; ++f)
        out += b.run(FRAME);
    b.on_step = nullptr;
    CHECK(out.find("C803: 4C\\") == std::string::npos); // C803 took the card
    REQUIRE(on);
    std::printf("  CTRL $0F at line %u, after frame %llu\n", line, static_cast<unsigned long long>(at));
    CHECK(line >= VideoCard::HEIGHT);            // in the vertical blank
    const uint32_t black = VideoCard::rgba(0x000);
    CHECK(std::all_of(before.begin(), before.end(), [black](uint32_t p) { return p == black; })); // not torn
    const uint64_t first = at + 1;
    run_to_frame(b, first);
    measure_frame(*card, "demo-first", DEMO_FIRST_HASH); // black: the fade's level 0 is a black palette
    run_to_frame(b, first + 1);
    measure_frame(*card, "demo-light", DEMO_LIGHT_HASH);
    run_to_frame(b, first + 30);
    CHECK(colours(*card) >= 12);
    measure_frame(*card, "demo-settled", DEMO_SETTLED_HASH);
}

// --- B7: the north bridge's WINnH, VECH and MAP's AP8 (step B7) --------------------------

namespace
{
    constexpr uint8_t APER_H = 0x0E; // the WINnH that reaches the aperture at $E00000

    /// WIN0H-WIN3H and VECH all 0, said if not.
    bool winh_clear(const BackplaneBridge &nb)
    {
        const bool clear = !nb.winh(0) && !nb.winh(1) && !nb.winh(2) && !nb.winh(3) && !nb.vech();
        if (!clear)
            std::printf("  WINnH %02X %02X %02X %02X, VECH %02X\n", nb.winh(0), nb.winh(1), nb.winh(2), nb.winh(3),
                        nb.vech());
        return clear;
    }

    /// A program at $0300 that sets the cursor to row 5, column 10, maps W2 on `win2h`:3, clears MAP if `map0`,
    /// prints 'Q' through ECHO ($C80F), stores WIN2H, WIN2 and MAP at $0310-$0312, then BRK (the monitor).
    std::vector<uint8_t> print_q(uint8_t win2h, bool map0)
    {
        std::vector<uint8_t> p;
        if (map0)
            p.insert(p.end(), {0x9C, 0xA5, 0xC6});               // STZ NB_MAP
        if (win2h)
            p.insert(p.end(), {0xA9, win2h, 0x8D, 0xA2, 0xC6}); // LDA #win2h; STA NB_WIN2H
        p.insert(p.end(), {0xA9, 0x03, 0x8D, 0x82, 0xC6,        // LDA #3; STA NB_WIN2
                           0xA9, 10, 0x85, 0xE2,                // LDA #10; STA VCOL
                           0xA9, 5, 0x85, 0xE3,                 // LDA #5; STA VROW
                           0xA9, 'Q', 0x20, 0x0F, 0xC8,         // LDA #'Q'; JSR ECHO
                           0xAD, 0xA2, 0xC6, 0x8D, 0x10, 0x03,  // LDA NB_WIN2H; STA $0310
                           0xAD, 0x82, 0xC6, 0x8D, 0x11, 0x03,  // LDA NB_WIN2; STA $0311
                           0xAD, 0xA5, 0xC6, 0x8D, 0x12, 0x03,  // LDA NB_MAP; STA $0312
                           0x00});                              // BRK
        return p;
    }

    /// Bank 8's RAM (as the backplane carries it, no redirect) filled with a pattern, or checked against it.
    void fill_bank8(Board &b)
    {
        for (uint32_t a = 0x80000; a < 0x90000; ++a)
            b.machine->bus().write_bus(a, static_cast<uint8_t>(a ^ a >> 8 ^ 0x5A));
    }
    bool bank8_kept(Board &b)
    {
        size_t differ = 0;
        for (uint32_t a = 0x80000; a < 0x90000; ++a)
            differ += b.machine->bus().peek_bus(a) != static_cast<uint8_t>(a ^ a >> 8 ^ 0x5A);
        if (differ)
            std::printf("  %zu bytes of bank 8's RAM changed\n", differ);
        return differ == 0;
    }
} // namespace

TEST(the_boot_clears_ap8_with_no_video_card_and_keeps_it_with_one)
{
    // R1. MAP resets to $01 whatever is fitted; BOOT2's NBSET writes it whole: 0 with no video card (bank
    // 8 is then RAM), 1 with one (bank 8 the aperture).
    {
        Board b(false, false);
        REQUIRE(b.ok());
        b.reset();
        CHECK_EQ(b.bridge().id(), 0xD4);
        CHECK_EQ(b.bridge().map(), 0x01);
        CHECK_EQ(b.until(GREETING), GREETING);
        CHECK_EQ(b.bridge().map(), 0x00);
        CHECK(winh_clear(b.bridge()));
        // A W1 block 32 write lands in bank 8's RAM (as the backplane carries it) and reads back.
        b.machine->bus().write_bus(0x80123, 0x00);
        CHECK(has(b.command("C681: 20\r4123: 5A\r4123\r"), "4123: 5A"));
        CHECK_EQ(b.machine->bus().peek_bus(0x80123), 0x5A); // W1 block 32, +$0123
        CHECK(has(b.command("C6A5\r"), "C6A5: 00"));
    }
    {
        Board b;
        REQUIRE(b.ok());
        b.reset();
        b.until(GREETING);
        CHECK_EQ(b.bridge().map(), 0x01);
        CHECK(winh_clear(b.bridge()));
        CHECK(b.find_row("BACKPLANE BIOS 0.26") >= 0); // the screen through the aperture's old address, as before
    }
}

TEST(break_clears_winnh_and_vech_and_sets_map_by_the_card)
{
    // R2. A program leaves WIN1H and WIN2H on $0E and MAP 0; Break (NMI) puts WIN0H-WIN3H and VECH to 0 and MAP to 1
    // with the card, 0 without. VECH 5 can't meet an NMI (the vector pull would take it), so a program that leaves it
    // goes to BREAK itself, as the demo's end does.
    const std::string lbl = read_file(EMU_BIOS_ROM ".lbl");
    const unsigned brk = label(lbl, "BREAK");
    REQUIRE(brk >= 0xC800);
    for (const bool video : {true, false})
    {
        std::printf("  %s\n", video ? "with the video card" : "with no video card");
        {
            Board b(false, video);
            REQUIRE(b.ok());
            b.reset();
            b.until(GREETING);
            put_program(b, {0xA9, APER_H, 0x8D, 0xA1, 0xC6,  // LDA #$0E; STA NB_WIN1H
                            0x8D, 0xA2, 0xC6,                // STA NB_WIN2H
                            0x9C, 0xA5, 0xC6,                // STZ NB_MAP
                            0x4C, 0x0B, 0x03});              // JMP *
            REQUIRE(b.run_until([&] { return b.cpu->regs().pc == 0x030B; }, LIMIT, "300R\r"));
            REQUIRE(b.bridge().winh(1) == APER_H);
            REQUIRE(b.bridge().map() == 0x00);
            b.cpu->nmi();
            b.until("\\"); // the prompt
            CHECK(winh_clear(b.bridge()));
            CHECK_EQ(b.bridge().map(), video ? 0x01 : 0x00);
            CHECK_EQ(b.bridge().window(1), 0x01);
        }
        {
            Board b(false, video);
            REQUIRE(b.ok());
            b.reset();
            b.until(GREETING);
            put_program(b, {0xA9, APER_H, 0x8D, 0xA1, 0xC6,  // LDA #$0E; STA NB_WIN1H
                            0xA9, 0x05, 0x8D, 0xA4, 0xC6,    // LDA #5; STA NB_VECH
                            0x9C, 0xA5, 0xC6,                // STZ NB_MAP
                            0x4C, static_cast<uint8_t>(brk), static_cast<uint8_t>(brk >> 8)}); // JMP BREAK
            CHECK(has(b.command("300R\r"), "\\"));
            CHECK(winh_clear(b.bridge()));
            CHECK_EQ(b.bridge().map(), video ? 0x01 : 0x00);
            CHECK(has(b.command("C681\r"), "C681: 01"));
        }
    }
}

TEST(vputc_draws_through_e00000_with_ap8_clear_and_puts_win2h_back)
{
    // R3. With MAP 0 (bank 8 RAM), VPUTC maps W2 on the aperture by WIN2H $0E, block 0: the character lands in card
    // memory ($002000 on), bank 8's RAM is never written, and a program's WIN2H and W2 come back as it left them,
    // 0 or $0E.
    for (const uint8_t win2h : {uint8_t{0}, APER_H})
    {
        std::printf("  the program's WIN2H %02X\n", win2h);
        Board b;
        REQUIRE(b.ok());
        REQUIRE(boot_past_splash(b));
        VideoCard *card = b.machine->find<VideoCard>();
        constexpr uint32_t CELL = 0x002000 + 5 * 160 + 10 * 2;
        card->card_poke(CELL, ' ');
        fill_bank8(b);
        put_program(b, print_q(win2h, true));
        CHECK(has(b.command("300R\r"), "Q"));
        CHECK_EQ(card->card_peek(CELL), 'Q');
        CHECK_EQ(b.machine->bus().peek_physical(0x0310), win2h); // WIN2H, W2 and MAP as the program left them
        CHECK_EQ(b.machine->bus().peek_physical(0x0311), 0x03);
        CHECK_EQ(b.machine->bus().peek_physical(0x0312), 0x00);
        CHECK(bank8_kept(b));
        CHECK_EQ(b.bridge().map(), 0x01); // BRK's BREAK: MAP back by the card
        CHECK(winh_clear(b.bridge()));
    }
}

TEST(c800r_with_winnh_and_vech_left_set_boots_with_w1_on_ram_block_1)
{
    // R9. C800R from the monitor with WIN1H and WIN2H on $0E and VECH 5 left: BOOT2's NBSET puts them to 0 before
    // the copy, so the boot, the splash and the monitor find W1 on RAM block 1, not the aperture's slot 1.
    Board b;
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    b.command("C6A1: 0E 0E 00 05\r");
    REQUIRE(b.bridge().winh(1) == APER_H);
    REQUIRE(b.bridge().vech() == 0x05);
    CHECK(has(b.until(GREETING, "C800R\r"), GREETING.c_str()));
    CHECK(winh_clear(b.bridge()));
    CHECK_EQ(b.bridge().window(1), 0x01);
    CHECK_EQ(b.bridge().map(), 0x01);
    b.machine->bus().write_bus(0x04123, 0x5C); // RAM block 1
    CHECK(has(b.command("4123\r"), "4123: 5C"));
}

TEST(c800r_with_win0h_left_set_runs_its_stub_in_ram_block_0)
{
    // R9, extended (B7 review round 1, R4). A program that leaves WIN0H on $0E (the aperture, the console's palette
    // at $E00000) or $03 (no memory: it reads $FF) and jumps to $C800: START clears WIN0H before it
    // copies its stub into zero page through W0 and runs it there, since BOOT2's NBSET comes only after the stub.
    // The program runs at $4000 (W1, RAM block 1), so its own fetches don't move with WIN0H.
    for (const uint8_t h : {APER_H, uint8_t{0x03}})
    {
        Board b;
        REQUIRE(b.ok());
        b.reset();
        b.until(GREETING);
        const std::vector<uint8_t> p = {0xA9, h, 0x8D, 0xA0, 0xC6, 0x4C, 0x00, 0xC8}; // STA NB_WIN0H; JMP $C800
        for (size_t i = 0; i < p.size(); ++i)
            b.machine->bus().write_bus(static_cast<uint32_t>(0x04000 + i), p[i]);
        struct StubFetch : CycleObserver
        {
            const BackplaneBridge *nb = nullptr;
            int seen = 0, moved = 0; // the stub's first fetch at $0000, and those with WIN0H not 0
            void on_cycle(const BusCycle &c) override
            {
                if (c.dma || !c.sync || c.addr != 0x0000)
                    return;
                ++seen;
                moved += nb->winh(0) != 0;
            }
        } fetch;
        fetch.nb = &b.bridge();
        b.cpu->set_observer(&fetch);
        const bool greeted = has(b.until(GREETING, "4000R\r"), GREETING.c_str());
        b.cpu->set_observer(nullptr);
        if (!greeted || fetch.moved != 0)
            std::printf("  WIN0H %02X: greeting %d, stub fetches %d, through WIN0H %d\n", h, greeted, fetch.seen,
                        fetch.moved);
        CHECK(greeted);
        CHECK(fetch.seen >= 1);
        CHECK_EQ(fetch.moved, 0);
        CHECK(winh_clear(b.bridge()));
        CHECK_EQ(b.bridge().window(1), 0x01);
        CHECK_EQ(b.bridge().map(), 0x01);
    }
}

TEST(c818_apple_ii_mode_with_win2h_left_on_0e_starts_the_image)
{
    // R11. A program that leaves WIN2H on $0E and calls $C818's $A1 with image 0: APPLE clears WIN0H-WIN2H
    // before it copies the IIe ROM into RAM block 59 through W2, so Apple II mode starts the image.
    const std::string zero = fake_iie_rom("test_b7_0.rom", 0x06, 0xB0);
    Board b(false, true, {}, "", {}, {zero, "", "", ""});
    std::remove(zero.c_str());
    REQUIRE(b.ok());
    b.reset();
    b.until(GREETING);
    std::vector<uint8_t> p = {0xA9, APER_H, 0x8D, 0xA2, 0xC6}; // LDA #$0E; STA NB_WIN2H
    const std::vector<uint8_t> call = c818_call(0, 0xA1);
    p.insert(p.end(), call.begin(), call.end());
    put_program(b, p);
    CHECK(to_apple(b, "300R\r"));
    CHECK(b.bridge().apple());
    CHECK_EQ(b.cpu->regs().pc, 0xFA67);                      // the stand-in's JMP *
    CHECK_EQ(b.machine->bus().peek_physical(0x00300), 0xB0); // image 0's mark
}

TEST(c818_apple_ii_mode_with_win0h_left_set_starts_the_image)
{
    // R11, extended (B7 review round 2, F1). A program that leaves WIN0H on $03 (no memory: it reads $FF, writes are
    // lost) or $0E (the aperture, the console's area at $E00000) and calls $C818's $A1 with image 0: APPLEN clears
    // WIN0H at its entry, before it keeps the image number in W0's zero page and FINDIMG's return
    // address on its stack, so Apple II mode starts the image and card memory is not written. The program runs at
    // $4000 (W1, RAM block 1), so its own fetches don't move with WIN0H.
    for (const uint8_t h : {uint8_t{0x03}, APER_H})
    {
        const std::string zero = fake_iie_rom("test_b7_0.rom", 0x06, 0xB0);
        Board b(false, true, {}, "", {}, {zero, "", "", ""});
        std::remove(zero.c_str());
        REQUIRE(b.ok());
        b.reset();
        b.until(GREETING);
        const std::vector<uint8_t> p = {0xA9, h,    0x8D, 0xA0, 0xC6, // LDA #h; STA NB_WIN0H
                                        0xA9, 0x00, 0xA2, 0xA1, 0xA0, 0x5A, // LDA #0; LDX #$A1; LDY #$5A
                                        0x4C, 0x18, 0xC8};                  // JMP $C818
        for (size_t i = 0; i < p.size(); ++i)
            b.machine->bus().write_bus(static_cast<uint32_t>(0x04000 + i), p[i]);
        VideoCard *card = b.machine->find<VideoCard>();
        for (uint32_t a = 0; a < 0x200; ++a)
            card->card_poke(a, 0x77);
        CHECK(to_apple(b, "4000R\r"));
        int written = 0; // card bytes $000-$1FF (W0's zero page and stack through WIN0H $0E) changed
        for (uint32_t a = 0; a < 0x200; ++a)
            written += card->card_peek(a) != 0x77;
        if (!b.bridge().apple() || written != 0)
            std::printf("  WIN0H %02X: apple %d, pc %04X, mark %02X, card bytes written %d\n", h, b.bridge().apple(),
                        b.cpu->regs().pc, b.machine->bus().peek_physical(0x00300), written);
        CHECK(b.bridge().apple());
        CHECK_EQ(b.cpu->regs().pc, 0xFA67);                      // the stand-in's JMP *
        CHECK_EQ(b.machine->bus().peek_physical(0x00300), 0xB0); // image 0's mark
        CHECK_EQ(written, 0);
    }
}

int main()
{
    if (!std::ifstream(EMU_BIOS_ROM))
    {
        std::printf("SKIP: %s not there (the OO-1 kit's, copied at configure: cmake/roms.cmake)\n", EMU_BIOS_ROM);
        return SKIP;
    }
    return run_all();
}
