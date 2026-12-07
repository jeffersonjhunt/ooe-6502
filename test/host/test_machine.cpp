/**
 * @file test_machine.cpp
 * @brief Machine descriptions: parsing, errors, and the Apple-1 map they build.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The Apple-1 cases are Phase 1's memory-map rules (formerly test_memory),
 * now checked on what a description actually builds rather than on a
 * hand-coded map.
 */

#include "harness.h"
#include "test_support.h"
#include "scratch.h"
#include "test_time.h"

#include "acia6551.h"
#include "backplane_bridge.h"
#include "console_card.h"
#include "cpu6502.h"
#include "dma_controller.h"
#include "flash.h"
#include "apple1.h"
#include "console.h"
#include "hd44780.h"
#include "machine.h"
#include "memory_devices.h"
#include "pia6821.h"
#include "ps2_keyboard.h"
#include "serial_card.h"
#include "sound_card3.h"
#include "via6522.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    /// @return the path of `name` in the suite's scratch directory (scratch.h)
    std::string tmp(const std::string &name)
    {
        static const ScratchDir dir("test_machine");
        return dir.file(name);
    }

    /// A `size`-byte image of 0x01, 0x02, ... in the suite's scratch directory. @return its path
    std::string image(const char *name, size_t size)
    {
        const std::string path = tmp(name);
        std::FILE *f = std::fopen(path.c_str(), "wb");
        CHECK(f != nullptr);
        if (f == nullptr)
            return path; // the machine then fails to load it, and the case says so
        for (size_t i = 0; i < size; ++i)
            std::fputc(static_cast<int>((i % 255) + 1), f);
        std::fclose(f);
        return path;
    }

    std::unique_ptr<Machine> build(const std::string &text, std::string &error, MachineOptions opt = {})
    {
        return Machine::build(text, "test.machine", opt, error);
    }

    /// The error a description produces (empty if it built).
    std::string error_of(const std::string &text, MachineOptions opt = {})
    {
        std::string error;
        build(text, error, opt);
        return error;
    }

    bool starts_with(const std::string &s, const char *prefix)
    {
        if (s.rfind(prefix, 0) == 0)
            return true;
        std::printf("  got: %s\n", s.c_str());
        return false;
    }
} // namespace

TEST(builds_the_apple1_map)
{
    const std::string rom = image("rom_32k.bin", 0x8000);
    std::string error;
    auto m = build("ram 0000-7FFF\n"
                   "rom 8000-FFFF " + rom + "\n"
                   "pia6821 D010-D013 name=terminal\n",
                   error);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->bus().mappings().size(), size_t{3});
    CHECK(m->find_as<Pia6821>("terminal") != nullptr);

    Decoder &bus = m->bus();
    bus.write(0x7FFF, 0x11);
    CHECK_EQ(bus.read(0x7FFF), 0x11);   // RAM
    const uint8_t before = bus.read(0xE000);
    bus.write(0xE000, static_cast<uint8_t>(~before));
    CHECK_EQ(bus.read(0xE000), before); // ROM is read-only to the CPU
    CHECK_EQ(bus.read(0x8000), 0x01);   // and holds the image from offset 0
    bus.write(0xD013, 0x04);
    CHECK_EQ(bus.read(0xD013), 0x04);   // the PIA is live inside the ROM's range
}

TEST(comments_blank_lines_and_dollar_addresses)
{
    std::string error;
    auto m = build("# a comment\n\n   ram $0000-$00FF   # trailing\n", error);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->bus().mappings()[0].last, 0xFFu);
}

TEST(module_and_irq_options)
{
    std::string error;
    auto m = build("ram 0000-7FFF module=0\npia6821 D000-D003 name=io module=6 irq\n", error);
    REQUIRE(m != nullptr);
    const auto &maps = m->bus().mappings();
    CHECK_EQ(maps[0].module, 0x0);
    CHECK(!maps[0].irq_wired);
    CHECK_EQ(maps[1].module, 0x6);
    CHECK(maps[1].irq_wired);
}

TEST(physical_addresses_above_64k)
{
    std::string error;
    auto m = build("ram 10000-1FFFF\n", error);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->bus().mappings()[0].first, 0x10000u);
    CHECK(starts_with(error_of("ram 0-1000000\n"), "test.machine:1: ram: want a range")); // past A23
}

TEST(dma_line_and_drq_option)
{
    // `drq` is a flag: the card's request reaches /DREQ, and a channel serves it by the module its CARD names
    // (dma_controller.h): `drq=N` is no option.
    std::string error;
    auto m = build("ram 0000-7FFF\ndma C400-C47F name=dma irq\npia6821 D000-D003 module=6 drq\n", error);
    REQUIRE(m != nullptr);
    CHECK(m->find_as<DmaController>("dma") != nullptr);
    CHECK(m->bus().mappings()[0].drq == Dreq::None);
    CHECK(m->bus().mappings()[2].drq == Dreq::Wired);
    CHECK_EQ(m->bus().mappings()[2].module, 0x6);
    // A line with no module ID (memory, no module=): wired to /DREQ, but no channel's CARD could name it. Refused.
    const std::string moduleless = error_of("pia6821 D000-D003 drq\n");
    CHECK(starts_with(moduleless, "test.machine:1: drq:"));
    CHECK(moduleless.find("module ID") != std::string::npos);
    CHECK_EQ(m->bus().read(0xC47F), 0x83);
    CHECK(starts_with(error_of("dma C400-C47F\ndma C500-C57F\n"), "test.machine:2: dma: only one"));
    CHECK(starts_with(error_of("ram 0-F drq=2\n"), "test.machine:1: unknown option 'drq'"));
    CHECK(starts_with(error_of("dma C400-C47F x.bin\n"), "test.machine:1: dma takes no image"));
}

TEST(console_line)
{
    std::string error;
    auto m = build("ram 0000-7FFF\nconsole C700-C77F name=console irq\n", error);
    REQUIRE(m != nullptr);
    CHECK(m->find<ConsoleCard>() != nullptr);
    CHECK(m->find<ConsoleCard>() == m->find_as<ConsoleCard>("console"));
    CHECK_EQ(m->bus().read(0xC77F), 0xE1);
    CHECK(build("ram 0000-7FFF\n", error)->find<ConsoleCard>() == nullptr);
    CHECK(starts_with(error_of("console C700-C77F\nconsole C780-C7FF\n"), "test.machine:2: console: only one"));
    CHECK(starts_with(error_of("console C700-C77F x.bin\n"), "test.machine:1: console takes no image"));
}

TEST(serial_line)
{
    // The serial card: at most one, a /WAIT cycle unless wait= says otherwise, the VIA on its module linked for
    // INTSTAT, and its COM1 the console's terminal when nothing is named `terminal`.
    std::string error;
    auto m = build("northbridge backplane\nram 00000-FFFFF\nserial 300-37F space=io name=serial irq drq\n"
                   "via6522 340-34F space=io name=via irq\n",
                   error);
    REQUIRE(m != nullptr);
    CHECK(m->find<SerialCard>() != nullptr);
    CHECK(m->find<SerialCard>() == m->find_as<SerialCard>("serial"));
    CHECK_EQ(m->bus().mappings()[m->bus().mappings().size() - 2].wait, SerialCard::WAIT);
    CHECK_EQ(m->bus().read(0xC37F), SerialCard::ID);
    CHECK(make_console(*m, error) != nullptr);
    auto w = build("serial 300-37F space=io wait=0\n", error);
    REQUIRE(w != nullptr);
    CHECK_EQ(w->bus().mappings()[0].wait, 0);
    CHECK(build("ram 0000-7FFF\n", error)->find<SerialCard>() == nullptr);
    CHECK(starts_with(error_of("serial 300-37F space=io\nserial 300-37F space=io\n"),
                      "test.machine:2: serial: only one per machine"));
    CHECK(starts_with(error_of("serial 300-37F space=io x.bin\n"), "test.machine:1: serial takes no image"));
    CHECK(error_of("flux 0-1\n").find("sd, serial, hd44780") != std::string::npos);
}

TEST(wait_option)
{
    std::string error;
    auto m = build("ram 0000-7FFF\nram 8000-80FF wait=3\n", error);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->bus().mappings()[0].wait, 0);
    CHECK_EQ(m->bus().mappings()[1].wait, 3);
    m->bus().read(0x8000);
    CHECK_EQ(m->bus().wait_states(), 3u);
    CHECK(starts_with(error_of("ram 0-F wait=16\n"), "test.machine:1: wait:"));
    CHECK(starts_with(error_of("ram 0-F wait=x\n"), "test.machine:1: wait:"));
    CHECK(starts_with(error_of("ram 0-F wait=\n"), "test.machine:1: wait:"));
}

TEST(spaces_and_the_northbridge_line)
{
    const std::string flash = image("flash_16.bin", 16);
    std::string error;
    auto m = build("northbridge backplane\n"
                   "ram 00000-FFFFF space=memory\n"
                   "rom 7FFF0-7FFFF space=flash " + flash + "\n"
                   "pia6821 300-303 space=io name=card\n"
                   "pia6821 500-503 space=io module=9\n",
                   error);
    if (!m)
        std::printf("  %s\n", error.c_str());
    REQUIRE(m != nullptr);
    const auto &maps = m->bus().mappings();
    REQUIRE(maps.size() == 6u);
    CHECK_EQ(maps[0].first, bus_address(Space::Io, 0x680)); // the bridge's own registers
    CHECK_EQ(maps[0].module, 0xD);
    CHECK_EQ(maps[1].first, bus_address(Space::Io, APPLE_IO)); // and Apple II mode's $C000-$CFFF
    CHECK_EQ(maps[3].first, bus_address(Space::Flash, 0x7FFF0));
    CHECK_EQ(maps[4].module, 0x6);                          // from its I/O block
    CHECK_EQ(maps[5].module, 0x9);                          // module= wins
    REQUIRE(m->find_as<BackplaneBridge>("northbridge") != nullptr);
    CHECK_EQ(m->bus().read(0xFFF0), 0x01);                  // W3 at reset: top of ROM A
    CHECK(m->bus().decode(0xC300)->device == m->find("card"));

    auto boot = build("northbridge backplane bootsel\nram 00000-FFFFF\n", error);
    REQUIRE(boot != nullptr);
    CHECK_EQ(boot->find_as<BackplaneBridge>("northbridge")->window(3), 0x3F);

    CHECK(starts_with(error_of("northbridge\n"), "test.machine:1: northbridge: want"));
    CHECK(starts_with(error_of("northbridge chipset\n"), "test.machine:1: northbridge: want"));
    CHECK(starts_with(error_of("northbridge backplane fast\n"), "test.machine:1: northbridge: want"));
    CHECK(starts_with(error_of("northbridge backplane\nnorthbridge backplane\n"),
                      "test.machine:2: northbridge: only one"));
    CHECK(starts_with(error_of("ram 0-F name=northbridge\nnorthbridge backplane\n"),
                      "test.machine:2: name 'northbridge' is already used"));
    CHECK(starts_with(error_of("ram 0-F space=disk\n"), "test.machine:1: space:"));
    CHECK(starts_with(error_of("ram 700-800 space=io\n"), "test.machine:1: ram: the I/O hole is 000-7FF"));
    // A card matches one module ID (PS0-PS3) and decodes A0-A6: no mapping spans two modules' blocks
    CHECK(starts_with(error_of("video 480-57F space=io\n"), "test.machine:1: video: 480-57F crosses"));
    CHECK(starts_with(error_of("ram 000-0FF space=io\n"), "test.machine:1: ram: 000-0FF crosses"));
}

TEST(the_sound_line_takes_memsize_and_no_revision)
{
    // The sound line: the device, revision 3, its only one (no rev=); memsize=2, 4 or 8 (MB), 8 the default.
    std::string error;
    auto with = [&error](const std::string &opts) {
        return build("northbridge backplane\nram 00000-FFFFF\nsound 500-57F space=io name=sound irq drq" + opts + "\n", error);
    };
    {
        auto m = with("");
        REQUIRE(m != nullptr);
        REQUIRE(m->find<SoundCard3>() != nullptr);
        CHECK_EQ(m->find<SoundCard3>()->peek(SoundCard3::MEMSIZE), 128);
        CHECK_EQ(m->find<SoundCard3>()->peek(SoundCard3::ID_REG), 0xA3);
    }
    std::unique_ptr<Machine> m;
    for (const char *mb : {"2", "4", "8"})
    {
        m = with(std::string(" memsize=") + mb);
        REQUIRE(m != nullptr);
        CHECK_EQ(m->find<SoundCard3>()->peek(SoundCard3::MEMSIZE), 16 * (mb[0] - '0'));
    }
    for (const char *bad : {" rev=3", " memsize=3", " memsize=16", " rev=0"})
    {
        CHECK(with(bad) == nullptr);
        std::printf("  %s: %s\n", bad, error.c_str());
    }
}

TEST(the_northbridge_line_takes_bootsel_and_rng_chip)
{
    std::string error;
    std::unique_ptr<Machine> m; // the latest built
    const auto bridge_of = [&error, &m](const std::string &line) -> const BackplaneBridge * {
        m = build(line + "\nram 00000-FFFFF\n", error);
        if (!m)
            std::printf("  %s\n", error.c_str());
        if (m)
            m->bus().reset(); // power-on: the random number chip's set-up
        return m ? m->find_as<BackplaneBridge>("northbridge") : nullptr;
    };
    const BackplaneBridge *b = bridge_of("northbridge backplane");
    REQUIRE(b != nullptr);
    CHECK_EQ(b->revision(), 4u);
    CHECK_EQ(b->id(), BackplaneBridge::ID);
    CHECK_EQ(b->peek(BackplaneBridge::ID_REG), 0xD4);
    CHECK_EQ(b->peek(BackplaneBridge::MAP), BackplaneBridge::MAP_AP8);
    CHECK_EQ(b->window(3), BackplaneBridge::RESET_TOP);
    CHECK_EQ(b->rngst() & (BackplaneBridge::RNG_CHIP | BackplaneBridge::RNG_LOCKED),
             BackplaneBridge::RNG_CHIP | BackplaneBridge::RNG_LOCKED); // locked, the default
    b = bridge_of("northbridge backplane rng_chip=unlocked bootsel"); // either order
    REQUIRE(b != nullptr);
    CHECK_EQ(b->window(3), 0x3F);
    CHECK_EQ(b->rngst() & (BackplaneBridge::RNG_CHIP | BackplaneBridge::RNG_LOCKED), BackplaneBridge::RNG_CHIP);
    b = bridge_of("northbridge backplane bootsel rng_chip=none");
    REQUIRE(b != nullptr);
    CHECK_EQ(b->window(3), 0x3F);
    CHECK_EQ(b->rngst() & BackplaneBridge::RNG_CHIP, 0);

    const std::string word = error_of("northbridge backplane revision=4\n"); // no such option: one revision
    CHECK(starts_with(word, "test.machine:1: northbridge: want"));
    CHECK(word.find("'revision=4'") != std::string::npos); // the token named
    CHECK(starts_with(error_of("northbridge backplane bootsel bootsel\n"), "test.machine:1: northbridge: want"));
    CHECK(starts_with(error_of("northbridge backplane rng_chip=none rng_chip=locked\n"),
                      "test.machine:1: northbridge: want"));
    CHECK(error_of("northbridge backplane rng_chip=maybe\n").find("'rng_chip=maybe'") != std::string::npos);
}

TEST(rom_override_replaces_only_the_first_rom)
{
    const std::string a = image("rom_a.bin", 16), b = image("rom_b.bin", 16);
    MachineOptions opt;
    opt.rom_override = b;
    std::string error;
    auto m = build("rom F000-F00F no_such.rom name=first\nrom F010-F01F " + a + " name=second\n", error, opt);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->find("first")->read(0), 0x01);  // came from rom_b, not no_such.rom
    CHECK(starts_with(error_of("ram 0000-00FF\n", opt), "test.machine: has no rom line"));
}

// §4 case 8 (step B5): the `flash` line, two chips, so an even size; rom_override reaches it as it does a `rom`
// line. Seen failing with rom_override taken only by a `rom` line.
TEST(a_flash_line_is_two_chips_and_takes_the_rom_override)
{
    const std::string a = image("flash_a.bin", 16), b = image("flash_b.bin", 16);
    std::string error;
    auto m = build("flash 8000-800F " + a + " name=f\n", error);
    REQUIRE(m != nullptr);
    REQUIRE(m->find_as<Flash>("f") != nullptr);
    REQUIRE(m->all<Flash>().size() == 1u);
    CHECK(m->all<Flash>()[0] == m->find_as<Flash>("f"));
    CHECK_EQ(m->bus().read(0x8003), 0x04);
    m->bus().write(0x8003, 0x00); // a lone store is no command: the array stays
    CHECK_EQ(m->bus().read(0x8003), 0x04);
    CHECK(starts_with(error_of("flash 8000-800E " + a + "\n"), "test.machine:1: flash: two chips"));
    CHECK(starts_with(error_of("flash 8000-800F\n"), "test.machine:1: flash: needs an image"));
    auto erased = build("flash 8000-800F -\n", error);
    REQUIRE(erased != nullptr);
    CHECK_EQ(erased->bus().read(0x8000), 0xFF);

    MachineOptions opt;
    opt.rom_override = b;
    auto o = build("flash F000-F00F no_such.rom name=first\nrom F010-F01F " + a + " name=second\n", error, opt);
    if (!o)
        std::printf("  %s\n", error.c_str());
    REQUIRE(o != nullptr);
    CHECK_EQ(o->find("first")->read(0), 0x01);  // the override, not no_such.rom
    CHECK(dynamic_cast<Flash *>(o->find("second")) == nullptr); // a rom line stays a Rom
}

// The CLI's clock (apps/emu/main.cpp, at start and on each change) is the bus's CPU domain, a speed picked
// (Decoder::set_cpu_rate()); every `flash` line's chips keep real time on the master tick, so a sector erase is
// 18 ms at whatever clock the CPU runs, in that clock's cycles.
TEST(set_cpu_rate_moves_every_flash_s_cycles)
{
    std::string error;
    auto m = build("flash 8000-800F - name=one\nflash 9000-900F - name=two\n", error);
    REQUIRE(m != nullptr);
    REQUIRE(m->all<Flash>().size() == 2u);
    const auto sector = [&m](size_t i) { return m->all<Flash>()[i]->busy_cycles(Flash::Op::SectorErase); };
    const uint64_t native = cycles(ms_ceil(18), *m); // the machine's clock, never set: the native one
    CHECK_EQ(sector(0), native); // 18 ms at the native clock a chip assumes until told (128,864 at 7.16 MHz)
    m->bus().set_cpu_rate(1'000'000); // the clock at start
    CHECK_EQ(m->cpu_hz(), 1'000'000u); // what the tests' durations are converted at
    CHECK_EQ(sector(0), 18'000u);
    CHECK_EQ(sector(1), 18'000u);
    m->bus().set_cpu_rate(2'000'000); // and changed
    CHECK_EQ(sector(0), 36'000u);
    CHECK_EQ(sector(1), 36'000u);
    CHECK_EQ(m->all<Flash>()[1]->busy_cycles(Flash::Op::Program), 28u);
    m->bus().set_cpu_rate(0);         // flat out: the machine's own clock again
    CHECK_EQ(sector(1), native);
}

TEST(errors_name_the_line)
{
    const std::string big = image("rom_17.bin", 17);
    CHECK(starts_with(error_of("ram 0000-00FF\nflux 0000-0001\n"), "test.machine:2: unknown type 'flux'"));
    CHECK(starts_with(error_of("ram 00FF-0000\n"), "test.machine:1: ram: want a range"));
    CHECK(starts_with(error_of("ram 0000-00FF module=10\n"), "test.machine:1: module:"));
    CHECK(starts_with(error_of("ram 0-F name=x\nram 10-1F name=x\n"), "test.machine:2: name 'x' is already used"));
    CHECK(starts_with(error_of("rom F000-FFFF\n"), "test.machine:1: rom: needs an image"));
    CHECK(starts_with(error_of("rom F000-FFFF no_such.rom\n"), "test.machine:1: rom: cannot load no_such.rom"));
    CHECK(starts_with(error_of("rom F000-F00F " + big + "\n"), "test.machine:1: rom: cannot load"));
    CHECK(starts_with(error_of("ram 0-F speed=fast\n"), "test.machine:1: unknown option 'speed'"));
    CHECK(starts_with(error_of("ram 0-F extra.bin\n"), "test.machine:1: ram takes no image"));
    CHECK(starts_with(error_of("cpu z80\n"), "test.machine:1: cpu:"));
    CHECK(starts_with(error_of("# nothing\n"), "test.machine: describes no devices"));
}

// Phase B, B-2b: the clock lines (machine.h). They build the machine's domains in the master tick, and a line the
// loader can't keep, or a clock a device needs and the file lacks, is refused naming the line.
TEST(clock_lines_build_the_domains_and_errors_name_the_line)
{
    const std::string master = "clock master hz=6300000000/22\n";
    const std::string oo1 = master + "clock osc ticks=20\nclock cpu ticks=35\nclock apple ticks=280 long=320/65\n";
    std::string error;
    auto m = build(oo1 + "clock disk2 ticks=140\nnorthbridge backplane\nram 00000-FFFFF\ndisk2 600-67F space=io\n", error);
    if (!m)
        std::printf("  %s\n", error.c_str());
    REQUIRE(m != nullptr);
    CHECK_EQ(m->clocks().size(), size_t{4});
    REQUIRE(m->clock("apple") != nullptr);
    CHECK(m->clock("apple")->kind() == timebase::ClockDomain::Kind::Patterned);
    CHECK_EQ(m->clock("apple")->time_of(65), uint64_t{64 * 280 + 320});
    CHECK_EQ(m->own_cpu_hz(), m->clock("cpu")->hz().floor());
    // Eater's 1 MHz, a rate; the Apple-1's 14.31818 MHz / 14, 280 ticks.
    auto eater = build("clock cpu hz=1000000\nram 0000-00FF\n", error);
    REQUIRE(eater != nullptr);
    CHECK(eater->clock("cpu")->kind() == timebase::ClockDomain::Kind::Rational);
    CHECK_EQ(eater->own_cpu_hz(), 1'000'000u);
    CHECK_EQ(eater->cpu_hz(), 1'000'000u);
    MachineOptions opt;
    opt.rom_override = image("rom_32k_clock.bin", 0x8000);
    auto apple = Machine::build(apple1::default_machine(), "apple1.machine", opt, error);
    REQUIRE(apple != nullptr);
    CHECK_EQ(apple->own_cpu_hz(), 1'022'727u);
    // No clock lines: no domains, and the rate as before them.
    auto bare = build("ram 0000-00FF\n", error);
    REQUIRE(bare != nullptr);
    CHECK(bare->clocks().empty());
    CHECK_EQ(bare->own_cpu_hz(), BARE_HZ);

    CHECK(starts_with(error_of("clock cpu\n"), "test.machine:1: clock: want"));
    CHECK(starts_with(error_of("clock cpu ticks=0\n"), "test.machine:1: clock cpu: ticks= wants"));
    CHECK(starts_with(error_of("clock cpu ticks=35 hz=1000000\n"), "test.machine:1: clock: want"));
    CHECK(starts_with(error_of("clock cpu long=320/65\n"), "test.machine:1: clock: want"));
    CHECK(starts_with(error_of("clock cpu ticks=280 long=320\n"), "test.machine:1: clock cpu: ticks= wants"));
    CHECK(starts_with(error_of("clock cpu speed=fast\n"), "test.machine:1: clock: want"));
    CHECK(starts_with(error_of("clock gpu ticks=4\n"), "test.machine:1: clock: unknown domain 'gpu'"));
    CHECK(starts_with(error_of("clock master hz=1000\n"), "test.machine:1: clock master: the emulator's master tick"));
    CHECK(starts_with(error_of("clock cpu hz=1000000\nclock cpu hz=1000000\n"), "test.machine:2: clock cpu: given twice"));
    CHECK(starts_with(error_of("clock cpu hz=10000000000\n"), "test.machine:1: clock cpu: not a clock"));
    CHECK(starts_with(error_of("ram 0-F\nclock cpu ticks=35\n"), "test.machine:2: clock: ticks= counts in the master"));
    CHECK(starts_with(error_of(master + "ram 0-F\n"), "test.machine: clock: no 'clock cpu' line"));
    CHECK(starts_with(error_of(master + "clock cpu ticks=35\nnorthbridge backplane\nram 0-F\n"),
                      "test.machine:3: northbridge: needs 'clock osc'"));
    CHECK(starts_with(error_of(oo1 + "northbridge backplane\nram 00000-FFFFF\ndisk2 600-67F space=io\n"),
                      "test.machine:7: disk2: needs 'clock disk2'"));
}

TEST(via_acia_and_peripherals)
{
    std::string error;
    auto m = build("via6522  6000-7FFF name=via irq\n"
                   "acia6551 5000-5FFF name=terminal\n"
                   "hd44780  name=lcd via=via data=PB0-3 rs=PB4 rw=PB5 e=PB6 size=20x4\n"
                   "ps2kbd   name=keyboard via=via data=PA0-7\n",
                   error);
    CHECK(m != nullptr);
    if (!m)
        return;
    auto *via = m->find_as<Via6522>("via");
    CHECK(via != nullptr);
    m->bus().write(0x7FF2, 0xAB); // DDRB through the last mirror of 16
    CHECK_EQ(via->ddr(Via6522::Port::B), 0xAB);
    CHECK(m->find_as<Acia6551>("terminal") != nullptr);
    const auto *lcd = m->find_peripheral<ViaLcd>("lcd");
    CHECK(lcd && lcd->lcd().columns() == 20 && lcd->lcd().rows() == 4);
    CHECK(m->find_peripheral<Ps2Keyboard>("keyboard") != nullptr);
    CHECK(m->find_peripheral<Ps2Keyboard>("lcd") == nullptr); // wrong type
    CHECK(make_console(*m, error) != nullptr);
}

TEST(peripheral_errors_name_the_line)
{
    const std::string via = "via6522 6000-600F name=via\n";
    CHECK(starts_with(error_of("hd44780 name=lcd via=nope data=PB0-7 rs=PA5 rw=PA6 e=PA7\n"),
                      "test.machine:1: hd44780: via=NAME must name a via6522"));
    CHECK(starts_with(error_of("ram 0-F name=r\nhd44780 via=r data=PB0-7 rs=PA5 rw=PA6 e=PA7\n"),
                      "test.machine:2: hd44780: via=NAME must name a via6522"));
    CHECK(starts_with(error_of(via + "hd44780 via=via data=PB0-5 rs=PA5 rw=PA6 e=PA7\n"),
                      "test.machine:2: hd44780: data= wants 4 or 8 pins"));
    CHECK(starts_with(error_of(via + "hd44780 via=via data=PB0-7 rs=PA5 rw=PA6\n"),
                      "test.machine:2: hd44780: rs=, rw= and e="));
    CHECK(starts_with(error_of(via + "hd44780 via=via data=PB0-7 rs=PC5 rw=PA6 e=PA7\n"),
                      "test.machine:2: hd44780: rs=, rw= and e="));
    CHECK(starts_with(error_of(via + "hd44780 via=via data=PB0-7 rs=PA5 rw=PA6 e=PA7 size=99x9\n"),
                      "test.machine:2: hd44780: size="));
    CHECK(starts_with(error_of(via + "hd44780 via=via data=PB0-7 rs=PA5 rw=PA6 e=PA7 colour=blue\n"),
                      "test.machine:2: hd44780: unknown option 'colour'"));
    CHECK(starts_with(error_of(via + "ps2kbd via=via data=PA0-3\n"), "test.machine:2: ps2kbd: data= wants 8 pins"));
    CHECK(starts_with(error_of(via + "ps2kbd via=via PA0-7\n"), "test.machine:2: ps2kbd: options are key=value"));
    CHECK(starts_with(error_of(via + "ps2kbd name=k via=via data=PA0-7\nps2kbd name=k via=via data=PA0-7\n"),
                      "test.machine:3: name 'k' is already used"));
    CHECK(starts_with(error_of("via6522 6000-600F x.rom\n"), "test.machine:1: via6522 takes no image"));
}

TEST(a_console_needs_something_to_talk_through)
{
    std::string error;
    auto bare = build("ram 0000-7FFF\n", error);
    CHECK(bare && make_console(*bare, error) == nullptr);
    CHECK(error.find("no 'terminal'") != std::string::npos);
    CHECK(error.find("no serial card") != std::string::npos);
    auto wrong = build("ram 0000-7FFF name=terminal\n", error);
    CHECK(wrong && make_console(*wrong, error) == nullptr);
    CHECK(error.find("must be a pia6821 or an acia6551") != std::string::npos);
}

TEST(a_full_keyboard_refuses_keys_so_a_paste_waits)
{
    // A PS/2 keyboard whose program never reads it fills its queue; a key it
    // cannot take must be refused (and not given to the serial line either),
    // so the host offers it again rather than losing it.
    std::string error;
    auto m = build("ram 0000-3FFF\nacia6551 5000-5FFF name=terminal\nvia6522 6000-7FFF name=via\n"
                   "ps2kbd name=keyboard via=via data=PA0-7\n",
                   error);
    REQUIRE(m != nullptr);
    auto console = make_console(*m, error);
    REQUIRE(console != nullptr);
    m->bus().write(0x600E, 0x80 | Via6522::IRQ_CA1); // the program listens for keys
    m->bus().write(0x5002, Acia6551::CMD_DTR);       // and on the serial line

    unsigned taken = 0;
    while (taken < 2000 && console->key('a'))
    {
        ++taken;
        m->bus().read(0x5000); // the serial line's program keeps up; the keyboard's does not
    }
    CHECK(taken > 0 && taken < 2000);
    CHECK(!console->key('b'));
    CHECK(!(m->bus().peek(0x5001) & Acia6551::STATUS_RDRF)); // RDRF clear: the refused key did not reach the ACIA either
    CHECK(console->key(0x01));              // no scan code: the keyboard is no reason to wait
}

TEST(builtin_default_is_the_apple1)
{
    // The compiled-in text is machines/apple1.machine. Its image name is
    // relative to the working directory, so point it at a scratch ROM.
    MachineOptions opt;
    opt.rom_override = image("rom_32k.bin", 0x8000);
    std::string error;
    auto m = Machine::build(apple1::default_machine(), "apple1.machine", opt, error);
    REQUIRE(m != nullptr);
    CHECK(m->find_as<Pia6821>(apple1::TERMINAL_PIA) != nullptr);
    CHECK_EQ(m->bus().mappings().size(), size_t{3});
}

TEST(cpu_line_picks_the_model)
{
    std::string error;
    auto m = build("cpu w65c02s\nram 0000-00FF\n", error);
    REQUIRE(m != nullptr);
    CHECK(m->cpu() == "w65c02s");
    auto d = build("ram 0000-00FF\n", error);
    REQUIRE(d != nullptr);
    CHECK(d->cpu() == "nmos6502"); // the default
}

TEST(load_reports_a_missing_file)
{
    std::string error;
    CHECK(Machine::load("no_such.machine", {}, error) == nullptr);
    CHECK(starts_with(error, "no_such.machine: cannot open"));
}

TEST(a_new_machine_boots_from_its_file_alone)
{
    // The clock proof (phase B, B-4): machines/clock-proof, a CPU, RAM, an ACIA and a ROM of a few bytes, at a clock
    // no other machine runs. Its ROM is found beside its file (the working directory is the build's), and its CPU
    // keeps the time its `clock cpu` line gives: 28 master ticks a cycle, 10.23 MHz.
    std::string error;
    auto m = Machine::load(EMU_CLOCK_PROOF, {}, error);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->own_cpu_hz(), 10'227'272u); // 6,300,000,000 / 22 / 28, floored
    CHECK_EQ(m->cpu_hz(), m->own_cpu_hz());
    auto console = make_console(*m, error);
    REQUIRE(console != nullptr);
    Cpu6502 cpu(m->bus(), Cpu6502::Model::W65C02S);
    m->bus().reset();
    cpu.reset();
    const uint64_t c0 = cpu.cycles(), t0 = m->bus().now_tick();
    const uint64_t second = cycles(seconds(1), *m);
    while (cpu.cycles() - c0 < second)
        cpu.step();
    // A second of its time: every cycle 28 master ticks on the bus's timeline, so 10,227,272 cycles are a second
    // to within one cycle.
    const uint64_t ran = cpu.cycles() - c0, ticks = m->bus().now_tick() - t0;
    CHECK_EQ(ticks, ran * 28);
    CHECK(ticks * timebase::MASTER_HZ.den >= timebase::MASTER_HZ.num); // a whole second or more
    CHECK(ticks * timebase::MASTER_HZ.den < timebase::MASTER_HZ.num + 28 * 8 * timebase::MASTER_HZ.den);
    std::string out;
    console->service();
    for (uint8_t ch = 0; console->output(ch);)
        out += static_cast<char>(ch);
    CHECK(out == "OK\r\n"); // it booted and answered on its line
    CHECK((m->bus().peek(0x00) | m->bus().peek(0x01) << 8) != 0); // and is counting
}

int main()
{
    return run_all();
}

// The `speeds` line (machine.h; the owner, 2026-12-07): the speeds the front ends offer, in the file's order, each
// native, max or whole Hz. A file without it offers the default, 1.02 MHz, Native and Max; a line the loader can't
// keep is refused naming the line.
TEST(the_speeds_line_lists_the_front_ends_speeds_and_a_bad_one_is_refused)
{
    using V = std::vector<uint32_t>;
    std::string error;
    auto plain = build("ram 0000-00FF\n", error);
    REQUIRE(plain != nullptr);
    CHECK(plain->speeds() == (V{1'020'484, Machine::SPEED_NATIVE, Machine::SPEED_MAX}));

    auto listed = build("speeds max 2000000 native 1020484  # a comment\nram 0000-00FF\n", error);
    if (!listed)
        std::printf("  %s\n", error.c_str());
    REQUIRE(listed != nullptr);
    CHECK(listed->speeds() == (V{Machine::SPEED_MAX, 2'000'000, Machine::SPEED_NATIVE, 1'020'484}));
    auto native_only = build("ram 0000-00FF\nspeeds native\n", error);
    REQUIRE(native_only != nullptr);
    CHECK(native_only->speeds() == (V{Machine::SPEED_NATIVE}));
    auto top = build("speeds native 4294967294\nram 0000-00FF\n", error);
    REQUIRE(top != nullptr);
    CHECK(top->speeds() == (V{Machine::SPEED_NATIVE, 4'294'967'294u}));

    const std::string ram = "ram 0000-00FF\n";
    CHECK(starts_with(error_of("speeds\n" + ram), "test.machine:1: speeds: want 'speeds ENTRY...'"));
    CHECK(starts_with(error_of(ram + "speeds native fast\n"), "test.machine:2: speeds: want 'speeds ENTRY...'"));
    CHECK(error_of(ram + "speeds native fast\n").find("not 'fast'") != std::string::npos);
    CHECK(starts_with(error_of("speeds native 1.79\n" + ram), "test.machine:1: speeds: want"));
    CHECK(starts_with(error_of("speeds native 0\n" + ram), "test.machine:1: speeds: want"));
    CHECK(starts_with(error_of("speeds native -1\n" + ram), "test.machine:1: speeds: want"));
    CHECK(starts_with(error_of("speeds native 4294967295\n" + ram), "test.machine:1: speeds: want"));
    CHECK(starts_with(error_of("speeds native hz=1000000\n" + ram), "test.machine:1: speeds: want"));
    CHECK(starts_with(error_of("speeds 1020484 max\n" + ram), "test.machine:1: speeds: no 'native'"));
    CHECK(starts_with(error_of("speeds native max native\n" + ram), "test.machine:1: speeds: 'native' given twice"));
    CHECK(starts_with(error_of("speeds native 1020484 1020484\n" + ram), "test.machine:1: speeds: '1020484' given twice"));
    CHECK(starts_with(error_of("speeds native\n" + ram + "speeds native max\n"), "test.machine:3: speeds: given twice"));
}
