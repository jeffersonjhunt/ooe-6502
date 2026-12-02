/**
 * @file test_backplane.cpp
 * @brief The backplane's north bridge, and machines/backplane.machine.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md is the spec: the windows and their ROM and RO bits, VEC on
 * vector pulls, the I/O hole ahead of the windows, the registers at $C680
 * with their reset values, and the /IACK interrupt poll. The last case
 * runs the boot sequence the design describes, as real 6502 code on the
 * shipped machine file: the BIOS starts in flash, copies itself into RAM
 * block 63 through W2, points W3 at the copy and carries on with no jump.
 */

#include "harness.h"

#include "backplane_bridge.h"
#include "cpu6502.h"
#include "decoder.h"
#include "machine.h"
#include "memory_devices.h"
#include "pia6821.h"
#include "sound_card3.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint16_t NB = 0xC680; ///< the north bridge's registers

    /// The bridge on a decoder with 1 MB of RAM, 1 MB of flash (ROM A and B)
    /// and its own registers, as backplane.machine wires it.
    struct Rig
    {
        explicit Rig(bool bootsel = false) : bridge(bootsel), bus(&bridge)
        {
            bridge.attach(&bus);
            bus.map({0x00000, 0xFFFFF, &ram, 0x0});
            bus.map({bus_address(Space::Flash, 0x00000), bus_address(Space::Flash, 0x7FFFF), &rom_a, 0x4});
            bus.map({bus_address(Space::Flash, 0x80000), bus_address(Space::Flash, 0xFFFFF), &rom_b, 0x5});
            bus.map({bus_address(Space::Io, BackplaneBridge::REGISTERS),
                     bus_address(Space::Io, BackplaneBridge::REGISTERS + 0x7F), &bridge, BackplaneBridge::MODULE});
            bus.reset();
        }

        BackplaneBridge bridge;
        Decoder bus;
        Ram ram{0x100000};
        Rom rom_a{0x80000}, rom_b{0x80000};
    };

    /// Records the module ID and physical address of every opcode fetch.
    struct Fetches : CycleObserver
    {
        explicit Fetches(const Decoder &d) : bus(d) {}
        void on_cycle(const BusCycle &c) override
        {
            if (c.sync)
                seen.push_back({c.addr, bus.last_access()});
        }
        struct Fetch
        {
            uint16_t cpu;
            Access access;
        };
        const Decoder &bus;
        std::vector<Fetch> seen;
    };
} // namespace

TEST(reset_maps_ram_blocks_0_to_2_and_the_top_of_rom_a)
{
    Rig r;
    CHECK_EQ(r.bridge.window(0), 0x00);
    CHECK_EQ(r.bridge.window(1), 0x01);
    CHECK_EQ(r.bridge.window(2), 0x02);
    CHECK_EQ(r.bridge.window(3), 0xDF);
    CHECK_EQ(r.bridge.vec(), 0xDF);
    CHECK_EQ(r.bus.route(0x1234).where, 0x01234u);
    CHECK_EQ(r.bus.route(0x5678).where, 0x05678u);
    CHECK_EQ(r.bus.route(0x9ABC).where, 0x09ABCu);
    const Route top = r.bus.route(0xFFFC);
    CHECK_EQ(top.where, bus_address(Space::Flash, 0x7FFFC));
    CHECK(!top.writable);
    CHECK_EQ(r.bus.module_at(0xE000), BackplaneBridge::MODULE); // memory by address: PS0-PS3 carry the bridge's D
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::ID_REG), 0xD4); // revision 4
}

TEST(bootsel_starts_with_w3_and_vec_on_ram_block_63)
{
    Rig r(true);
    CHECK_EQ(r.bridge.window(3), 0x3F);
    CHECK_EQ(r.bridge.vec(), 0x3F);
    CHECK_EQ(r.bus.route(0xFFFC).where, 0xFFFFCu);
    CHECK(r.bus.read(NB + BackplaneBridge::STATUS) & BackplaneBridge::STATUS_BOOTSEL);
}

TEST(status_reports_power_on_until_the_next_reset)
{
    Rig r;
    const uint8_t first = r.bus.read(NB + BackplaneBridge::STATUS);
    CHECK(first & BackplaneBridge::STATUS_POWER_ON);
    CHECK(!(first & BackplaneBridge::STATUS_BOOTSEL));
    CHECK_EQ(first >> 4, 4);
    r.bus.reset();
    CHECK(!(r.bus.read(NB + BackplaneBridge::STATUS) & BackplaneBridge::STATUS_POWER_ON));
}

TEST(any_block_appears_in_any_window)
{
    Rig r;
    r.bus.write(NB + 1, 0x3F);         // W1 = RAM block 63
    r.bus.write(0x4010, 0x5A);
    CHECK_EQ(r.ram.read(0xFC010), 0x5A);
    r.bus.write(NB + 0, 0x05);         // W0 = block 5: even zero page moves
    r.bus.write(0x0002, 0xC3);
    CHECK_EQ(r.ram.read(0x14002), 0xC3);
    CHECK_EQ(r.bus.read(NB + 0), 0x05); // window registers read back
    r.bus.write(NB + 0, 0x00);
    CHECK_EQ(r.bus.read(0x4010), 0x5A); // W1 still on block 63
}

TEST(read_only_window_drops_writes)
{
    Rig r;
    r.bus.write(NB + 2, 0x40 | 0x07);  // W2 = RAM block 7, read-only
    r.ram.write(0x1C000, 0x11);
    r.bus.write(0x8000, 0x99);
    CHECK_EQ(r.ram.read(0x1C000), 0x11);
    CHECK_EQ(r.bus.read(0x8000), 0x11);
    r.bus.poke(0x8000, 0x22);          // the loader still reaches it
    CHECK_EQ(r.ram.read(0x1C000), 0x22);
    r.bus.write(NB + 2, 0x07);         // clear RO: software can, by design
    r.bus.write(0x8000, 0x33);
    CHECK_EQ(r.ram.read(0x1C000), 0x33);
}

TEST(rom_bit_maps_rom_a_and_the_cartridge)
{
    Rig r;
    r.rom_a.poke(0x00000, 0xA0);
    r.rom_b.poke(0x00000, 0xB0);
    r.bus.write(NB + 1, 0x80 | 0);     // W1 = ROM A block 0
    CHECK_EQ(r.bus.read(0x4000), 0xA0);
    CHECK_EQ(r.bus.last_access().module, BackplaneBridge::MODULE);
    r.bus.write(NB + 1, 0x80 | 32);    // W1 = block 32: ROM B, the cartridge
    CHECK_EQ(r.bus.read(0x4000), 0xB0);
    CHECK_EQ(r.bus.last_access().module, BackplaneBridge::MODULE);
    CHECK_EQ(r.bus.last_access().physical, 0xF80000u);
    r.bus.write(0x4000, 0x00);         // flash ignores a CPU store anyway
    CHECK_EQ(r.rom_b.read(0), 0xB0);
}

TEST(io_hole_is_decoded_ahead_of_the_windows)
{
    Rig r;
    Ram card(0x80);
    r.bus.map({bus_address(Space::Io, 0x300), bus_address(Space::Io, 0x37F), &card, 0x6});
    r.bus.write(NB + 3, 0x3F);         // W3 = RAM: the hole still wins
    r.bus.write(0xC305, 0x42);
    CHECK_EQ(card.read(5), 0x42);
    CHECK_EQ(r.ram.read(0xFC305), 0x00);
    CHECK_EQ(r.bus.last_access().physical, 0x0C305u);
    CHECK_EQ(r.bus.last_access().module, 0x6);
    r.bus.write(0xC800, 0x24);         // just past the hole: W3
    CHECK_EQ(r.ram.read(0xFC800), 0x24);
    CHECK_EQ(r.bus.read(0xC000), Decoder::UNMAPPED_READ); // module 0's block: no registers
}

TEST(vector_pulls_go_through_vec)
{
    Rig r;
    r.bus.write(NB + 3, 0x05);         // W3 = RAM block 5, holding one IRQ vector
    r.ram.write(0x17FFE, 0x00);
    r.ram.write(0x17FFF, 0x20);
    r.rom_a.poke(0x7FFFE, 0x00);       // VEC still on the flash: another
    r.rom_a.poke(0x7FFFF, 0x30);
    Cpu6502 cpu(r.bus, Cpu6502::Model::W65C02S);
    Registers regs;
    regs.pc = 0x0200;
    regs.p = 0x20;                     // I clear
    cpu.set_regs(regs);
    cpu.irq();
    CHECK_EQ(cpu.regs().pc, 0x3000);   // the vector came through VEC
    CHECK_EQ(r.bus.read(0xFFFE), 0x00);
    CHECK_EQ(r.bus.read(0xFFFF), 0x20); // an ordinary read sees W3
    r.bus.write(NB + 4, 0x05);         // VEC = W3's block: the OS's choice
    cpu.set_regs(regs);
    cpu.irq();
    CHECK_EQ(cpu.regs().pc, 0x2000);
}

// --- revision 3's common hole (N15, the hole plan's H2; hw/design.md, "The common hole") ------

namespace
{
    constexpr uint16_t HOLE = NB + BackplaneBridge::HOLE;
    constexpr uint8_t HOLE_ON_20 = BackplaneBridge::HOLE_EN | 20; ///< EN, RO clear, block 20
    constexpr uint32_t HOLE_20 = 20 * 0x4000 + 0x3800;            ///< block 20's top 2 KB
} // namespace

TEST(the_hole_is_off_after_every_reset)
{
    // H1. Power-on, a hard reset, /BOOTSEL and the /RESET pulse each leave HOLE $00 and $F800 W3's. Must fail with EN
    // kept through the /RESET pulse.
    Rig r;
    r.rom_a.poke(0x7F800, 0xA5); // W3 at reset: ROM A's top block, $DF
    CHECK_EQ(r.bus.read(HOLE), 0x00); // power-on
    r.bus.write(HOLE, HOLE_ON_20);
    CHECK_EQ(r.bus.read(HOLE), HOLE_ON_20); // as written
    r.bus.pulse_reset();
    CHECK_EQ(r.bus.read(HOLE), 0x00);
    CHECK_EQ(r.bus.read(0xF800), 0xA5);
    r.bus.write(HOLE, HOLE_ON_20);
    r.bus.reset(); // a hard reset
    CHECK_EQ(r.bus.read(HOLE), 0x00);
    CHECK_EQ(r.bus.read(0xF800), 0xA5);
    Rig b(true); // /BOOTSEL: W3 on RAM block 63
    b.ram.write(0xFF800, 0x3C);
    b.bus.write(HOLE, HOLE_ON_20);
    b.bus.reset();
    CHECK_EQ(b.bus.read(HOLE), 0x00);
    CHECK_EQ(b.bus.read(0xF800), 0x3C);
}

TEST(the_hole_maps_f800_to_ffff_whatever_w3_holds)
{
    // H2. W3 on RAM block 5, on the flash (its ROM bit), and on block 5 with WIN3H set: $F800, $FC00 and $FFFF read
    // and write block 20's top 2 KB; $F7FF stays W3's; $C7FF is the I/O hole's. Must fail with A11 left out ($F000 up
    // taken), WIN3H applied to the hole, or W3's ROM bit applied to it.
    Rig r;
    r.bus.write(NB + 3, 0x05); // W3 = RAM block 5
    r.bus.write(HOLE, HOLE_ON_20);
    const uint16_t at[] = {0xF800, 0xFC00, 0xFFFF};
    uint8_t v = 0x10;
    for (uint16_t a : at)
    {
        r.bus.write(a, v);
        CHECK_EQ(r.ram.read(HOLE_20 + (a & 0x7FF)), v);
        CHECK_EQ(r.ram.read(0x14000 + (a & 0x3FFF)), 0x00); // block 5's own top, untouched
        CHECK_EQ(r.bus.read(a), v);
        ++v;
    }
    r.bus.write(0xF7FF, 0x5A); // just below: W3's block 5
    CHECK_EQ(r.ram.read(0x14000 + 0x37FF), 0x5A);
    CHECK_EQ(r.ram.read(HOLE_20 - 1), 0x00);
    r.bus.write(0xF000, 0x6B); // $F000-$F7FF is W3's too
    CHECK_EQ(r.ram.read(0x14000 + 0x3000), 0x6B);
    r.bus.write(0xC7FF, 0x7C); // the I/O hole, decoded first
    CHECK_EQ(r.ram.read(0x14000 + 0x07FF), 0x00);
    r.rom_a.poke(0x7F800, 0xA5);
    r.bus.write(NB + 3, 0x80 | 31); // W3 = ROM A's top block: its ROM bit doesn't reach the hole
    CHECK_EQ(r.bus.read(0xF800), 0x10);
    r.bus.write(0xF801, 0x21);
    CHECK_EQ(r.ram.read(HOLE_20 + 1), 0x21);
    r.bus.write(NB + 3, 0x05);
    r.bus.write(NB + BackplaneBridge::WIN0H + 3, 0x01); // WIN3H 1: A20 for W3, not for the hole
    CHECK_EQ(r.bus.read(0xFC00), 0x11);
    CHECK_EQ(r.bus.last_access().physical, HOLE_20 + 0x400u);
}

TEST(vector_pulls_come_from_the_hole)
{
    // H3. VEC on the flash and EN set: a vector pull reads the hole. Must fail with VEC's choice ahead of the hole.
    Rig r;
    r.rom_a.poke(0x7FFFE, 0x00); // VEC at reset: the flash's top block, one IRQ vector
    r.rom_a.poke(0x7FFFF, 0x30);
    r.ram.write(HOLE_20 + 0x7FE, 0x00); // the hole's: another
    r.ram.write(HOLE_20 + 0x7FF, 0x40);
    r.bus.write(HOLE, HOLE_ON_20);
    Cpu6502 cpu(r.bus, Cpu6502::Model::W65C02S);
    Registers regs;
    regs.pc = 0x0200;
    regs.p = 0x20; // I clear
    cpu.set_regs(regs);
    cpu.irq();
    CHECK_EQ(cpu.regs().pc, 0x4000);
}

TEST(the_hole_s_ro_drops_writes_and_w3_s_does_not_reach_it)
{
    // H4. HOLE's RO set: a write is dropped; W3's RO set with HOLE's clear: a write lands. Must fail with W3's RO
    // used in the hole.
    Rig r;
    r.ram.write(HOLE_20, 0x11);
    r.bus.write(HOLE, HOLE_ON_20 | BackplaneBridge::HOLE_RO);
    r.bus.write(0xF800, 0x22);
    CHECK_EQ(r.ram.read(HOLE_20), 0x11);
    CHECK_EQ(r.bus.read(0xF800), 0x11);
    r.bus.write(NB + 3, 0x40 | 0x05); // W3 = RAM block 5, read-only
    r.bus.write(HOLE, HOLE_ON_20);
    r.bus.write(0xF800, 0x33); // FARCALL's operand write
    CHECK_EQ(r.ram.read(HOLE_20), 0x33);
}

TEST(dma_and_the_cpu_see_the_same_hole)
{
    // H5. A physical write (as DMA makes, or the console card) into block 20's $3800 is read at CPU $F800, and a CPU
    // write at $F900 is at physical $53900: one RAM, not a store of the hole's own. Must fail with the hole modelled
    // as its own 2 KB.
    Rig r;
    r.bus.write(HOLE, HOLE_ON_20);
    r.bus.write_physical(HOLE_20, 0x77);
    CHECK_EQ(r.bus.read(0xF800), 0x77);
    r.bus.write(0xF900, 0x66);
    CHECK_EQ(r.bus.peek_physical(HOLE_20 + 0x100), 0x66);
}

TEST(irq_poll_reads_0_for_interrupting_modules)
{
    Rig r;
    Pia6821 serial, video, unwired;
    for (Pia6821 *p : {&serial, &video, &unwired})
        p->write(1, Pia6821::CR_IRQ1_ENABLE);
    r.bus.map({bus_address(Space::Io, 0x300), bus_address(Space::Io, 0x303), &serial, 0x6, true});
    r.bus.map({bus_address(Space::Io, 0x500), bus_address(Space::Io, 0x503), &video, 0xA, true});
    r.bus.map({bus_address(Space::Io, 0x380), bus_address(Space::Io, 0x383), &unwired, 0x7, false});
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::IRQL), 0xFF);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::IRQH), 0xFF);
    serial.strobe_ca1();
    video.strobe_ca1();
    unwired.strobe_ca1();              // no IRQ wire: not on the poll either
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::IRQL), 0xBF);  // bit 6
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::IRQH), 0xFB);  // bit 2: ID A
}

TEST(wait_registers_keep_their_values_and_slow_nothing)
{
    // Step B2 (hw/design.md, "Wait states and the read budget"): every wait state comes by /WAIT, so WAIT0-3 are
    // storage, reserved for a turbo, that no cycle obeys.
    Rig r;
    Ram serial(0x80), storage(0x80);
    r.bus.map({bus_address(Space::Io, 0x300), bus_address(Space::Io, 0x37F), &serial, 0x6});
    r.bus.map({bus_address(Space::Io, 0x380), bus_address(Space::Io, 0x3FF), &storage, 0x7});
    r.bus.write(NB + BackplaneBridge::WAIT0 + 1, 0x20); // once WAIT1: ID 6, 2 wait states
    r.bus.read(0xC300);
    CHECK_EQ(r.bus.wait_states(), 0u);
    r.bus.write(NB + BackplaneBridge::WAIT0, 0x03);     // once WAIT0: ID 0, RAM A, 3
    const uint64_t before = r.bus.now();
    r.bus.read(0x1000);
    CHECK_EQ(r.bus.now() - before, 1u);
    r.bus.write(NB + BackplaneBridge::WAIT0 + 3, 0xC0);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0), 0x03); // each reads back what was written
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0 + 1), 0x20);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0 + 2), 0x00);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0 + 3), 0xC0);
    r.bus.reset();
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0 + 3), 0x00); // and reset clears them
}

TEST(a_card_holding_wait_stretches_the_cpus_access_to_it_behind_the_bridge)
{
    // /WAIT: the slow card pulls it for its `wait` cycles, and the north bridge holds the CPU with RDY for them.
    // Only that card's accesses are held; memory, chosen by address, isn't.
    Rig r;
    Ram slow(0x80), fast(0x80);
    r.bus.map({bus_address(Space::Io, 0x300), bus_address(Space::Io, 0x37F), &slow, 0x6, false, 2});
    r.bus.map({bus_address(Space::Io, 0x380), bus_address(Space::Io, 0x3FF), &fast, 0x7});
    uint64_t before = r.bus.now();
    r.bus.write(0xC300, 0x5A);
    CHECK_EQ(r.bus.wait_states(), 2u);
    CHECK_EQ(r.bus.now() - before, 3u);
    CHECK_EQ(slow.peek(0), 0x5A);                     // written once, at the end
    before = r.bus.now();
    CHECK_EQ(r.bus.read(0xC300), 0x5A);
    CHECK_EQ(r.bus.now() - before, 3u);
    r.bus.read(0xC380);
    CHECK_EQ(r.bus.wait_states(), 0u);
    before = r.bus.now();
    r.bus.read(0x1000);
    CHECK_EQ(r.bus.now() - before, 1u);
}

TEST(mode_wait_and_unused_registers)
{
    Rig r;
    r.bus.write(NB + BackplaneBridge::MODE, BackplaneBridge::MODE_TURBO);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::MODE), BackplaneBridge::MODE_TURBO); // kept, not modelled
    r.bus.write(NB + BackplaneBridge::MODE, 0xFE);          // reserved bits: not stored
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::MODE), BackplaneBridge::MODE_TURBO);
    CHECK(!r.bridge.apple());                               // APPLE: test_apple
    r.bus.write(NB + BackplaneBridge::WAIT0 + 3, 0x5A);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0 + 3), 0x5A);
    r.bus.write(NB + BackplaneBridge::STATUS, 0x00);         // read-only
    CHECK(r.bus.read(NB + BackplaneBridge::STATUS) & BackplaneBridge::STATUS_POWER_ON);
    CHECK_EQ(r.bus.read(NB + 0x0E), 0xFF); // $07 is RTCCTL: test_rtc
    CHECK_EQ(r.bus.read(NB + 0x40), 0xFF);
    r.bus.reset();
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::WAIT0 + 3), 0x00);
}

TEST(bios_shadows_itself_into_ram_and_keeps_running)
{
    // The BIOS boot of hw/design.md, at $C800 in the top block of ROM A.
    const std::vector<uint8_t> bios = {
        0xA9, 0x3F,       // C800 LDA #$3F
        0x8D, 0x82, 0xC6, // C802 STA WIN2     W2 = RAM block 63
        0x64, 0x00,       // C805 STZ $00
        0x64, 0x02,       // C807 STZ $02
        0xA9, 0xC8,       // C809 LDA #$C8
        0x85, 0x01,       // C80B STA $01      from $C800 (W3: flash)
        0xA9, 0x88,       // C80D LDA #$88
        0x85, 0x03,       // C80F STA $03      to $8800 (W2: RAM block 63)
        0xA0, 0x00,       // C811 LDY #0
        0xB1, 0x00,       // C813 LDA ($00),Y
        0x91, 0x02,       // C815 STA ($02),Y
        0xC8,             // C817 INY
        0xD0, 0xF9,       // C818 BNE $C813
        0xE6, 0x03,       // C81A INC $03
        0xE6, 0x01,       // C81C INC $01      $FF -> $00 after the last page
        0xD0, 0xF3,       // C81E BNE $C813
        0xA9, 0x7F,       // C820 LDA #$7F     RAM block 63, read-only
        0x8D, 0x83, 0xC6, // C822 STA WIN3     now running the copy
        0x8D, 0x84, 0xC6, // C825 STA VEC
        0xA9, 0x55,       // C828 LDA #$55
        0x8D, 0x00, 0xD0, // C82A STA $D000    read-only: dropped
        0xAD, 0x00, 0xD0, // C82D LDA $D000
        0x8D, 0x00, 0x02, // C830 STA $0200
        0xA9, 0xAA,       // C833 LDA #$AA
        0x8D, 0x01, 0x02, // C835 STA $0201    got here
        0xDB,             // C838 STP
    };
    std::vector<uint8_t> flash(0x80000, 0xFF);
    const size_t block31 = 0x7C000;
    for (size_t i = 0; i < bios.size(); ++i)
        flash[block31 + 0x0800 + i] = bios[i];
    flash[block31 + 0x1000] = 0x42;    // $D000 in the copy
    flash[block31 + 0x3FFC] = 0x00;    // reset vector: $C800
    flash[block31 + 0x3FFD] = 0xC8;
    const char *image = "backplane_bios.rom";
    std::FILE *f = std::fopen(image, "wb");
    REQUIRE(f != nullptr);
    std::fwrite(flash.data(), 1, flash.size(), f);
    std::fclose(f);

    MachineOptions opt;
    opt.rom_override = image;
    std::string error;
    auto m = Machine::load(EMU_MACHINE_DIR "/backplane.machine", opt, error);
    if (!m)
        std::printf("  %s\n", error.c_str());
    REQUIRE(m != nullptr);
    REQUIRE(m->cpu() == "w65c02s");
    REQUIRE(m->find_as<BackplaneBridge>("northbridge") != nullptr);
    REQUIRE(m->find<SoundCard3>() != nullptr);
    Decoder &bus = m->bus();
    CHECK_EQ(bus.peek(0xC57F), 0xA3); // the sound card, module A, revision 3

    Cpu6502 cpu(bus, Cpu6502::Model::W65C02S);
    Fetches fetches(bus);
    cpu.set_observer(&fetches);
    bus.reset();
    cpu.reset();
    CHECK_EQ(cpu.regs().pc, 0xC800);   // vector from the flash, through VEC
    for (int i = 0; i < 1'000'000 && cpu.state() != Cpu6502::State::Stopped; ++i)
        cpu.step();
    REQUIRE(cpu.state() == Cpu6502::State::Stopped);

    CHECK_EQ(bus.peek(0x0201), 0xAA);
    CHECK_EQ(bus.peek(0x0200), 0x42);  // the copy's byte, not the dropped $55
    const auto *bridge = m->find_as<BackplaneBridge>("northbridge");
    CHECK_EQ(bridge->window(3), 0x7F);
    CHECK_EQ(bridge->vec(), 0x7F);
    auto *ram_d = m->find("ram_d");    // C0000-FFFFF: block 63 is its top 16 KB
    REQUIRE(ram_d != nullptr);
    for (uint32_t a = 0x0800; a < 0x4000; ++a)
    {
        if (ram_d->peek(0x3C000 + a) != flash[block31 + a])
        {
            std::printf("  copy differs at $%04X\n", 0xC000 + a);
            CHECK(false);
            break;
        }
    }

    // Fetches before the switch came from the flash, after it from RAM D,
    // at the same CPU addresses with no jump.
    bool before = false, after = false;
    for (const auto &fe : fetches.seen)
    {
        if (fe.cpu == 0xC822)
            before = fe.access.module == BackplaneBridge::MODULE && fe.access.physical == 0xF7C822u;
        if (fe.cpu == 0xC825)
            after = fe.access.module == BackplaneBridge::MODULE && fe.access.physical == 0xFC825u;
    }
    CHECK(before);
    CHECK(after);
    std::remove(image);
}

// --- the new bus: memory by address (hw/design.md, "The new bus", step B1) ---

TEST(the_rom_bit_puts_out_f00000_plus_the_block)
{
    Rig r;
    for (const unsigned b : {0u, 5u, 31u, 32u, 47u, 63u})
    {
        Rom &chip = b < 32 ? r.rom_a : r.rom_b;
        chip.poke((b & 31) * 0x4000 + 0x123, static_cast<uint8_t>(0x40 + b));
        r.ram.write(b * 0x4000 + 0x123, 0x99); // RAM block b, at the same A0-A19
        r.bus.write(NB + 1, static_cast<uint8_t>(BackplaneBridge::ROM | BackplaneBridge::RO | b));
        const uint32_t want = 0xF00000 + b * 0x4000 + 0x123;
        CHECK_EQ(r.bus.read(0x4123), 0x40 + b);
        CHECK_EQ(r.bus.last_access().physical, want);
        CHECK_EQ(r.bus.last_access().module, BackplaneBridge::MODULE);
        CHECK_EQ(r.bus.physical(0x4123), want);
        CHECK_EQ(r.bus.peek_physical(want), 0x40 + b);
        CHECK_EQ(r.bus.peek_bus(want & 0xFFFFF), 0x99); // A20-A23 0: the RAM, as the bus sees it
    }
    CHECK_EQ(r.bus.route(0xFFFC).where, 0xF7FFFCu); // reset: W3 and VEC on block 31
}

TEST(an_io_cycle_never_reaches_memory_whatever_the_address_lines_hold)
{
    Rig r;
    // Bytes in RAM and in the flash wherever A0-A23 could point during a cycle to the hole.
    for (uint32_t a = 0; a < 0x800; ++a)
    {
        r.ram.write(0x0C000 + a, 0x11);       // bank 0's $C000: A0-A19 as the hole carries them
        r.ram.write(0xFC000 + a, 0x22);       // RAM block 63
        r.rom_a.poke(0x7C000 + a, 0x33);      // ROM A block 31
    }
    for (const uint8_t w3 : {uint8_t{0x03}, uint8_t{0x3F}, BackplaneBridge::RESET_TOP})
    {
        r.bus.write(NB + 3, w3);
        r.bus.write(NB + BackplaneBridge::VEC, w3);
        unsigned memory = 0;
        for (uint16_t a = 0xC000; a < 0xC680; ++a) // every card's block but the bridge's own
        {
            memory += r.bus.read(a) != 0xFF;
            r.bus.vector_pull(true);
            memory += r.bus.read(a) != 0xFF;
            r.bus.vector_pull(false);
            r.bus.write(a, 0x5A);
            memory += r.bus.last_access().module == BackplaneBridge::MODULE; // not a memory cycle
        }
        for (uint16_t a = 0xC700; a < 0xC800; ++a)
            memory += r.bus.read(a) != 0xFF;
        CHECK_EQ(memory, 0u);
        CHECK_EQ(r.bus.last_access().physical, 0x0C7FFu); // A0-A19 the CPU's, as the hole's
    }
    unsigned touched = 0;
    for (uint32_t a = 0; a < 0x800; ++a)
        touched += r.ram.read(0x0C000 + a) != 0x11 || r.ram.read(0xFC000 + a) != 0x22 ||
                   r.rom_a.read(0x7C000 + a) != 0x33;
    CHECK_EQ(touched, 0u);
}

TEST(ids_0_to_5_and_f_are_empty_slots_on_the_machine)
{
    MachineOptions opt;
    opt.rom_override = "-";
    std::string error;
    auto m = Machine::load(EMU_MACHINE_DIR "/backplane.machine", opt, error);
    if (!m)
        std::printf("  %s\n", error.c_str());
    REQUIRE(m != nullptr);
    Decoder &bus = m->bus();
    for (const unsigned id : {0x0u, 0x1u, 0x2u, 0x3u, 0x4u, 0x5u, 0xFu})
    {
        unsigned answered = 0;
        for (uint16_t a = 0; a < 0x80; ++a)
        {
            const uint16_t at = static_cast<uint16_t>(id * 0x80 + a);
            answered += bus.peek_io(at) != 0xFF;
            answered += bus.read(static_cast<uint16_t>(0xC000 + at)) != 0xFF; // the ID byte at +$7F too
        }
        if (answered)
            std::printf("  module %X answers\n", id);
        CHECK_EQ(answered, 0u);
    }
    // No line of the machine takes those IDs in the hole; the memory lines are memory only.
    for (const Mapping &map : bus.mappings())
    {
        if (space_of(map.first) == Space::Io && offset_of(map.first) < IO_SIZE)
            CHECK(map.module >= 0x6 && map.module <= 0xE);
    }
    CHECK_EQ(bus.peek(0xC6FF), BackplaneBridge::ID); // and the slots that are cards still answer
}

// --- WIN0H-WIN3H, VECH and MAP's AP8 (step B7) ----------------------------

TEST(the_bridge_resets_winh_vech_and_map_and_reads_d4)
{
    Rig r;
    CHECK_EQ(r.bridge.revision(), 4u);
    CHECK_EQ(r.bridge.id(), 0xD4);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::ID_REG), 0xD4);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::STATUS) >> 4, 4);
    const uint8_t reset[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x01}; // WIN0H-WIN3H, VECH, MAP
    for (unsigned i = 0; i < 6; ++i)
        CHECK_EQ(r.bus.read(static_cast<uint16_t>(NB + BackplaneBridge::WIN0H + i)), reset[i]);
    // The reserved bits read 0: WINnH and VECH keep bits 3-0, MAP bit 0.
    for (unsigned i = 0; i < 5; ++i)
    {
        r.bus.write(static_cast<uint16_t>(NB + BackplaneBridge::WIN0H + i), 0xF5);
        CHECK_EQ(r.bus.read(static_cast<uint16_t>(NB + BackplaneBridge::WIN0H + i)), 0x05);
    }
    r.bus.write(NB + BackplaneBridge::MAP, 0xFE);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::MAP), 0x00);
    r.bus.write(NB + BackplaneBridge::MAP, 0xFF);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::MAP), 0x01);
    for (unsigned i = 0; i < 5; ++i) // back to 0 before the windows are used
        r.bus.write(static_cast<uint16_t>(NB + BackplaneBridge::WIN0H + i), 0x00);
    // The offsets between and past the registers answer nothing.
    unsigned answered = 0;
    for (uint16_t o = 0x19; o < 0x7F; ++o)
    {
        if ((o >= BackplaneBridge::RNGST && o <= BackplaneBridge::MSSH) ||
            (o >= BackplaneBridge::WIN0H && o <= BackplaneBridge::HOLE) ||
            (o >= BackplaneBridge::TBCTL && o <= BackplaneBridge::SHW1H)) // revision 4: MIRCTL, TBDIVL/H, the shadow
            continue;
        r.bus.write(static_cast<uint16_t>(NB + o), 0x00);
        answered += r.bus.read(static_cast<uint16_t>(NB + o)) != 0xFF;
    }
    CHECK_EQ(answered, 0u);
}

// --- Revision 4's window shadow (stage 2; hw/design.md, "The north bridge, revision 4") ---------------------------

namespace
{
    constexpr uint16_t SHCTL = NB + BackplaneBridge::SHCTL, SHBLK = NB + BackplaneBridge::SHBLK,
                       SHEXIT = NB + BackplaneBridge::SHEXIT;
    constexpr uint8_t SHE = BackplaneBridge::SH_SHE, SHBRK = BackplaneBridge::SH_BRK;

    /// The bridge with /BOOTSEL (W3 and VEC on RAM block 63, so the vectors are RAM) and a W65C02S. A handler at
    /// $8000 (W2, block 2) keeps W0, WIN1H and SHCTL as it found them at $8100-$8102, writes SHEXIT and returns; an
    /// NMI's at $8400 returns. Main code loops at $8200 (with interrupts on) and at $8300 is a BRK. W0 on block 5,
    /// WIN1H 3, SHBLK $1F.
    struct ShadowRig : Rig
    {
        explicit ShadowRig(bool she = true) : Rig(true), cpu(bus, Cpu6502::Model::W65C02S)
        {
            auto put = [this](uint32_t at, std::vector<uint8_t> bytes) {
                for (uint8_t b : bytes)
                    ram.write(at++, b);
            };
            put(0x8000, {0xAD, 0x80, 0xC6, 0x8D, 0x00, 0x81,  // LDA NB_WIN0; STA $8100
                         0xAD, 0xA1, 0xC6, 0x8D, 0x01, 0x81,  // LDA NB_WIN1H; STA $8101
                         0xAD, 0xB2, 0xC6, 0x8D, 0x02, 0x81,  // LDA NB_SHCTL; STA $8102
                         0x9C, 0xB6, 0xC6, 0x40});            // STZ NB_SHEXIT; RTI
            put(0x8200, {0x58, 0xEA, 0x4C, 0x01, 0x82});    // CLI; NOP; JMP $8201
            put(0x8300, {0x58, 0x00, 0xEA, 0xEA, 0x4C, 0x04, 0x83}); // CLI; BRK (and its byte); NOP; JMP $8304
            put(0x8400, {0x40});                            // RTI
            put(0xFFFFA, {0x00, 0x84, 0x00, 0x80, 0x00, 0x80}); // NMI $8400, RESET and IRQ/BRK $8000
            bus.write(NB + BackplaneBridge::WIN0, 5);
            bus.write(NB + BackplaneBridge::WIN0H + 1, 3);
            bus.write(SHBLK, 0x1F);
            bus.write(SHCTL, she ? SHE : 0);
        }
        void at(uint16_t pc)
        {
            Registers regs;
            regs.pc = pc;
            regs.p = 0x24;
            regs.s = 0xFF;
            cpu.set_regs(regs);
        }
        /// Steps until PC is `pc` (at most `n` instructions).
        bool until(uint16_t pc, int n = 64)
        {
            for (int i = 0; i < n; ++i)
            {
                if (cpu.regs().pc == pc)
                    return true;
                cpu.step();
            }
            return cpu.regs().pc == pc;
        }
        uint8_t kept(unsigned i) { return static_cast<uint8_t>(ram.read(0x8100 + i)); }

        Cpu6502 cpu;
    };
} // namespace

TEST(an_irq_saves_and_switches_the_windows_and_shexit_gives_them_back)
{
    // SHE set: the IRQ's fetch of $FFFE saves W0 (5) and WIN1H (3) in SHW0 and SHW1H and puts SHBLK ($1F) in W0 and
    // 0 in WIN1H, so the handler runs on the system's block; its SHEXIT write puts them back before its RTI. With SHE
    // clear nothing moves. Must fail with the fetch of $FFFF acting too (SHW0 overwritten with SHBLK).
    {
        ShadowRig r;
        r.at(0x8200);
        r.cpu.step(); // CLI
        r.cpu.step();
        r.cpu.irq();
        CHECK_EQ(r.cpu.regs().pc, 0x8000);
        CHECK_EQ(r.bridge.window(0), 0x1F);
        CHECK_EQ(r.bridge.winh(1), 0);
        CHECK_EQ(r.bus.read(NB + BackplaneBridge::SHW0), 5);
        CHECK_EQ(r.bus.read(NB + BackplaneBridge::SHW1H), 3);
        REQUIRE(r.until(0x8015)); // the RTI
        CHECK_EQ(r.kept(0), 0x1F);
        CHECK_EQ(r.kept(1), 0);
        CHECK_EQ(r.kept(2), SHE); // BRK clear: an IRQ
        CHECK_EQ(r.bridge.window(0), 5);
        CHECK_EQ(r.bridge.winh(1), 3);
        r.cpu.step();
        CHECK(r.cpu.regs().pc >= 0x8201 && r.cpu.regs().pc <= 0x8204); // back in the loop, on W0's own stack
    }
    {
        ShadowRig r(false);
        r.at(0x8200);
        r.cpu.step();
        r.cpu.irq();
        CHECK_EQ(r.bridge.window(0), 5);
        CHECK_EQ(r.bridge.winh(1), 3);
        REQUIRE(r.until(0x8015));
        CHECK_EQ(r.kept(0), 5);
        CHECK_EQ(r.kept(2), 0);
    }
}

TEST(brk_sets_the_brk_bit_and_an_irq_clears_it)
{
    // BRK shares $FFFE: it gets the shadow, and SHCTL's BRK bit says it was one (B in the P it pushed); a later IRQ's
    // entry clears it. Must fail with the bit taken from anything but the pushed P (an IRQ's B is 0).
    ShadowRig r;
    r.at(0x8300);
    r.cpu.step(); // CLI
    r.cpu.step(); // BRK
    CHECK_EQ(r.cpu.regs().pc, 0x8000);
    CHECK_EQ(r.bus.read(SHCTL), SHE | SHBRK);
    REQUIRE(r.until(0x8015));
    CHECK_EQ(r.kept(2), SHE | SHBRK);
    r.cpu.step();
    REQUIRE(r.until(0x8304));
    r.cpu.irq();
    CHECK_EQ(r.bus.read(SHCTL), SHE);
    CHECK_EQ(r.bus.read(SHCTL + 0) & 0x6F, 0); // the other bits read 0
}

TEST(an_nmi_inside_a_held_shadow_leaves_it_alone)
{
    // An NMI in the handler, after the IRQ's switch: its vector ($FFFA) doesn't act, so SHW0 and SHW1H still hold
    // what the IRQ found, and the handler's SHEXIT puts W0 back on block 5. Must fail with any vector pull acting.
    ShadowRig r;
    r.at(0x8200);
    r.cpu.step();
    r.cpu.irq();
    r.cpu.step(); // LDA NB_WIN0
    r.cpu.nmi();
    CHECK_EQ(r.cpu.regs().pc, 0x8400);
    CHECK_EQ(r.bridge.shw0(), 5);
    CHECK_EQ(r.bridge.shw1h(), 3);
    CHECK_EQ(r.bridge.window(0), 0x1F);
    r.cpu.step(); // its RTI
    REQUIRE(r.until(0x8015));
    r.cpu.step();
    CHECK_EQ(r.bridge.window(0), 5);
    CHECK_EQ(r.bridge.winh(1), 3);
}

TEST(the_shadow_resets_and_sleeps_in_apple_ii_mode)
{
    // SHCTL, SHBLK, SHW0 and SHW1H read back (SHW1H bits 3-0, SHCTL's SHE; SHEXIT reads $FF) and are 0 after a
    // hard reset and after the /RESET pulse; in Apple II mode a fetch of $FFFE does nothing, SHE or not.
    ShadowRig r;
    r.bus.write(NB + BackplaneBridge::SHW0, 0x22);
    r.bus.write(NB + BackplaneBridge::SHW1H, 0xF7);
    r.bus.write(SHCTL, 0xFF);
    CHECK_EQ(r.bus.read(SHCTL), SHE);
    CHECK_EQ(r.bus.read(SHBLK), 0x1F);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::SHW0), 0x22);
    CHECK_EQ(r.bus.read(NB + BackplaneBridge::SHW1H), 0x07);
    CHECK_EQ(r.bus.read(SHEXIT), 0xFF);
    r.bus.pulse_reset();
    for (uint16_t a = SHCTL; a < SHEXIT; ++a)
        CHECK_EQ(r.bus.read(a), 0);
    r.bus.write(SHCTL, SHE);
    r.bus.write(SHBLK, 0x1F);
    r.bus.reset();
    for (uint16_t a = SHCTL; a < SHEXIT; ++a)
        CHECK_EQ(r.bus.read(a), 0);
    r.bus.write(NB + BackplaneBridge::MODE, BackplaneBridge::MODE_APPLE);
    REQUIRE(r.bridge.take_reset());
    r.bus.pulse_reset();
    REQUIRE(r.bridge.apple());
    r.bridge.write(BackplaneBridge::SHCTL, SHE);
    r.bridge.write(BackplaneBridge::SHBLK, 0x1F);
    const uint8_t w0 = r.bridge.window(0);
    r.bridge.vector_fetch(0xFFFE, 0x00);
    CHECK_EQ(r.bridge.window(0), w0);
    CHECK_EQ(r.bridge.shw0(), 0);
}

TEST(a_bus_master_s_write_at_the_vector_fetch_leaves_the_brk_bit_right)
{
    // The bridge catches B from the CPU's last write, the P pushed: a bus master's write in the take just before the
    // fetch (the mirror's fly-by, say) never counts. A master that writes $10 at the IRQ's vector fetch leaves BRK
    // clear; one that writes $00 at the BRK's leaves it set. Must fail with a bus master's writes captured as the CPU's.
    struct Writer : BusMaster
    {
        unsigned take_bus(Decoder &bus) override
        {
            if (++takes != at)
                return 0;
            return bus.dma_write(0x09000, value);
        }
        unsigned takes{0}, at{0};
        uint8_t value{0};
    };
    {
        ShadowRig r;
        Writer w;
        r.at(0x8200);
        r.cpu.step();
        r.cpu.step();
        r.bus.set_master(&w);
        w.at = 6; // the IRQ's two reads of PC, three pushes, then the vector's low byte
        w.value = 0x10;
        r.cpu.irq();
        r.bus.set_master(nullptr);
        CHECK_EQ(r.ram.read(0x09000), 0x10); // it wrote, in that take
        CHECK_EQ(r.bridge.window(0), 0x1F);
        CHECK_EQ(r.bus.read(SHCTL), SHE);
    }
    {
        ShadowRig r;
        Writer w;
        r.at(0x8300);
        r.cpu.step(); // CLI
        r.bus.set_master(&w);
        w.at = 6; // BRK: its opcode and byte, three pushes, then the vector
        w.value = 0x00;
        r.ram.write(0x09000, 0xEE);
        r.cpu.step();
        r.bus.set_master(nullptr);
        CHECK_EQ(r.ram.read(0x09000), 0x00);
        CHECK_EQ(r.bus.read(SHCTL), SHE | SHBRK);
    }
}

TEST(winh_gives_a20_to_a23_while_the_rom_bit_is_clear)
{
    Rig r;
    r.bus.write(NB + 1, 0x01);                          // W1 = block 1
    r.bus.write(NB + BackplaneBridge::WIN0H + 1, 0x0E); // WIN1H $0E: block $E0:01, $E04000
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0xE04123));
    r.bus.read(0x4123);
    CHECK_EQ(r.bus.last_access().physical, 0xE04123u);
    CHECK_EQ(r.bus.last_access().module, BackplaneBridge::MODULE);
    r.ram.write(0x04123, 0x5A);                         // RAM block 1 is not what W1 shows now
    r.bus.write(NB + BackplaneBridge::WIN0H + 1, 0x01); // $104000: past the RAM, nothing answers
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0x104123));
    CHECK_EQ(r.bus.read(0x4123), 0xFF);
    r.bus.write(0x4123, 0x77);                          // and the write is lost
    CHECK_EQ(r.ram.read(0x04123), 0x5A);
    r.bus.write(NB + 1, BackplaneBridge::ROM | 5);      // the ROM bit: the flash, WIN1H ignored
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Flash, 5 * 0x4000 + 0x123));
    r.bus.write(NB + 1, 0x01);
    r.bus.write(NB + BackplaneBridge::WIN0H + 1, 0x00); // WIN1H 0: RAM block 1 again
    CHECK_EQ(r.bus.read(0x4123), 0x5A);
    // Each window has its own: W0 and W2 move by theirs alone.
    r.bus.write(NB + BackplaneBridge::WIN0H + 2, 0x03);
    CHECK_EQ(r.bus.route(0x8123).where, bus_address(Space::Memory, 0x308123));
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0x004123));
    CHECK_EQ(r.bus.route(0x0123).where, bus_address(Space::Memory, 0x000123));
}

TEST(vech_acts_only_on_a_vector_pull_and_win3h_on_w3s_other_cycles)
{
    Rig r;
    r.bus.write(NB + 3, 0x3E);                          // W3 = RAM block 62
    r.bus.write(NB + BackplaneBridge::VEC, 0x3F);       // VEC = RAM block 63
    r.bus.write(NB + BackplaneBridge::WIN0H + 3, 0x0D);
    r.bus.write(NB + BackplaneBridge::VECH, 0x0E);
    CHECK_EQ(r.bus.route(0xFFFC, false).where, bus_address(Space::Memory, 0xDF8000 + 0x3FFC));
    CHECK_EQ(r.bus.route(0xFFFC, true).where, bus_address(Space::Memory, 0xEFC000 + 0x3FFC));
    CHECK_EQ(r.bus.route(0xC800, false).where, bus_address(Space::Memory, 0xDF8800));
    // VPB low elsewhere changes nothing: W1's own WIN1H, never VECH.
    r.bus.write(NB + BackplaneBridge::WIN0H + 1, 0x02);
    CHECK_EQ(r.bus.route(0x4123, true).where, bus_address(Space::Memory, 0x204123));
    // VEC with its ROM bit: the flash, VECH ignored.
    r.bus.write(NB + BackplaneBridge::VEC, BackplaneBridge::RESET_TOP);
    CHECK_EQ(r.bus.route(0xFFFC, true).where, bus_address(Space::Flash, 0x7FFFC));
}

TEST(ap8_sends_bank_8_to_the_aperture_and_clear_leaves_it_ram)
{
    Rig r;
    CHECK_EQ(r.bridge.map(), BackplaneBridge::MAP_AP8);
    for (unsigned b = 32; b < 36; ++b)
    {
        r.bus.write(NB + 1, static_cast<uint8_t>(b));
        CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0xE00000 + (b - 32) * 0x4000 + 0x123));
    }
    CHECK_EQ(r.bus.redirect(0x084000), 0xE04000u);      // the DMA controller's memory side
    CHECK_EQ(r.bus.redirect(0x08FFFF), 0xE0FFFFu);
    r.bus.write(NB + 1, 36);                            // bank 9 never moves
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0x090123));
    CHECK_EQ(r.bus.redirect(0x094000), 0x094000u);
    CHECK_EQ(r.bus.redirect(0x07FFFF), 0x07FFFFu);
    r.bus.write(NB + 1, 33);
    r.bus.write(NB + BackplaneBridge::WIN0H + 1, 0x01); // $184000: A20 set, not bank 8, not moved
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0x184123));
    r.bus.write(NB + BackplaneBridge::WIN0H + 1, 0x00);

    r.bus.write(NB + BackplaneBridge::MAP, 0x00);       // AP8 clear: bank 8 is the RAM's, at once
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0x084123));
    r.bus.write(0x4123, 0x6D);
    CHECK_EQ(r.ram.read(0x84123), 0x6D);
    CHECK_EQ(r.bus.redirect(0x084000), 0x084000u);
    r.bus.write(NB + BackplaneBridge::MAP, BackplaneBridge::MAP_AP8); // and back
    CHECK_EQ(r.bus.route(0x4123).where, bus_address(Space::Memory, 0xE04123));
    CHECK_EQ(r.bus.read(0x4123), 0xFF);                 // nothing at $E00000 on this rig
}

TEST(every_reset_puts_winh_vech_and_map_back)
{
    Rig r;
    const auto scribble = [&r] {
        for (unsigned i = 0; i < 4; ++i)
            r.bus.write(static_cast<uint16_t>(NB + BackplaneBridge::WIN0H + i), static_cast<uint8_t>(5 + i));
        r.bus.write(NB + BackplaneBridge::VECH, 0x07);
        r.bus.write(NB + BackplaneBridge::MAP, 0x00);
    };
    const auto at_reset = [&r] {
        unsigned wrong = 0;
        for (unsigned i = 0; i < 4; ++i)
            wrong += r.bridge.winh(i) != 0;
        wrong += r.bridge.vech() != 0;
        wrong += r.bridge.map() != BackplaneBridge::MAP_AP8;
        return wrong;
    };
    scribble();
    CHECK_EQ(r.bridge.winh(2), 7);
    CHECK_EQ(r.bridge.map(), 0);
    r.bus.reset();                                      // a hard reset
    CHECK_EQ(at_reset(), 0u);
    scribble();
    r.bus.pulse_reset();                                // a /RESET pulse (Ctrl-Reset, entering Apple II mode)
    CHECK_EQ(at_reset(), 0u);
    CHECK_EQ(r.bridge.window(3), BackplaneBridge::RESET_TOP);

    Rig boot(true);                                     // /BOOTSEL: W3 and VEC on RAM block 63, their highs 0
    CHECK_EQ(boot.bridge.window(3), 0x3F);
    CHECK_EQ(boot.bridge.winh(3), 0);
    CHECK_EQ(boot.bridge.vech(), 0);
    CHECK_EQ(boot.bus.route(0xFFFC, true).where, 0xFFFFCu);
    CHECK_EQ(boot.bus.route(0xC800).where, 0xFC800u);
}

int main()
{
    return run_all();
}
