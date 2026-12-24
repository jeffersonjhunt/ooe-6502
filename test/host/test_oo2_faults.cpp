/**
 * @file test_oo2_faults.cpp
 * @brief The test API's faults for the OO-2's ROM diagnostics (0.8.0; the sound card's, 0.9.0; EMUCTL's two gone,
 *        0.10.0; an SD read on an image unit, 0.12.0): each applied, seen, and cleared.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md, "Fault injection for the diagnostics" (its diag.md's "What is left", item 7): every fault of
 * its table that the models allow, one case each (some cases two of a kind). A case applies the fault through the
 * Rig, shows the effect a diagnostic's stage would see there (a read through the faulted path returning the wrong
 * value, a word cycle differing from a byte cycle, a page's sum changing, a register stuck, a transfer stopping
 * short), then clears it and shows the machine right again. No ROM runs: the bus is driven by hand (the 65816's
 * cycles by Decoder::read_cycle() and write_cycle() with its pins, DMA's through its registers, idle cycles for
 * time), or, where the fault needs the CPU's own fetches (a floating bus), a few hand-written 65816 bytes put in
 * RAM on the kit's machine with `bootsel`, run from reset to STP.
 *
 * The machine is the kit's (oo2/0.1's oo-2.machine), as R2b's diagnostics' tests will load it.
 */

#include "harness.h"
#include "scratch.h"
#include "sd_images.h"
#include "test_support.h"

#include "console_card.h"
#include "crc32.h"
#include "dma_controller.h"
#include "dp_card.h"
#include "dp_sound.h"
#include "flash.h"
#include "oo2_bridge.h"
#include "sd_card.h"
#include "serial_card.h"
#include "tl16c552a.h"
#include "via6522.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    ScratchDir scratch("test_oo2_faults");

    constexpr uint32_t NB = 0xF8D000;
    constexpr uint32_t DMA = 0xF88000;
    constexpr uint32_t SD = 0xF87000;
    constexpr uint32_t SERIAL = 0xF86000;
    constexpr uint32_t VIA = 0xF86040;
    constexpr uint32_t VIDEO = 0xF89000;
    constexpr uint32_t CONSOLE = 0xF8E000;
    constexpr uint8_t VIDEO_MODULE = 0x9;

    /// The kit's machine file with `from` replaced by `to`, written to the scratch directory as `name`, its flash
    /// image the kit's by its full path. @return the file's path
    std::string kit_variant(const std::string &name, const std::string &from, const std::string &to)
    {
        std::ifstream in(KIT + "/oo-2.machine");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string text = ss.str();
        const auto replace = [&text](const std::string &a, const std::string &b) {
            const size_t at = text.find(a);
            if (at != std::string::npos)
                text.replace(at, a.size(), b);
            return at != std::string::npos;
        };
        if (!replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom") || (!from.empty() && !replace(from, to)))
            std::printf("  the kit's machine file isn't as this suite expects\n");
        const std::string path = scratch.file(name);
        std::ofstream(path) << text;
        return path;
    }

    /// The kit's machine, loaded and reset, driven by hand.
    struct Oo2
    {
        Rig rig;
        bool ok{false};

        explicit Oo2(const std::string &machine = "")
        {
            ok = machine.empty() ? rig.load_kit(KIT) : rig.load(machine);
            if (!ok)
                std::printf("  %s\n", rig.error().c_str());
        }
        Machine &machine() { return rig.session().machine(); }
        Decoder &bus() { return machine().bus(); }
        Oo2Bridge &bridge() { return *machine().find<Oo2Bridge>(); }
        /// A 65816 read cycle (native mode's pins, or emulation mode's).
        uint8_t rd(uint32_t addr, bool emulation = false)
        {
            return bus().read_cycle(addr, static_cast<uint8_t>(BusCycle::STATUS_VDA |
                                                               (emulation ? BusCycle::STATUS_E : 0)));
        }
        void wr(uint32_t addr, uint8_t data, bool emulation = false)
        {
            bus().write_cycle(addr, data, static_cast<uint8_t>(BusCycle::STATUS_VDA |
                                                               (emulation ? BusCycle::STATUS_E : 0)));
        }
        /// `n` idle cycles, the timed cards caught up as a CPU's run loop does.
        void idle(uint64_t n)
        {
            for (uint64_t i = 0; i < n; ++i)
            {
                bus().idle();
                if (!(i % 32))
                    bus().irq();
            }
        }
        void idle_ms(unsigned n) { idle(uint64_t{n} * rig.cpu_hz() / 1000); }
        /// Idle cycles, as idle() runs them, until `pred` holds, checked every 32: at most `limit`, which only bounds
        /// a failure. @return whether it holds
        bool idle_until(const std::function<bool()> &pred, const Duration &limit)
        {
            const uint64_t n = limit.at(rig.cpu_hz());
            for (uint64_t i = 0; i < n && !pred(); i += 32)
                idle(32);
            return pred();
        }
        /// The SD card started up: READY, not BUSY, read as the driver reads STATUS.
        bool sd_up(const Duration &limit = ms(250))
        {
            return idle_until(
                [&] {
                    const uint8_t st = rd(SD + SdCard::STATUS);
                    return (st & SdCard::READY) && !(st & SdCard::BUSY);
                },
                limit);
        }
        /// The protocol card in `module` READY (its firmware up), as far as `limit`.
        bool dp_up(uint8_t module, const Duration &limit = ms(250))
        {
            return idle_until([&] { return rig.dp_card(module)->ready(); }, limit);
        }
        /// Idle until the card in `module` posts the REPLY tagged `tag` (its events read as they come). @return
        /// the REPLY (kind 0 if none came in `limit`)
        DpCard::Event reply(uint8_t module, uint8_t tag, const Duration &limit = ms(100))
        {
            DpCard::Event got;
            idle_until(
                [&] {
                    for (auto &e : rig.dp_events(module))
                        if (e.kind == dp::EV_REPLY && e.tag == tag)
                            got = std::move(e);
                    return got.kind == dp::EV_REPLY;
                },
                limit);
            return got;
        }
        /// Bank 0 is RAM for the CPU: BOOTCTL's SHADOW written 0.
        void shadow_off() { wr(NB + Oo2Bridge::BOOTCTL, 0); }

        // ---- DMA, by its registers -------------------------------------------------------------------------
        void dma_reg(uint32_t offset, uint32_t value, unsigned bytes)
        {
            for (unsigned i = 0; i < bytes; ++i)
                wr(DMA + offset + i, static_cast<uint8_t>(value >> (8 * i)));
        }
        /// Channel 3, memory to memory as a block, started; then idle cycles until its TC (at most `limit`).
        /// @return whether STATUS's bit 3 came
        bool copy(uint32_t from, uint32_t to, uint8_t dspace, uint16_t count, bool wide, uint64_t limit = 200000)
        {
            start_copy(from, to, dspace, count, wide);
            return tc(3, limit);
        }
        /// The same, started only.
        void start_copy(uint32_t from, uint32_t to, uint8_t dspace, uint16_t count, bool wide)
        {
            const uint32_t c = 3 * DmaController::BLOCK_SIZE;
            dma_reg(DmaController::STATUS, 0x08, 1); // its TC from before cleared
            dma_reg(c + DmaController::ADDR, from, 3);
            dma_reg(c + DmaController::ASPACE, 0, 1);
            dma_reg(c + DmaController::DEST, to, 3);
            dma_reg(c + DmaController::DSPACE, dspace, 1);
            dma_reg(c + DmaController::COUNT, count, 2);
            dma_reg(c + DmaController::MODE, DmaController::MEM_TO_MEM | DmaController::BLOCK, 1);
            dma_reg(c + DmaController::CARD,
                    static_cast<uint8_t>(DmaController::CARD_NONE | (wide ? DmaController::WIDE : 0)), 1);
            dma_reg(DmaController::CONTROL, 0x71, 1);
            dma_reg(c + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ, 1);
        }
        bool tc(unsigned channel, uint64_t limit)
        {
            DmaController *d = machine().find<DmaController>();
            for (uint64_t i = 0; i < limit; ++i)
            {
                if (d->peek(DmaController::STATUS) & (1u << channel))
                    return true;
                idle(1);
            }
            return (d->peek(DmaController::STATUS) & (1u << channel)) != 0;
        }

        // ---- a hand-written program --------------------------------------------------------------------------
        /// `code` at $002000, the reset vector at it, START, and run to its STP. @return whether it stopped
        bool run_program(const std::vector<uint8_t> &code)
        {
            rig.write_physical(0x002000, code);
            rig.write_physical(0x00FFFC, {0x00, 0x20});
            rig.session().start();
            rig.run(100000);
            return rig.stopped();
        }

        // ---- the device protocol's commands ------------------------------------------------------------------
        /// A command to the video card, run, and its REPLY. @return the reply's event (kind 0 if none came)
        DpCard::Event command(uint8_t op, const std::vector<uint8_t> &args)
        {
            static uint8_t tag = 0;
            ++tag;
            if (!rig.dp_command(VIDEO_MODULE, op, tag, args))
                return {};
            return reply(VIDEO_MODULE, tag);
        }
    };

    uint32_t u32_of(const std::vector<uint8_t> &d, size_t at)
    {
        return d.size() < at + 4 ? 0 : static_cast<uint32_t>(d[at] | d[at + 1] << 8 | d[at + 2] << 16 | d[at + 3] << 24);
    }

    /// The bootsel machine: the shadow off at every reset, bank 0's RAM the CPU's from the start.
    std::string bootsel_machine()
    {
        return kit_variant("oo2-bootsel.machine", "northbridge  oo2  rng_chip=locked", "northbridge  oo2  bootsel  rng_chip=locked");
    }

    /// The program reading the same ID byte twice, by a long load and by an absolute one with DBR at its bank, into
    /// $003000 and $003001: `bank` and `addr` the byte's.
    std::vector<uint8_t> read_twice(uint8_t bank, uint16_t addr)
    {
        const auto lo = static_cast<uint8_t>(addr), hi = static_cast<uint8_t>(addr >> 8);
        return {0x18, 0xFB,                   // CLC; XCE: native
                0xAF, lo, hi, bank,           // LDA long: the last byte fetched is the bank's
                0x8F, 0x00, 0x30, 0x00,       // STA $003000
                0xA9, bank, 0x48, 0xAB,       // LDA #bank; PHA; PLB
                0xAD, lo, hi,                 // LDA abs: the last byte fetched is the address's high byte
                0x8F, 0x01, 0x30, 0x00,       // STA $003001 (long: DBR is the I/O's)
                0xDB};                        // STP
    }
} // namespace

// ---- stage 1: the flash ----------------------------------------------------------------------------------------

TEST(a_flash_page_byte_wrong_changes_its_sum)
{
    Oo2 o;
    REQUIRE(o.ok);
    Flash *flash = o.machine().find_as<Flash>("flash");
    REQUIRE(flash != nullptr);
    const auto sum = [&o] { // page 1 through slot 0, as stage 1 sums it
        uint32_t s = 0;
        for (uint32_t i = 0; i < 0x10000; ++i)
            s += o.rig.peek_cpu(0xFC0000 + i);
        return s;
    };
    const uint32_t good = sum();
    const uint8_t byte = flash->Rom::peek(0x10123);
    const auto id = o.rig.fault_bits(0x10123, 1, 0x00, static_cast<uint8_t>(byte ^ 0x41), Space::Rom);
    REQUIRE(id != 0);
    CHECK_EQ(o.rd(0xFC0123), byte ^ 0x41); // the slot's read
    CHECK(sum() != good);
    CHECK_EQ(flash->Rom::peek(0x10123), byte); // the array itself is as it was: the read is wrong
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(o.rd(0xFC0123), byte);
    CHECK_EQ(sum(), good);
    CHECK(!o.rig.clear_fault(id)); // once
}

TEST(a_rompg_bit_stuck_shows_the_wrong_page)
{
    Oo2 o;
    REQUIRE(o.ok);
    Flash *flash = o.machine().find_as<Flash>("flash");
    REQUIRE(flash != nullptr);
    const auto page_bytes = [flash](unsigned page) {
        std::vector<uint8_t> v;
        for (uint32_t i = 0; i < 64; ++i)
            v.push_back(flash->Rom::peek(page * 0x10000 + i));
        return v;
    };
    const auto slot0 = [&o] {
        std::vector<uint8_t> v;
        for (uint32_t i = 0; i < 64; ++i)
            v.push_back(o.rd(0xFC0000 + i));
        return v;
    };
    REQUIRE(page_bytes(2) != page_bytes(6)); // the pages the fault confuses differ
    const auto id = o.rig.fault_rompg(0, 0xFF, 0x04); // ROMPG0's bit 2 stuck at 1
    REQUIRE(id != 0);
    o.wr(NB + Oo2Bridge::ROMPG0, 2);
    CHECK_EQ(o.rd(NB + Oo2Bridge::ROMPG0), 6);
    CHECK(slot0() == page_bytes(6));
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(o.rd(NB + Oo2Bridge::ROMPG0), 2);
    CHECK(slot0() == page_bytes(2));
    CHECK_EQ(o.rig.fault_rompg(3, 0xFF, 0), 0u); // no slot 3
}

// ---- stage 2: bank 0 ---------------------------------------------------------------------------------------------

TEST(the_shadow_stuck_at_1_keeps_bank_0_the_flashs)
{
    Oo2 o;
    REQUIRE(o.ok);
    o.rig.poke_physical(0x00FFF0, 0x5A); // RAM under the shadow
    const uint8_t rom = o.rig.peek_cpu(0xFFFFF0);
    REQUIRE(rom != 0x5A);
    const auto id = o.rig.fault_shadow_stuck();
    REQUIRE(id != 0);
    o.shadow_off();
    CHECK_EQ(o.rd(NB + Oo2Bridge::BOOTCTL), Oo2Bridge::BOOT_SHADOW); // a 0 written, 1 read back
    CHECK_EQ(o.rd(0x00FFF0), rom);
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(o.rd(NB + Oo2Bridge::BOOTCTL), Oo2Bridge::BOOT_SHADOW); // still on: nothing turned it off
    o.shadow_off();
    CHECK_EQ(o.rd(NB + Oo2Bridge::BOOTCTL), 0);
    CHECK_EQ(o.rd(0x00FFF0), 0x5A);
}

TEST(a_bad_cell_in_bank_0s_stack_and_a_march_bit)
{
    Oo2 o;
    REQUIRE(o.ok);
    o.shadow_off();
    const auto stack = o.rig.fault_bits(0x0001F0, 1, 0xFE, 0x00); // bit 0 stuck at 0 in the stack's page
    const auto march = o.rig.fault_bits(0x1A4123, 1, 0xFF, 0x08); // diag.md's report: READ 08, WROTE 00, BIT 3
    REQUIRE(stack != 0);
    REQUIRE(march != 0);
    o.wr(0x0001F0, 0xFF);
    o.wr(0x0001F1, 0xFF);
    o.wr(0x1A4123, 0x00);
    CHECK_EQ(o.rd(0x0001F0), 0xFE);
    CHECK_EQ(o.rd(0x0001F1), 0xFF); // its neighbour is fine
    CHECK_EQ(o.rd(0x1A4123), 0x08);
    CHECK_EQ(o.rig.peek_physical(0x1A4123), 0x08); // DMA's view and a tool's too: the cell is bad
    CHECK_EQ(o.rig.faults(), 2u);
    o.rig.clear_faults();
    CHECK_EQ(o.rig.faults(), 0u);
    CHECK_EQ(o.rd(0x0001F0), 0xFF);
    CHECK_EQ(o.rd(0x1A4123), 0x00);
}

// ---- stage 3: the CPU and the data lines --------------------------------------------------------------------------

TEST(a_bank_byte_latch_bit_stuck_folds_two_banks)
{
    Oo2 o;
    REQUIRE(o.ok);
    o.shadow_off();
    o.rig.poke_physical(0x000100, 0x11);
    o.rig.poke_physical(0x010100, 0x22);
    o.rig.poke_physical(0xEF0100, 0x33);
    const auto id = o.rig.fault_bank_latch(0xFE, 0x00); // A16 stuck at 0
    REQUIRE(id != 0);
    CHECK_EQ(o.rd(0x010100), 0x11); // bank $01 reads bank $00
    CHECK_EQ(o.rd(0xEF0100), 0x00); // bank $EF reads $EE: stage 3's banks no longer seen apart
    o.wr(0x7F0200, 0x44);           // a write to bank $7F lands in $7E
    CHECK_EQ(o.rig.peek_physical(0x7E0200), 0x44);
    CHECK_EQ(o.rig.peek_physical(0x7F0200), 0x00);
    CHECK_EQ(o.rig.peek_physical(0x010100), 0x22); // DMA and the tools drive their own A16-A23
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(o.rd(0x010100), 0x22);
    o.wr(0x7F0200, 0x55);
    CHECK_EQ(o.rig.peek_physical(0x7F0200), 0x55);
}

TEST(a_data_line_stuck_on_one_ram_part)
{
    Oo2 o;
    REQUIRE(o.ok);
    const auto id = o.rig.fault_bits(0x600000, 0x200000, 0xFF, 0x10); // part 3's D4 stuck at 1
    REQUIRE(id != 0);
    for (uint32_t a : {0x600000u, 0x7FFFFEu})
    {
        o.wr(a, 0x00);
        CHECK_EQ(o.rd(a), 0x10);
    }
    o.wr(0x5FFFFF, 0x00); // part 2
    o.wr(0x800000, 0x00); // part 4
    CHECK_EQ(o.rd(0x5FFFFF), 0x00);
    CHECK_EQ(o.rd(0x800000), 0x00);
    CHECK(o.rig.clear_fault(id));
    o.wr(0x600000, 0x00);
    CHECK_EQ(o.rd(0x600000), 0x00);
}

TEST(d8_d15_wrong_on_a_word_cycle_only)
{
    Oo2 o;
    REQUIRE(o.ok);
    std::vector<uint8_t> ones(16, 0xFF);
    o.rig.write_physical(0x100000, ones);
    const auto id = o.rig.fault_word_lane(0x000000, 0xF00000, 0x7F, 0x00); // D15 stuck at 0, word cycles only
    REQUIRE(id != 0);
    uint16_t w = 0;
    o.bus().dma_read_word(o.bus().master_route(0x100000, 0, false), w);
    CHECK_EQ(w, 0x7FFF);
    uint8_t b = 0;
    o.bus().dma_read(o.bus().master_route(0x100001, 0, false), b);
    CHECK_EQ(b, 0xFF);               // a byte cycle at the odd address: D0-D7
    CHECK_EQ(o.rd(0x100001), 0xFF);  // the CPU's: byte cycles, never D8-D15
    // D3's WIDE copy: the odd bytes come out wrong; the same copy in bytes is right.
    REQUIRE(o.copy(0x100000, 0x100100, 0, 16, true));
    CHECK_EQ(o.rd(0x100100), 0xFF);
    CHECK_EQ(o.rd(0x100101), 0x7F); // the odd byte, read and written with D15 low
    REQUIRE(o.copy(0x100000, 0x100200, 0, 16, false));
    CHECK_EQ(o.rd(0x100201), 0xFF);
    CHECK(o.rig.clear_fault(id));
    o.bus().dma_read_word(o.bus().master_route(0x100000, 0, false), w);
    CHECK_EQ(w, 0xFFFF);
    REQUIRE(o.copy(0x100000, 0x100300, 0, 16, true));
    CHECK_EQ(o.rd(0x100301), 0xFF);
    CHECK_EQ(o.rig.fault_word_lane(0x000001, 0x10, 0x7F, 0), 0u); // odd: refused
}

// ---- stages 4-6: the address lines, a part not answering, the march ------------------------------------------------

TEST(an_address_line_stuck_any_block_24_bits)
{
    Oo2 o;
    REQUIRE(o.ok);
    o.shadow_off();
    // A20 stuck at 0 over all of the CPU's RAM: $100000 is $000000.
    const auto a20 = o.rig.fault_address(0x000000, 0xF00000, ~(1u << 20), 0);
    REQUIRE(a20 != 0);
    o.wr(0x000010, 0x11);
    o.wr(0x100010, 0x22);
    CHECK_EQ(o.rd(0x000010), 0x22);
    CHECK_EQ(o.rd(0x100010), 0x22);
    CHECK(o.rig.clear_fault(a20));
    CHECK_EQ(o.rd(0x100010), 0x00); // its write went to $000010
    o.wr(0x100010, 0x22);
    CHECK_EQ(o.rd(0x000010), 0x22);
    CHECK_EQ(o.rd(0x100010), 0x22);
    o.wr(0x000010, 0x11);
    CHECK_EQ(o.rd(0x100010), 0x22); // two cells again
    // A23 stuck at 1, as a part's decode would take it: $123456 reaches $923456.
    const auto a23 = o.rig.fault_address(0x000000, 0x800000, 0xFFFFFF, 1u << 23);
    REQUIRE(a23 != 0);
    o.wr(0x123456, 0x5A);
    CHECK_EQ(o.rig.peek_physical(0x923456), 0x5A);
    CHECK(o.rig.clear_fault(a23));
    // A block of any size: A4 stuck at 0 inside part 3 only, 2 MB.
    const auto a4 = o.rig.fault_address(0x600000, 0x200000, ~(1u << 4), 0);
    REQUIRE(a4 != 0);
    o.wr(0x600010, 0x77);
    CHECK_EQ(o.rd(0x600000), 0x77);
    o.wr(0x400010, 0x66); // part 2 decodes its own
    CHECK_EQ(o.rd(0x400000), 0x00);
    CHECK(o.rig.clear_fault(a4));
    CHECK_EQ(o.rd(0x600010), 0x00); // the write went to $600000
}

TEST(two_address_lines_shorted)
{
    Oo2 o;
    REQUIRE(o.ok);
    const auto id = o.rig.fault_address_short(0x000000, 0xF00000, 21, 22); // each reads as A21 AND A22
    REQUIRE(id != 0);
    o.wr(0x200100, 0x21); // A21 alone: both read 0, so $000100
    o.wr(0x600100, 0x63); // both: as it is
    CHECK_EQ(o.rig.peek_physical(0x000100), 0x21);
    CHECK_EQ(o.rig.peek_physical(0x600100), 0x63);
    CHECK_EQ(o.rd(0x400100), 0x21); // A22 alone: $000100 too
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(o.rd(0x400100), 0x00);
    CHECK_EQ(o.rig.fault_address_short(0, 0x100, 3, 3), 0u);
}

TEST(a_ram_part_not_answering_floats)
{
    Oo2 o(bootsel_machine());
    REQUIRE(o.ok);
    o.rig.write_physical(0x601234, {0x99});
    const auto id = o.rig.fault_floating(0x600000, 0x200000); // part 3, its `ram` line floated
    REQUIRE(id != 0);
    REQUIRE(o.run_program(read_twice(0x60, 0x1234)));
    CHECK_EQ(o.rig.peek_physical(0x003000), 0x60); // the long load's bank byte, the last fetched
    CHECK_EQ(o.rig.peek_physical(0x003001), 0x12); // the absolute load's high byte
    CHECK(o.rig.clear_fault(id));
    REQUIRE(o.run_program(read_twice(0x60, 0x1234)));
    CHECK_EQ(o.rig.peek_physical(0x003000), 0x99);
    CHECK_EQ(o.rig.peek_physical(0x003001), 0x99);
}

// ---- stage 7: the north bridge and the clock ------------------------------------------------------------------------

TEST(the_poll_line_stuck_low_and_irqwho_wrong)
{
    Oo2 o;
    REQUIRE(o.ok);
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQWHO), Oo2Bridge::IRQWHO_NONE | Oo2Bridge::IV_SPURIOUS); // every card quiet
    const auto low = o.rig.fault_poll_low(5);
    REQUIRE(low != 0);
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQL), 0xDF);
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQH), 0xFF);
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQWHO), 5);
    CHECK_EQ(o.bridge().poll_id(), 5); // the vector's entry too
    CHECK(o.rig.clear_fault(low));
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQL), 0xFF);
    const auto who = o.rig.fault_irqwho(0x7F, 0x00); // NONE's bit lost
    REQUIRE(who != 0);
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQWHO), Oo2Bridge::IV_SPURIOUS);
    CHECK_EQ(o.bridge().poll_id(), Oo2Bridge::IV_SPURIOUS); // the poll itself is right
    CHECK(o.rig.clear_fault(who));
    CHECK_EQ(o.rd(NB + Oo2Bridge::IRQWHO), Oo2Bridge::IRQWHO_NONE | Oo2Bridge::IV_SPURIOUS);
    CHECK_EQ(o.rig.fault_poll_low(16), 0u);
}

TEST(the_rtcs_busy_stuck)
{
    Oo2 o;
    REQUIRE(o.ok);
    // The DS3231 started at a fixed time half way through its second, not from the host's clock: the test's
    // window is its first 4 ms or so, and the next second's edge is 500 ms away, so the bridge's read at that
    // edge (BUSY while it runs, TICK after) never falls in it. From the host's clock the edge fell anywhere: a
    // run that started 2-4 ms before one saw BUSY before the fault, or BUSY or TICK after it was cleared.
    REQUIRE(o.bridge().clock().ms() == 0);
    o.rig.session().set_rtc_time(Ds3231::Time{2026, 12, 5, 12, 0, 0, 7}, 500);
    o.idle_ms(2);
    const uint8_t was = o.rd(NB + Oo2Bridge::RTCCTL);
    REQUIRE(!(was & BackplaneBridge::RTC_BUSY));
    const auto id = o.rig.fault_rtc_busy();
    REQUIRE(id != 0);
    CHECK(o.rd(NB + Oo2Bridge::RTCCTL) & BackplaneBridge::RTC_BUSY);
    o.idle_ms(2); // NB5's millisecond, and more
    CHECK(o.rd(NB + Oo2Bridge::RTCCTL) & BackplaneBridge::RTC_BUSY);
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(o.rd(NB + Oo2Bridge::RTCCTL), was);
}

TEST(the_timebases_faults_carried)
{
    Oo2 o;
    REQUIRE(o.ok);
    // The DS3231 started at a fixed time on a second's edge, not from the host's clock: with the bridge's
    // millisecond count at 0 too, MSS is that count modulo 1,000 (within a millisecond), and the fault's
    // (count + 437) % 1000 stays 437 ms from it, so the two != checks below hold every run. From the host's
    // clock the second's edge fell anywhere, and each failed about one run in 1,000: the chip started about
    // 437 ms into its second makes the two the same.
    REQUIRE(o.bridge().clock().ms() == 0);
    o.rig.session().set_rtc_time(Ds3231::Time{2026, 12, 5, 12, 0, 0, 7}, 0);
    // MSF never set: a millisecond passes, and TBCTL still reads it clear.
    const auto never = o.rig.fault_timebase(Oo2Bridge::TimebaseFault::MsfNeverSet);
    REQUIRE(never != 0);
    o.idle_ms(2);
    CHECK(!(o.rd(NB + Oo2Bridge::TBCTL) & BackplaneBridge::TB_MSF));
    CHECK(o.rig.clear_fault(never));
    CHECK(o.rd(NB + Oo2Bridge::TBCTL) & BackplaneBridge::TB_MSF); // it was set all along
    // MSF not cleared by a 1.
    const auto sticky = o.rig.fault_timebase(Oo2Bridge::TimebaseFault::MsfNotClearedBy1);
    REQUIRE(sticky != 0);
    o.wr(NB + Oo2Bridge::TBCTL, BackplaneBridge::TB_MSF);
    CHECK(o.rd(NB + Oo2Bridge::TBCTL) & BackplaneBridge::TB_MSF);
    CHECK(o.rig.clear_fault(sticky));
    o.wr(NB + Oo2Bridge::TBCTL, BackplaneBridge::TB_MSF);
    CHECK(!(o.rd(NB + Oo2Bridge::TBCTL) & BackplaneBridge::TB_MSF));
    // MSS not restarted: SEC latches the free-running count modulo 1,000, not the second's milliseconds.
    o.idle_ms(1234);
    const auto mss_of = [&o] {
        o.rd(NB + Oo2Bridge::SEC); // the latch
        return static_cast<uint16_t>(o.rd(NB + Oo2Bridge::MSSL) | o.rd(NB + Oo2Bridge::MSSH) << 8);
    };
    const uint16_t right = mss_of();
    const auto mss = o.rig.fault_timebase(Oo2Bridge::TimebaseFault::MssNotRestarted);
    REQUIRE(mss != 0);
    const uint16_t wrong = mss_of();
    CHECK_EQ(wrong, (o.bridge().clock().ms() + 437) % 1000);
    CHECK(wrong != right);
    CHECK(o.rig.clear_fault(mss));
    CHECK(mss_of() != (o.bridge().clock().ms() + 437) % 1000); // the second's own again
}

TEST(the_clock_wrong_is_a_machine_file)
{
    // NB7's fault: the CPU's clock not what HZ says. A board with another oscillator is another machine file.
    Oo2 right;
    REQUIRE(right.ok);
    Oo2 wrong(kit_variant("oo2-slow.machine", "clock  cpu     ticks=28", "clock  cpu     ticks=30"));
    REQUIRE(wrong.ok);
    CHECK_EQ(right.rig.cpu_hz(), 10227272u);
    CHECK_EQ(wrong.rig.cpu_hz(), 9545454u);
    // The same count of native cycles, against the timebase's milliseconds (the OSC's): NB7 sees it.
    right.idle(1100000);
    wrong.idle(1100000);
    CHECK_EQ(right.bridge().clock().ms(), 107u); // 107.6 ms at 10,227,272 Hz
    CHECK_EQ(wrong.bridge().clock().ms(), 115u); // 115.2 ms at 9,545,454 Hz
}

// ---- stage 8: DMA ----------------------------------------------------------------------------------------------------

TEST(a_dma_channels_register_bit_stuck)
{
    Oo2 o;
    REQUIRE(o.ok);
    const uint32_t addr1 = 2 * DmaController::BLOCK_SIZE + DmaController::ADDR + 1;
    const auto id = o.rig.fault_dma_register(2, DmaController::ADDR + 1, 0xFF, 0x10); // ADDR's bit 12 stuck at 1
    REQUIRE(id != 0);
    CHECK_EQ(o.rd(DMA + addr1), 0x10); // at once: its reset value 0 reads $10
    o.wr(DMA + addr1, 0x00);
    CHECK_EQ(o.rd(DMA + addr1), 0x10);
    o.wr(DMA + addr1, 0xA5);
    CHECK_EQ(o.rd(DMA + addr1), 0xB5);
    o.wr(DMA + DmaController::BLOCK_SIZE + DmaController::ADDR + 1, 0x00); // channel 1's is fine
    CHECK_EQ(o.rd(DMA + DmaController::BLOCK_SIZE + DmaController::ADDR + 1), 0x00);
    o.machine().bus().reset(); // a stuck bit stays stuck through /RESET
    CHECK_EQ(o.rd(DMA + addr1), 0x10);
    CHECK(o.rig.clear_fault(id));
    o.wr(DMA + addr1, 0x00);
    CHECK_EQ(o.rd(DMA + addr1), 0x00);
    CHECK_EQ(o.rig.fault_dma_register(8, 0, 0xFF, 0), 0u);
}

TEST(asspace_ram_bit_ignored_topram_never_pulled)
{
    Oo2 o;
    REQUIRE(o.ok);
    std::vector<uint8_t> pattern;
    for (unsigned i = 0; i < 16; ++i)
        pattern.push_back(static_cast<uint8_t>(0xA0 + i));
    o.rig.write_physical(0x100000, pattern);
    const auto id = o.rig.fault_dma_topram_ignored();
    REQUIRE(id != 0);
    REQUIRE(o.copy(0x100000, 0xF00000, DmaController::SPACE_RAM, 16, false));
    CHECK(o.rig.read_physical(0xF00000, 16, true) == std::vector<uint8_t>(16, 0)); // the RAM under it untouched
    CHECK(o.rig.read_physical(0xF00000, 16) == pattern); // the aperture took it: what D5 says DMA mustn't touch
    CHECK(o.rig.clear_fault(id));
    REQUIRE(o.copy(0x100000, 0xF00100, DmaController::SPACE_RAM, 16, false));
    CHECK(o.rig.read_physical(0xF00100, 16, true) == pattern);
}

TEST(a_transfer_that_never_reaches_its_count)
{
    Oo2 o;
    REQUIRE(o.ok);
    o.rig.write_physical(0x100000, std::vector<uint8_t>(32, 0x6B));
    const auto id = o.rig.fault_dma_stall(3, 1);
    REQUIRE(id != 0);
    const uint32_t c = 3 * DmaController::BLOCK_SIZE;
    DmaController *dma = o.machine().find<DmaController>();
    const uint64_t from = o.rig.cycles();
    o.start_copy(0x100000, 0x100100, 0, 32, false);
    // To the stall (one byte left), then as long again: the last byte would have moved in a 31st of that.
    REQUIRE(o.idle_until([&] { return dma->peek(c + DmaController::COUNT) == 1; }, ms(10)));
    const uint64_t took = o.rig.cycles() - from;
    CHECK(!o.tc(3, took)); // no TC
    CHECK_EQ(o.rd(DMA + c + DmaController::COUNT), 1);             // one byte left
    CHECK(o.rd(DMA + DmaController::ACTIVE) & 0x08);              // still enabled
    CHECK_EQ(o.rig.peek_physical(0x10011E), 0x6B);
    CHECK_EQ(o.rig.peek_physical(0x10011F), 0x00);                // the last never moved
    CHECK(o.rig.clear_fault(id));
    CHECK(o.tc(3, 20000)); // it goes on to its count
    CHECK_EQ(o.rig.peek_physical(0x10011F), 0x6B);
}

// ---- stages 9-11: the protocol cards (the video card's, module 9) -------------------------------------------------

TEST(a_protocol_card_never_ready_and_fellback)
{
    Oo2 o;
    REQUIRE(o.ok);
    REQUIRE(o.dp_up(VIDEO_MODULE));
    REQUIRE(o.rd(VIDEO + dp::STATUS) & dp::ST_READY);
    const auto never = o.rig.fault_dp_never_ready(VIDEO_MODULE);
    REQUIRE(never != 0);
    // Its start-up over (P2's limit is 1 s; the card's own 20 ms): no READY to come.
    DpCard *video = o.rig.dp_card(VIDEO_MODULE);
    REQUIRE(o.idle_until([&] { return video->started(); }, ms(250)));
    CHECK(!(o.rd(VIDEO + dp::STATUS) & dp::ST_READY));
    CHECK(o.rig.clear_fault(never));
    CHECK(o.dp_up(VIDEO_MODULE));
    CHECK(o.rd(VIDEO + dp::STATUS) & dp::ST_READY);

    CHECK(!(o.rd(VIDEO + dp::FWSLOT) & dp::FW_FELLBACK));
    const auto fell = o.rig.fault_dp_fellback(VIDEO_MODULE);
    REQUIRE(fell != 0);
    CHECK(o.dp_up(VIDEO_MODULE));
    CHECK(o.rd(VIDEO + dp::FWSLOT) & dp::FW_FELLBACK); // P2's warning
    CHECK(o.rd(VIDEO + dp::STATUS) & dp::ST_READY);    // up, on the image it ran
    CHECK(o.rig.clear_fault(fell));
    CHECK(o.dp_up(VIDEO_MODULE));
    CHECK(!(o.rd(VIDEO + dp::FWSLOT) & dp::FW_FELLBACK));
    CHECK_EQ(o.rig.fault_dp_never_ready(0xA), 0u); // no sound card fitted
}

TEST(dp_magic_and_dp_class_wrong)
{
    Oo2 o;
    REQUIRE(o.ok);
    const uint8_t cls = o.rd(VIDEO + dp::CLASS);
    CHECK_EQ(cls, dp::CLASS_VIDEO);
    const auto magic = o.rig.fault_dp_register(VIDEO_MODULE, dp::MAGIC, 0xFF, 0x01);
    REQUIRE(magic != 0);
    CHECK_EQ(o.rd(VIDEO + dp::MAGIC), 0x45); // "E", not "D"
    CHECK_EQ(o.rd(VIDEO + dp::MAGIC + 1), 0x50);
    CHECK(o.rig.clear_fault(magic));
    CHECK_EQ(o.rd(VIDEO + dp::MAGIC), 0x44);
    const auto klass = o.rig.fault_dp_register(VIDEO_MODULE, dp::CLASS, 0x00, dp::CLASS_SOUND);
    REQUIRE(klass != 0);
    CHECK_EQ(o.rd(VIDEO + dp::CLASS), dp::CLASS_SOUND);
    CHECK(o.rig.clear_fault(klass));
    CHECK_EQ(o.rd(VIDEO + dp::CLASS), cls);
    CHECK_EQ(o.rig.fault_dp_register(VIDEO_MODULE, 0x7F, 0, 0), 0u); // the card's own: not the base's
}

TEST(identify_disagreeing_and_selftest_failing)
{
    Oo2 o;
    REQUIRE(o.ok);
    REQUIRE(o.dp_up(VIDEO_MODULE));
    const uint8_t cls = o.rd(VIDEO + dp::CLASS);
    const auto ident = o.rig.fault_dp_identify(VIDEO_MODULE, 4, 0xFF); // the class byte
    REQUIRE(ident != 0);
    auto e = o.command(dp::IDENTIFY, {});
    REQUIRE(e.kind == dp::EV_REPLY);
    REQUIRE(e.data.size() >= dp::IDENT_LEN);
    CHECK(e.data[4] != cls); // P3: the reply disagrees with DP_CLASS
    CHECK(o.rig.clear_fault(ident));
    e = o.command(dp::IDENTIFY, {});
    REQUIRE(e.data.size() >= dp::IDENT_LEN);
    CHECK_EQ(e.data[4], cls);

    const auto self = o.rig.fault_dp_selftest(VIDEO_MODULE, 0x2);
    REQUIRE(self != 0);
    e = o.command(dp::SELFTEST, {0xFF, 0xFF, 0xFF, 0xFF});
    const uint32_t tested = u32_of(e.data, 0);
    REQUIRE(tested & 0x2);
    CHECK_EQ(u32_of(e.data, 4), 0x2u); // P5: that part fails
    CHECK(o.rig.clear_fault(self));
    e = o.command(dp::SELFTEST, {0xFF, 0xFF, 0xFF, 0xFF});
    CHECK_EQ(u32_of(e.data, 4), 0u);
}

TEST(a_bad_card_memory_cell_fails_checksum)
{
    Oo2 o;
    REQUIRE(o.ok);
    REQUIRE(o.dp_up(VIDEO_MODULE));
    auto e = o.command(dp::MEM_ALLOC, {0x01, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00}); // handle 1, 4 KB
    REQUIRE(e.kind == dp::EV_REPLY);
    REQUIRE(e.status == 0);
    const DpCard::Handle *h = o.rig.dp_card(VIDEO_MODULE)->handle(1);
    REQUIRE(h != nullptr);
    const std::vector<uint8_t> pattern(4096, 0x00);
    const uint32_t want = Crc32::of(pattern.data(), pattern.size());
    const std::vector<uint8_t> checksum{0x01, 0x00, 0, 0, 0, 0, 0, 0, 0, 0}; // handle 1, all of it
    const auto id = o.rig.fault_dp_memory(VIDEO_MODULE, h->addr + 0x123, 0xFF, 0x08);
    REQUIRE(id != 0);
    CHECK(o.rig.dp_write(VIDEO_MODULE, 1, 0, pattern));
    e = o.command(dp::CHECKSUM, checksum);
    CHECK(u32_of(e.data, 0) != want); // P4
    CHECK_EQ(o.rig.dp_read(VIDEO_MODULE, 1, 0x123, 1).at(0), 0x08);
    CHECK(o.rig.clear_fault(id));
    CHECK(o.rig.dp_write(VIDEO_MODULE, 1, 0, pattern));
    e = o.command(dp::CHECKSUM, checksum);
    CHECK_EQ(u32_of(e.data, 0), want);
}

TEST(the_cards_line_dead)
{
    Oo2 o;
    REQUIRE(o.ok);
    REQUIRE(o.dp_up(VIDEO_MODULE)); // READY's edge in DP_ISR
    o.wr(VIDEO + dp::IEN, dp::IRQ_READY);
    CHECK(!(o.rd(NB + Oo2Bridge::IRQH) & 0x02)); // ID 9 in the poll
    const auto id = o.rig.fault_dp_irq_dead(VIDEO_MODULE);
    REQUIRE(id != 0);
    CHECK(o.rd(NB + Oo2Bridge::IRQH) & 0x02);
    CHECK(o.rd(VIDEO + dp::ISR) & dp::IRQ_READY); // its registers say it should
    CHECK(o.rig.clear_fault(id));
    CHECK(!(o.rd(NB + Oo2Bridge::IRQH) & 0x02));
}

// ---- stage 10: the sound card (module $A, on a variant of the kit's machine: the kit has none) -------------------

namespace
{
    constexpr uint8_t SOUND_MODULE = 0xA;

    std::string sound_machine()
    {
        const std::string video = "dpvideo   9000-9FFF  space=io  name=video  irq  drq";
        return kit_variant("oo2-sound.machine", video, video + "\ndpsound   A000-AFFF  space=io  name=sound  irq  drq\n#");
    }

    /// A command to the sound card, run, and its REPLY's status ($FF: none came).
    uint8_t sound_command(Oo2 &o, uint8_t op, uint8_t tag, const std::vector<uint8_t> &args)
    {
        if (!o.rig.dp_command(SOUND_MODULE, op, tag, args))
            return 0xFF;
        const DpCard::Event e = o.reply(SOUND_MODULE, tag);
        return e.kind == dp::EV_REPLY ? e.status : 0xFF;
    }

    /// Stage 10's "a short stream's rate": 4,800 frames of 48 kHz (100 ms) through the stream's commands, its
    /// bytes through DP_DATA. @return the ms until its STREAM_ENDED (0: none in 400 ms)
    unsigned stream_ms(Oo2 &o)
    {
        DpSound *snd = o.machine().find<DpSound>();
        if (!snd || sound_command(o, SoundFw::DP_STREAM_OPEN, 1,
                                  {30, 0, 0, 0x80, 0xBB, 3, 0, 0, 1, 0, 0, 0x40, 0, 0, 0}) != 0)
            return 0;
        constexpr unsigned FRAMES = 4800;
        if (sound_command(o, SoundFw::DP_STREAM_DATA, 2, {30, 0, 0x00, 0x4B, 0, 0}) != 0) // 19,200 bytes
            return 0;
        for (unsigned i = 0; i < FRAMES * 4; ++i)
            snd->write(dp::DATA, static_cast<uint8_t>((i & 0x100) ? 0x30 : 0xD0));
        if (!o.idle_until([&] { return !(snd->peek(dp::STATUS) & dp::ST_XFER); }, ms(10))) // the bytes taken
            return 0;
        if (sound_command(o, SoundFw::DP_STREAM_END, 3, {30, 0}) != 0)
            return 0;
        for (unsigned ms = 0; ms < 400; ++ms)
        {
            o.idle_ms(1);
            for (const auto &e : o.rig.dp_events(SOUND_MODULE))
                if (e.kind == SoundFw::EV_STREAM_ENDED)
                    return ms + 1;
        }
        return 0;
    }
}

TEST(the_sound_cards_protocol_faults_and_its_codec_clock)
{
    Oo2 o(sound_machine());
    REQUIRE(o.ok);
    REQUIRE(o.rig.dp_card(SOUND_MODULE) != nullptr);
    REQUIRE(o.dp_up(SOUND_MODULE));
    CHECK_EQ(o.rd(0xF8A000 + dp::CLASS), dp::CLASS_SOUND);
    // The base's faults reach it by its module, as the video card's.
    const auto self = o.rig.fault_dp_selftest(SOUND_MODULE, 0x4);
    REQUIRE(self != 0);
    CHECK(o.rig.dp_command(SOUND_MODULE, dp::SELFTEST, 0x60, {0xFF, 0xFF, 0xFF, 0xFF}));
    const DpCard::Event selftest = o.reply(SOUND_MODULE, 0x60);
    CHECK(selftest.kind == dp::EV_REPLY);
    CHECK_EQ(selftest.kind == dp::EV_REPLY ? u32_of(selftest.data, 4) : 0xDEADu, 0x4u);
    CHECK(o.rig.clear_fault(self));
    const auto magic = o.rig.fault_dp_register(SOUND_MODULE, dp::MAGIC, 0xFF, 0x01);
    REQUIRE(magic != 0);
    CHECK_EQ(o.rd(0xF8A000 + dp::MAGIC), 0x45);
    CHECK(o.rig.clear_fault(magic));
    CHECK_EQ(o.rd(0xF8A000 + dp::MAGIC), 0x44);

    // The codec's clock: a stream of 100 ms takes that, 25% fast about 80.
    const unsigned right = stream_ms(o);
    CHECK(right >= 95 && right <= 110);
    CHECK_EQ(sound_command(o, SoundFw::DP_STREAM_CLOSE, 4, {30, 0}), 0);
    const auto codec = o.rig.fault_sound_codec(250'000);
    REQUIRE(codec != 0);
    const unsigned fast = stream_ms(o);
    CHECK(fast >= 75 && fast <= 88);
    CHECK_EQ(sound_command(o, SoundFw::DP_STREAM_CLOSE, 5, {30, 0}), 0);
    CHECK(o.rig.clear_fault(codec));
    CHECK_EQ(stream_ms(o), right);
    CHECK_EQ(o.rig.fault_sound_codec(0), 0u);
}

TEST(no_sound_card_no_codec_fault)
{
    Oo2 o; // the kit's machine: no sound card
    REQUIRE(o.ok);
    CHECK_EQ(o.rig.fault_sound_codec(1000), 0u);
    CHECK(!o.rig.error().empty());
}

// ---- stages 12-13: storage, USB, serial and the panel -------------------------------------------------------------

namespace
{
    std::vector<uint8_t> card_image()
    {
        std::vector<uint8_t> card(8 * 512);
        for (size_t i = 0; i < card.size(); ++i)
            card[i] = static_cast<uint8_t>(i * 7 + i / 512);
        return card;
    }

    /// READ of `lba` on `unit` (0, the card's own sectors), one sector; idle until it's done or its data is there.
    /// @return STATUS
    uint8_t sd_read(Oo2 &o, uint8_t lba, uint8_t unit = 0)
    {
        o.wr(SD + SdCard::UNIT, unit);
        for (unsigned i = 0; i < 4; ++i)
            o.wr(SD + SdCard::LBA + i, i ? 0 : lba);
        o.wr(SD + SdCard::COUNT, 1);
        o.wr(SD + SdCard::COUNT + 1, 0);
        o.wr(SD + SdCard::CMD, SdCard::READ);
        for (unsigned i = 0; i < 100; ++i)
        {
            const uint8_t s = o.rd(SD + SdCard::STATUS);
            if ((s & SdCard::DATA_READY) || !(s & SdCard::BUSY))
                return s;
            o.idle(100);
        }
        return o.rd(SD + SdCard::STATUS);
    }

    /// The rest of a sector out of DATA, so the card is free for the next command.
    void sd_drain(Oo2 &o)
    {
        for (unsigned i = 0; i < 600 && (o.rd(SD + SdCard::STATUS) & SdCard::BUSY); ++i)
            o.rd(SD + SdCard::DATA);
    }

    /// MOUNT `path` as `unit` through the registers, waiting for it. @return ERROR (0: mounted)
    uint8_t sd_mount(Oo2 &o, uint8_t unit, const std::string &path)
    {
        std::vector<uint8_t> p(SdCard::SECTOR, 0);
        p[0] = unit;
        std::copy(path.begin(), path.end(), p.begin() + 2);
        o.wr(SD + SdCard::UNIT, 0);
        o.wr(SD + SdCard::CMD, SdCard::MOUNT);
        for (uint8_t b : p)
            o.wr(SD + SdCard::DATA, b);
        for (unsigned i = 0; i < 100 && (o.rd(SD + SdCard::STATUS) & SdCard::BUSY); ++i)
            o.idle(100);
        return o.rd(SD + SdCard::ERROR);
    }
} // namespace

TEST(an_sd_read_error_and_dataw_swapped)
{
    Oo2 o;
    REQUIRE(o.ok);
    const auto card = card_image();
    REQUIRE(o.rig.insert_sd(card));
    REQUIRE(o.sd_up()); // started up
    const auto err = o.rig.fault_sd_read(1);
    REQUIRE(err != 0);
    uint8_t s = sd_read(o, 1);
    CHECK(s & SdCard::ERR);
    CHECK_EQ(o.rd(SD + SdCard::ERROR), SdCard::ERR_CRC);
    CHECK(sd_read(o, 2) & SdCard::DATA_READY); // another sector reads
    sd_drain(o);
    CHECK(o.rig.clear_fault(err));
    s = sd_read(o, 1);
    CHECK(s & SdCard::DATA_READY);
    CHECK(!(s & SdCard::ERR));
    sd_drain(o);

    // DATAW's bytes swapped: SD3's three ways disagree.
    const auto swap = o.rig.fault_sd_dataw_swapped();
    REQUIRE(swap != 0);
    REQUIRE(sd_read(o, 3) & SdCard::DATA_READY);
    const uint8_t at14 = o.rd(SD + SdCard::DATAW), at15 = o.rd(SD + SdCard::DATAW + 1);
    CHECK_EQ(at14, card[3 * 512 + 1]);
    CHECK_EQ(at15, card[3 * 512 + 0]);
    CHECK_EQ(o.rd(SD + SdCard::DATA), card[3 * 512 + 2]); // DATA itself is right
    const uint16_t word = o.rig.sd()->dack_read_word(false);
    CHECK_EQ(word, static_cast<uint16_t>(card[3 * 512 + 3] << 8 | card[3 * 512 + 4])); // the lanes swapped
    sd_drain(o);
    CHECK(o.rig.clear_fault(swap));
    REQUIRE(sd_read(o, 3) & SdCard::DATA_READY);
    CHECK_EQ(o.rd(SD + SdCard::DATAW), card[3 * 512 + 0]);
    CHECK_EQ(o.rd(SD + SdCard::DATAW + 1), card[3 * 512 + 1]);
}

TEST(an_sd_read_error_on_an_image_unit)
{
    // 0.12.0: fault_sd_read(unit, lba) fails a READ of a mounted image's sector, the sector as the unit numbers
    // it; the card's own sectors (unit 0) and the unit's others read; fault_sd_read(lba) stays unit 0's.
    Oo2 o;
    REQUIRE(o.ok);
    fat_card::Bytes image(8 * 512);
    for (size_t i = 0; i < image.size(); ++i)
        image[i] = static_cast<uint8_t>(i / 512 * 37 + i * 3);
    REQUIRE(o.rig.insert_sd(fat_card::make_card({{"/DISK.IMG", image}})));
    REQUIRE(o.sd_up()); // started up
    REQUIRE(sd_mount(o, 1, "/DISK.IMG") == 0);
    CHECK_EQ(o.rig.fault_sd_read(8, 2), 0u); // no unit 8
    CHECK(!o.rig.error().empty());

    const auto err = o.rig.fault_sd_read(1, 2);
    REQUIRE(err != 0);
    uint8_t s = sd_read(o, 2, 1);
    CHECK(s & SdCard::ERR);
    CHECK_EQ(o.rd(SD + SdCard::ERROR), SdCard::ERR_CRC);
    REQUIRE(sd_read(o, 3, 1) & SdCard::DATA_READY); // the unit's next sector reads
    CHECK_EQ(o.rd(SD + SdCard::DATA), image[3 * 512]);
    sd_drain(o);
    CHECK(sd_read(o, 2, 0) & SdCard::DATA_READY); // the card's own sector 2 isn't faulted
    sd_drain(o);
    CHECK(o.rig.clear_fault(err));
    s = sd_read(o, 2, 1);
    REQUIRE(s & SdCard::DATA_READY);
    CHECK(!(s & SdCard::ERR));
    CHECK_EQ(o.rd(SD + SdCard::DATA), image[2 * 512]);
    CHECK_EQ(o.rd(SD + SdCard::DATA), image[2 * 512 + 1]);
    sd_drain(o);

    // Every sector of the unit; then unit 0's fault, the old call, leaves the unit alone.
    const auto any = o.rig.fault_sd_read(1, SdCard::ANY_LBA);
    REQUIRE(any != 0);
    CHECK(sd_read(o, 5, 1) & SdCard::ERR);
    CHECK(o.rig.clear_fault(any));
    const auto unit0 = o.rig.fault_sd_read(2);
    REQUIRE(unit0 != 0);
    CHECK(sd_read(o, 2, 1) & SdCard::DATA_READY);
    sd_drain(o);
    CHECK(sd_read(o, 2, 0) & SdCard::ERR);
    CHECK(o.rig.clear_fault(unit0));
}

TEST(com2s_loopback_broken)
{
    Oo2 o;
    REQUIRE(o.ok);
    const uint32_t com2 = SERIAL + SerialCard::COM2;
    o.wr(com2 + UartChannel::LCR, UartChannel::LCR_DLAB);
    o.wr(com2 + UartChannel::DLL, 1); // 115,200 baud
    o.wr(com2 + UartChannel::DLM, 0);
    o.wr(com2 + UartChannel::LCR, 0x03); // 8N1
    o.wr(com2 + UartChannel::MCR, UartChannel::MCR_LOOP);
    const auto echo = [&o, com2](uint8_t v) {
        o.wr(com2 + UartChannel::THR, v);
        o.idle_until([&] { return (o.rd(com2 + UartChannel::LSR) & UartChannel::LSR_DR) != 0; }, ms(10)); // back
        return o.rd(com2 + UartChannel::RBR);
    };
    CHECK_EQ(echo(0x5F), 0x5F);
    const auto id = o.rig.fault_com2_loopback();
    REQUIRE(id != 0);
    CHECK_EQ(echo(0x5F), 0x57); // SR3: bit 3 lost
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(echo(0x5F), 0x5F);
}

TEST(the_vias_timer_wrong)
{
    Oo2 o;
    REQUIRE(o.ok);
    const auto samples = [&o] { // T2's low byte, sampled at cycles of each parity
        o.wr(VIA + 8, 0xFF);
        o.wr(VIA + 9, 0xFF);
        unsigned odd = 0;
        for (unsigned i = 0; i < 16; ++i)
        {
            o.idle(i + 1);
            odd += o.rd(VIA + 8) & 1;
        }
        return odd;
    };
    CHECK(samples() > 0);
    const auto id = o.rig.fault_register(0x6048, 0xFE, 0x00); // T2C-L's bit 0 stuck at 0: SR2's count is off
    REQUIRE(id != 0);
    CHECK_EQ(samples(), 0u);
    CHECK(o.rig.clear_fault(id));
    CHECK(samples() > 0);
}

TEST(a_display_bit_stuck)
{
    Oo2 o;
    REQUIRE(o.ok);
    o.wr(CONSOLE + ConsoleCard::CTRL, ConsoleCard::SHOW_DISPLAY);
    const auto lit = [&o](uint8_t v) {
        o.wr(CONSOLE + ConsoleCard::DISPLAY, v);
        const auto l = o.rig.session().lights();
        uint8_t on = 0;
        for (unsigned i = 0; i < 8; ++i)
            if (l.data[i] > 0.5f)
                on = static_cast<uint8_t>(on | 1u << i);
        return on;
    };
    CHECK_EQ(lit(0xFF), 0xFF);
    const auto id = o.rig.fault_register(0xE000 + ConsoleCard::DISPLAY, 0xFF, 0x00, 0xFB, 0x00); // bit 2 stuck at 0
    REQUIRE(id != 0);
    CHECK_EQ(lit(0xFF), 0xFB); // C2's walking bit misses a light
    CHECK_EQ(lit(0x04), 0x00);
    CHECK(o.rig.clear_fault(id));
    CHECK_EQ(lit(0x04), 0x04);
}

TEST(an_id_byte_read_twice_disagreeing)
{
    Oo2 o(bootsel_machine());
    REQUIRE(o.ok);
    REQUIRE(o.run_program(read_twice(0xF8, 0xA07F))); // module A's ID byte: no card (the sound card isn't fitted)
    CHECK_EQ(o.rig.peek_physical(0x003000), 0xFF); // the pull-ups, both times
    CHECK_EQ(o.rig.peek_physical(0x003001), 0xFF);
    const auto id = o.rig.fault_floating(0xA000, 0x1000, Space::Io); // a floating bus instead
    REQUIRE(id != 0);
    REQUIRE(o.run_program(read_twice(0xF8, 0xA07F)));
    CHECK_EQ(o.rig.peek_physical(0x003000), 0xF8);
    CHECK_EQ(o.rig.peek_physical(0x003001), 0xA0); // read twice, two answers
    CHECK(o.rig.clear_fault(id));
    REQUIRE(o.run_program(read_twice(0xF8, 0xA07F)));
    CHECK_EQ(o.rig.peek_physical(0x003000), 0xFF);
    CHECK_EQ(o.rig.peek_physical(0x003001), 0xFF);
}

// ---- the Rig's bookkeeping ---------------------------------------------------------------------------------------

TEST(faults_go_with_the_machine)
{
    Oo2 o;
    REQUIRE(o.ok);
    CHECK(o.rig.fault_shadow_stuck() != 0);
    CHECK(o.rig.fault_bits(0x100000, 1, 0x00, 0xAA) != 0);
    CHECK_EQ(o.rig.faults(), 2u);
    REQUIRE(o.rig.power_cycle());
    CHECK_EQ(o.rig.faults(), 0u);
    CHECK(!o.bridge().faults().shadow_stuck); // a new bridge
    o.wr(0x100000, 0x01);
    CHECK_EQ(o.rd(0x100000), 0x01); // and no overlay
    CHECK_EQ(o.rig.fault_bits(0xFFFFFF, 2, 0, 0), 0u); // past A23
    CHECK(!o.rig.error().empty());
}

int main()
{
    return run_all();
}
