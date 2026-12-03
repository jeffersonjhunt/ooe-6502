/**
 * @file test_oo2_proof.cpp
 * @brief The OO-2's milestone M1: its proof machine booting to its banner, and the north bridge's M1 parts.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * machines/oo2-proof is ooe-6502's copy of oo-2.machine with its own test ROM (test/host/roms/oo2proof.s); M1
 * is done when that ROM comes out of reset through the boot shadow, goes native, jumps long into ROM_FIXED,
 * copies the vectors, turns the shadow off, shows a slot's page and prints its banner on COM1, which the test
 * API's Rig sees (oo-2's hw/design.md, "The order of work"). The other cases hold the bridge's parts to the spec
 * one at a time, on the same machine with the CPU left out: the boot shadow (reads from the fixed page, writes to
 * RAM, BOOTCTL written to 0 only), ROMPG0-ROMPG2, ROMCTL's FLWE, the I/O and ROM wait states, the registers M1
 * leaves to M2, and the machine file's new words.
 */

#include "harness.h"
#include "test_support.h"

#include "flash.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include <memory>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string MACHINE = EMU_OO2_PROOF;

    constexpr uint32_t NB = 0xF8D000;
    constexpr uint32_t COM1_SCR = 0xF86007;

    /// The proof machine, built and reset, with no CPU: the bus driven by hand.
    struct Board
    {
        std::unique_ptr<Machine> m;
        Oo2Bridge *bridge{nullptr};
        Flash *flash{nullptr};

        Board()
        {
            std::string error;
            m = Machine::load(MACHINE, {}, error);
            if (!m)
                std::printf("  %s\n", error.c_str());
            else
            {
                bridge = m->find<Oo2Bridge>();
                flash = m->find_as<Flash>("flash");
                m->bus().reset();
            }
        }
        bool ok() const { return m && bridge && flash; }
        Decoder &bus() { return m->bus(); }
        /// A byte of the flash's array, page `page`, offset `offset`.
        uint8_t flash_at(unsigned page, uint32_t offset) const { return flash->Rom::peek(page * 0x10000 + offset); }
        /// Bus cycles one 65816 read takes.
        uint64_t read_cycles(uint32_t addr, uint8_t *value = nullptr)
        {
            const uint64_t t0 = bus().now();
            const uint8_t v = bus().read_cycle(addr, BusCycle::STATUS_VDA);
            if (value)
                *value = v;
            return bus().now() - t0;
        }
        uint64_t write_cycles(uint32_t addr, uint8_t data)
        {
            const uint64_t t0 = bus().now();
            bus().write_cycle(addr, data, BusCycle::STATUS_VDA);
            return bus().now() - t0;
        }
    };

    /// A machine file from text, `lines` after the OO-2's cpu and clock lines. @return the error, or "" if it built
    std::string build_error(const std::string &lines)
    {
        const std::string text = "cpu w65c816s\nclock master hz=6300000000/22\nclock osc ticks=20\nclock cpu ticks=28\n"
                                 "clock apple ticks=280 long=320/65\n" +
                                 lines;
        std::string error;
        auto m = Machine::build(text, "inline", {}, error);
        return m ? "" : error;
    }
} // namespace

TEST(the_proof_rom_prints_its_banner)
{
    // M1's done-check, on the test API's Rig: the ROM's own checks of what it did, then its slot's pages.
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    CHECK(rig.cpu() == "w65c816s");
    CHECK(rig.regs816().e); // out of reset in emulation mode
    CHECK(rig.wait_for("ready\r\n", ms(100)));
    CHECK_EQ(rig.take_output(), std::string("\r\nOO-2 proof ROM (ooe-6502, M1)\r\n"
                                            "bridge D5: shadow off, vectors in RAM, bank 0 written under the shadow\r\n"
                                            "slot 0: page 1\r\n"
                                            "slot 0: page 2\r\n"
                                            "ready\r\n"));
    const auto &r = rig.regs816();
    CHECK(!r.e);              // native
    CHECK_EQ(r.pbr, 0xFF);    // running in ROM_FIXED
    CHECK_EQ(rig.peek_cpu(0x00FFEE), rig.peek_cpu(0xFFFFEE)); // IRQ's vector, from bank 0's RAM now
    CHECK_EQ(rig.peek_physical(0x00F800), 0x40);               // the entry code (RTI) copied
    const auto *bridge = rig.session().device("northbridge");
    REQUIRE(bridge != nullptr);
    CHECK_EQ(bridge->peek(Oo2Bridge::BOOTCTL), 0x00);
    CHECK_EQ(bridge->peek(Oo2Bridge::ROMPG0), 0x02);
}

TEST(the_session_runs_the_proof_machine_at_its_clock)
{
    // The Session's 65816 run loop: the machine's own clock (`clock cpu ticks=28`), a budget run whole, the
    // registers its; a power cycle builds it again and the ROM runs again.
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    CHECK_EQ(rig.cpu_hz(), 10227272u);
    const auto r = rig.run(50000);
    CHECK(r.cycles >= 50000);
    CHECK(r.why == Rig::Session::Stop::Budget);
    CHECK(!rig.stopped());
    CHECK_EQ(rig.regs().pc, Registers{}.pc); // a 6502's set: this machine has none
    std::string error;
    REQUIRE(rig.session().power_cycle(error));
    CHECK(rig.regs816().e);
    CHECK(rig.wait_for("ready\r\n", ms(100)));
}

TEST(the_boot_shadow_reads_the_fixed_page_and_writes_ram)
{
    Board b;
    REQUIRE(b.ok());
    CHECK(b.bridge->shadow());
    // Reads of bank 0 come from flash page 0 at the same offset, the reset vector among them.
    uint8_t v = 0;
    CHECK_EQ(b.read_cycles(0x00FFFC, &v), 2u); // a ROM read: one wait state
    CHECK_EQ(v, b.flash_at(0, 0xFFFC));
    CHECK_EQ(b.bus().peek_long(0x000000), b.flash_at(0, 0x0000));
    // A write goes to bank 0's RAM, and reading it back still gives the ROM's byte.
    CHECK_EQ(b.write_cycles(0x001234, 0x77), 1u);
    CHECK_EQ(b.bus().peek_physical(0x001234), 0x77);
    b.read_cycles(0x001234, &v);
    CHECK_EQ(v, b.flash_at(0, 0x1234));
    // Other banks are RAM whatever the shadow does.
    b.write_cycles(0x011234, 0x66);
    CHECK_EQ(b.read_cycles(0x011234, &v), 1u);
    CHECK_EQ(v, 0x66);

    // BOOTCTL: a 1 is ignored while it is on, a 0 turns it off; then bank 0 is RAM, read and written.
    b.write_cycles(NB + Oo2Bridge::BOOTCTL, 0x01);
    CHECK(b.bridge->shadow());
    b.write_cycles(NB + Oo2Bridge::BOOTCTL, 0xFE); // bit 0 clear
    CHECK(!b.bridge->shadow());
    b.read_cycles(NB + Oo2Bridge::BOOTCTL, &v);
    CHECK_EQ(v, 0x00);
    CHECK_EQ(b.read_cycles(0x001234, &v), 1u);
    CHECK_EQ(v, 0x77);
    // Only a reset turns it on again: a write of 1 doesn't.
    b.write_cycles(NB + Oo2Bridge::BOOTCTL, 0x01);
    CHECK(!b.bridge->shadow());
    b.bus().reset();
    CHECK(b.bridge->shadow());
    b.read_cycles(0x001234, &v);
    CHECK_EQ(v, b.flash_at(0, 0x1234));
}

TEST(bootsel_starts_with_the_shadow_off)
{
    std::string error;
    const std::string text = "cpu w65c816s\nnorthbridge oo2 bootsel\nram 000000-1FFFFF\n"
                             "flash 000000-1FFFFF space=rom name=flash -\n";
    auto m = Machine::build(text, "inline", {}, error);
    REQUIRE(m != nullptr);
    auto *bridge = m->find<Oo2Bridge>();
    REQUIRE(bridge != nullptr);
    m->bus().reset();
    CHECK(!bridge->shadow());
    CHECK_EQ(bridge->peek(Oo2Bridge::STATUS) & Oo2Bridge::STATUS_BOOTSEL, Oo2Bridge::STATUS_BOOTSEL);
    m->bus().write_long(0x00FFFC, 0x34);
    CHECK_EQ(m->bus().read_long(0x00FFFC), 0x34); // the RAM's own vector
}

TEST(rompg_chooses_each_slots_page)
{
    Board b;
    REQUIRE(b.ok());
    // At reset the slots show pages 1, 2 and 3, and $FF0000 page 0: the image's first bytes of each.
    for (unsigned n = 0; n < 3; ++n)
        CHECK_EQ(b.bridge->page(n), n + 1);
    uint8_t v = 0;
    b.read_cycles(0xFC0000, &v);
    CHECK_EQ(v, 'p'); // "page 1"
    CHECK_EQ(b.bus().peek_long(0xFC0005), '1');
    CHECK_EQ(b.bus().peek_long(0xFD0005), '2');
    CHECK_EQ(b.bus().peek_long(0xFE0000), 0xFF); // page 3: erased
    CHECK_EQ(b.bus().peek_long(0xFF0000), b.flash_at(0, 0));
    // Any page in any slot, page 0 included; bits 7-5 read 0, so page 33 is page 1.
    b.write_cycles(NB + Oo2Bridge::ROMPG0 + 2, 0x00);
    CHECK_EQ(b.bus().peek_long(0xFE0123), b.flash_at(0, 0x0123));
    b.write_cycles(NB + Oo2Bridge::ROMPG0, 0xE2);
    b.read_cycles(NB + Oo2Bridge::ROMPG0, &v);
    CHECK_EQ(v, 0x02);
    CHECK_EQ(b.bus().peek_long(0xFC0005), '2');
    b.write_cycles(NB + Oo2Bridge::ROMPG0 + 1, 33);
    CHECK_EQ(b.bridge->page(1), 1);
    CHECK_EQ(b.bus().peek_long(0xFD0005), '1');
    // A reset puts them back.
    b.bus().reset();
    CHECK_EQ(b.bridge->page(0), 1);
    CHECK_EQ(b.bridge->page(2), 3);
}

TEST(flwe_gates_cpu_writes_to_the_flash)
{
    Board b;
    REQUIRE(b.ok());
    // The flash's program sequence for the even chip (flash.h): $AA at chip $5555, $55 at $2AAA, $A0 at $5555,
    // then the byte. Chip address n of the even chip is flash offset 2n: in page 0, so through ROM_FIXED.
    const auto program = [&b](uint32_t target, uint8_t data) {
        b.write_cycles(0xFF0000 + 0xAAAA, 0xAA);
        b.write_cycles(0xFF0000 + 0x5554, 0x55);
        b.write_cycles(0xFF0000 + 0xAAAA, 0xA0);
        b.write_cycles(target, data);
    };
    REQUIRE(b.flash_at(2, 0x8000) == 0xFF);
    b.write_cycles(NB + Oo2Bridge::ROMPG0, 2);
    // FLWE clear (its reset value): every write to the ROM's region is dropped, so no sequence starts.
    program(0xFC8000, 0x00);
    CHECK_EQ(b.flash_at(2, 0x8000), 0xFF);
    CHECK(!b.flash->busy(0));
    // FLWE set: the same writes reach the flash, through the slot, and a ROM write takes no wait state.
    b.write_cycles(NB + Oo2Bridge::ROMCTL, 0xFF);
    uint8_t v = 0;
    b.read_cycles(NB + Oo2Bridge::ROMCTL, &v);
    CHECK_EQ(v, Oo2Bridge::ROM_FLWE);
    CHECK_EQ(b.write_cycles(0xFF0000 + 0xAAAA, 0xF0), 1u); // back to reading first (a lone $F0)
    program(0xFC8000, 0x3C);
    CHECK_EQ(b.flash_at(2, 0x8000), 0x3C);
    // Cleared again, the next write is dropped.
    b.write_cycles(NB + Oo2Bridge::ROMCTL, 0x00);
    b.bus().reset(); // and a reset clears it anyway
    CHECK(!b.bridge->flash_writable());
}

TEST(the_bridge_adds_one_wait_state_on_io_and_rom_reads)
{
    Board b;
    REQUIRE(b.ok());
    b.write_cycles(NB + Oo2Bridge::BOOTCTL, 0); // bank 0 RAM
    uint8_t v = 0;
    CHECK_EQ(b.read_cycles(0x002000), 1u);     // RAM: none
    CHECK_EQ(b.write_cycles(0x002000, 1), 1u);
    CHECK_EQ(b.read_cycles(0xEFFFFF), 1u);     // the CPU's last byte of RAM
    CHECK_EQ(b.read_cycles(COM1_SCR), 2u);      // a card (the serial line says wait=0): the bridge's one
    CHECK_EQ(b.write_cycles(COM1_SCR, 0x42), 2u);
    CHECK_EQ(b.read_cycles(COM1_SCR, &v), 2u);
    CHECK_EQ(v, 0x42);
    CHECK_EQ(b.read_cycles(NB + Oo2Bridge::ID, &v), 2u); // the bridge's own registers too
    CHECK_EQ(v, Oo2Bridge::ID_V5);
    CHECK_EQ(b.read_cycles(0xF8F000, &v), 2u);           // module F: no card, but an I/O cycle
    CHECK_EQ(v, 0xFF);
    CHECK_EQ(b.read_cycles(0xFF1000), 2u);               // a ROM read
    CHECK_EQ(b.read_cycles(0xFC0000), 2u);
    CHECK_EQ(b.read_cycles(0xF90000, &v), 1u);           // the reserved range: nothing, no wait
    CHECK_EQ(v, 0xFF);
    CHECK_EQ(b.read_cycles(0xF00000, &v), 1u);           // the aperture: nothing answers until M4's model
    CHECK_EQ(v, 0xFF);
    const uint64_t t0 = b.bus().now();
    b.bus().idle(); // an internal cycle (VDA and VPA 0): no wait state, wherever its address points
    CHECK_EQ(b.bus().now() - t0, 1u);
    // The top megabyte never reaches the RAM card's part under it.
    b.bus().write_physical(0xF90000, 0x99);
    CHECK_EQ(b.bus().peek_long(0xF90000), 0xFF);
    // A0-A23 and PS0-PS3 on the backplane: an I/O cycle carries its module.
    b.read_cycles(COM1_SCR);
    CHECK_EQ(b.bus().last_access().physical, COM1_SCR);
    CHECK_EQ(b.bus().last_access().module, 0x6);
    b.read_cycles(0x003000);
    CHECK_EQ(b.bus().last_access().module, Oo2Bridge::MODULE); // a memory cycle: the bridge's ID
}

TEST(the_bridges_registers_in_m1)
{
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    b.read_cycles(NB + Oo2Bridge::STATUS, &v);
    CHECK_EQ(v, 0x52); // revision 5, POWERON
    b.bus().reset();   // the reset button: not the power-on one
    b.read_cycles(NB + Oo2Bridge::STATUS, &v);
    CHECK_EQ(v, 0x50);
    // MODE is native only in M1: it reads 0 and keeps nothing.
    b.write_cycles(NB + Oo2Bridge::MODE, 0x05);
    b.read_cycles(NB + Oo2Bridge::MODE, &v);
    CHECK_EQ(v, 0x00);
    // The registers whose models are M2's (IVBASE, IRQWHO, EMUCTL, the RTC's, IRQL/H, the random source's, the
    // timebase's) read $FF as a free offset does, and so does the block past its 128 bytes.
    for (const uint32_t off : {0x00u, 0x01u, 0x02u, 0x03u, 0x07u, 0x08u, 0x09u, 0x10u, 0x19u, 0x28u, 0x2Fu, 0x30u,
                               0x40u, 0x7Eu, 0x80u, 0xFFFu})
    {
        b.read_cycles(NB + off, &v);
        CHECK_EQ(v, 0xFF);
    }
    b.write_cycles(NB + 0x03, 0x00);
    b.read_cycles(NB + 0x03, &v);
    CHECK_EQ(v, 0xFF);
}

TEST(the_machine_files_oo2_words)
{
    const std::string bridge = "northbridge oo2\n";
    // space=io under the OO-2's bridge: 4 KB blocks at $F80000, the module from A12-A15.
    CHECK_EQ(build_error(bridge + "via6522 6040-604F space=io name=via\n"), "");
    CHECK(build_error(bridge + "via6522 6FF0-700F space=io\n").find("crosses a module's 4 KB block") !=
          std::string::npos);
    CHECK(build_error(bridge + "via6522 10000-1000F space=io\n").find("the I/O region is 0000-FFFF") !=
          std::string::npos);
    // The bridge must come before them: it gives the decoder its geometry.
    CHECK(build_error("via6522 040-04F space=io\n" + bridge).find("above the space=io lines") != std::string::npos);
    // space=rom only behind it, and no larger than the 2 MB flash.
    CHECK(build_error("flash 000000-1FFFFF space=rom -\n").find("behind 'northbridge oo2'") != std::string::npos);
    CHECK(build_error(bridge + "flash 000000-3FFFFF space=rom -\n").find("000000-1FFFFF") != std::string::npos);
    // topram on a ram line that reaches the top megabyte only.
    CHECK_EQ(build_error(bridge + "ram E00000-FFFFFF topram\n"), "");
    CHECK(build_error(bridge + "rom E00000-FFFFFF topram -\n").find("only a ram line") != std::string::npos);
    CHECK(build_error(bridge + "ram 000000-1FFFFF topram\n").find("top megabyte") != std::string::npos);
    // The OO-2's bridge wants the 65816.
    std::string error;
    CHECK(Machine::build("cpu w65c02s\nnorthbridge oo2\nram 0000-FFFF\n", "inline", {}, error) == nullptr);
    CHECK(error.find("wants 'cpu w65c816s'") != std::string::npos);
    // The proof machine's serial card: module 6 from its offset, as the OO-1's was from its 128-byte block.
    Board b;
    REQUIRE(b.ok());
    bool found = false;
    for (const DeviceInstance &inst : b.m->instances())
        if (inst.type == "serial")
        {
            found = true;
            CHECK_EQ(inst.map.module, 0x6);
            CHECK_EQ(inst.map.wait, 0);
        }
        else if (inst.type == "ram" && inst.map.first == bus_address(Space::Memory, 0xE00000))
            CHECK(inst.map.topram);
    CHECK(found);
}

int main()
{
    return run_all();
}
