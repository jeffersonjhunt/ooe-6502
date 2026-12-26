/**
 * @file test_oo2_proof.cpp
 * @brief The OO-2's milestones M1-M5: its proof machine booting to its banner, and the north bridge's parts.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * machines/oo2-proof is ooe-6502's copy of oo-2.machine with its own test ROM (test/host/roms/oo2proof.s); M1
 * is done when that ROM comes out of reset through the boot shadow, goes native, jumps long into ROM_FIXED,
 * copies the vectors, turns the shadow off, shows a slot's page and prints its banner on COM1, which the test
 * API's Rig sees (oo-2's hw/design.md, "The order of work"). The other cases hold the bridge's parts to the spec
 * one at a time, on the same machine with the CPU left out: the boot shadow (reads from the fixed page, writes to
 * RAM, BOOTCTL written to 0 only), ROMPG0-ROMPG2, ROMCTL's FLWE, the I/O and ROM wait states, the registers M1
 * leaves to M2, and the machine file's new words.
 *
 * M3 (DMA and storage): the ROM's lines for the RAM under the top megabyte, the flash by DMA, a fly-by from the
 * flash and the SD card's word port, on a card built here; and, on the bus by hand, DMA revision 4's registers,
 * /TOPRAM, the flash's space and its wait state, the mirror on channel 7, and the SD card's revision 2.
 *
 * M4 (the video card on the device protocol): the ROM's lines for the card found, drawn on and shown, its banner
 * on the screen (the test API's screen_text()) and a frame's pixels; the aperture's wait states on the bus, where
 * M3's cases had nothing answering. The card itself is test_dpvideo's.
 *
 * M5 (input and the panel): the ROM's lines for the USB card and the Console card found by their IDs, a gamepad's
 * state and the switches (set by the test before it boots: test API 0.6.0's pad()), on COM1 and the screen; then
 * the Console card's EXAM and DEP while the ROM runs (exam(), dep()), the external grant's cycles in the session's
 * trace, in time while it runs and at one cycle number while halted. The cards themselves are test_usb's and
 * test_console_card's.
 */

#include "harness.h"
#include "test_support.h"

#include "dma_controller.h"
#include "dp_sound.h"
#include "dp_video.h"
#include "flash.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "sd_card.h"
#include "sd_media.h"
#include "serial_card.h"
#include "tl16c552a.h"
#include "usb_card.h"
#include "console_card.h"
#include "ooe/test_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <unistd.h>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string MACHINE = EMU_OO2_PROOF;

    constexpr uint32_t NB = 0xF8D000;
    constexpr uint32_t COM1_SCR = 0xF86007;
    constexpr uint32_t DMA = 0xF88000; // M3: revision 4's block
    constexpr uint32_t SD = 0xF87000;  // M3: the SD card's revision 2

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
        /// M3: bytes into RAM at a physical address, no cycle.
        void write_physical_bytes(uint32_t at, const std::vector<uint8_t> &bytes)
        {
            for (size_t i = 0; i < bytes.size(); ++i)
                bus().write_physical(static_cast<uint32_t>(at + i), bytes[i]);
        }
        /// M3: a DMA register's bytes, low first, as the CPU writes them.
        void dma_reg(uint32_t offset, uint32_t value, unsigned bytes)
        {
            for (unsigned i = 0; i < bytes; ++i)
                write_cycles(DMA + offset + i, static_cast<uint8_t>(value >> (8 * i)));
        }
        /// M3: channel `n`'s registers but CTRL, and the master enable with no burst limit.
        void channel(unsigned n, uint32_t addr, uint8_t aspace, uint32_t dest, uint8_t dspace, uint16_t count,
                     uint8_t mode, uint8_t card)
        {
            const uint32_t c = n * DmaController::BLOCK_SIZE;
            dma_reg(c + DmaController::ADDR, addr, 3);
            dma_reg(c + DmaController::ASPACE, aspace, 1);
            dma_reg(c + DmaController::DEST, dest, 3);
            dma_reg(c + DmaController::DSPACE, dspace, 1);
            dma_reg(c + DmaController::COUNT, count, 2);
            dma_reg(c + DmaController::MODE, mode, 1);
            dma_reg(c + DmaController::CARD, card, 1);
            dma_reg(DmaController::CONTROL, 0x71, 1);
        }
        /// M3: channel 3's copy started, and the CPU's next read of RAM (bank 1: the shadow's bank 0 takes a wait
        /// state), which waits for it: @return its cycles
        uint64_t copy(uint32_t from, uint8_t aspace, uint32_t to, uint8_t dspace, uint16_t count, bool wide = false)
        {
            channel(3, from, aspace, to, dspace, count, DmaController::MEM_TO_MEM | DmaController::BLOCK,
                    static_cast<uint8_t>(DmaController::CARD_NONE | (wide ? DmaController::WIDE : 0)));
            dma_reg(3 * DmaController::BLOCK_SIZE + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ,
                    1);
            return read_cycles(0x010100);
        }
        /// M3: idle cycles until DMA's STATUS has `bits`, at most `limit`, the timed cards caught up as a CPU's
        /// run loop does. @return the cycles the bus master took in them
        uint64_t run_until_tc(uint8_t bits, uint64_t limit = 2'000'000)
        {
            uint64_t taken = 0;
            for (uint64_t i = 0; i < limit && !(m->find<DmaController>()->peek(DmaController::STATUS) & bits); ++i)
            {
                bus().idle();
                taken += bus().wait_states();
                if (!(i % 32))
                    bus().irq();
            }
            return taken;
        }
        /// M3: `n` idle cycles, the timed cards caught up.
        void idle(uint64_t n)
        {
            for (uint64_t i = 0; i < n; ++i)
            {
                bus().idle();
                if (!(i % 32))
                    bus().irq();
            }
        }
        /// Idle cycles, as idle() runs them, until `pred` holds (checked every 32), at most `limit`: the limit only
        /// bounds a failure. @return whether it holds
        bool idle_until(const std::function<bool()> &pred, uint64_t limit)
        {
            for (uint64_t i = 0; i < limit && !pred(); i += 32)
                idle(32);
            return pred();
        }
        /// A register's byte, by a read cycle (the card brought up to now, as a driver's read does).
        uint8_t reg(uint32_t addr)
        {
            uint8_t v = 0;
            read_cycles(addr, &v);
            return v;
        }
    };

    /// M3's SD card, built here (no fixture): eight sectors, 1 and 2 each beginning with the line the proof ROM
    /// prints from it.
    const std::string SECTOR1 = "sector 1 through DATAW", SECTOR2 = "sector 2 by DMA";
    std::vector<uint8_t> proof_card()
    {
        std::vector<uint8_t> card(8 * 512, 0);
        std::copy(SECTOR1.begin(), SECTOR1.end(), card.begin() + 512);
        std::copy(SECTOR2.begin(), SECTOR2.end(), card.begin() + 1024);
        for (size_t i = 0; i < card.size(); ++i)
            if (!card[i] && i % 512 >= 64)
                card[i] = static_cast<uint8_t>(i * 7); // the rest of each sector not all zeros
        return card;
    }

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
    // M1's done-check, on the test API's Rig: the ROM's own checks of what it did, then its slot's pages; M2's, M3's,
    // M4's and M5's lines after (M3's SD card built here, in the slot before the ROM runs; M5's gamepad and switches
    // set here too).
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    REQUIRE(rig.insert_sd(proof_card(), "proof"));
    REQUIRE(rig.pad(0, UsbCard::PAD_UP | UsbCard::PAD_A | UsbCard::PAD_START));
    rig.session().set_switches(0x5A0F12);
    CHECK(rig.cpu() == "w65c816s");
    CHECK(rig.regs816().e); // out of reset in emulation mode
    CHECK(rig.wait_for("ready\r\n", ms(600))); // COM1 at 19,200 baud: the lines take most of it
    CHECK_EQ(rig.take_output(), std::string("\r\nOO-2 proof ROM (ooe-6502, M5)\r\n"
                                            "bridge D5: shadow off, vectors in RAM, bank 0 written under the shadow\r\n"
                                            "slot 0: page 1\r\n"
                                            "slot 0: page 2\r\n"
                                            "IVBASE F840; IRQWHO 06; the serial IRQ took entry 06\r\n"
                                            "the tick's IRQ took entry 0D\r\n"
                                            "timebase: 5 ms counted\r\n"
                                            "rtc: BUSY clear, SEC in BCD; rng: RNGST E0, RNGCNT 20\r\n"
                                            "emulation mode: the store at F900 kept; NB+03 reads FF\r\n"
                                            "dma 84: 256 bytes to the RAM under F00000 and back; the CPU reads "
                                            "the aperture there\r\n"
                                            "flash: page 3 by DMA, as slot 1 shows it\r\n"
                                            "page 3 to COM1 by a fly-by\r\n"
                                            "sd 72: IDENTIFY's word port; DATAW: " + SECTOR1 + "\r\n"
                                            "sd by DMA, WIDE: " + SECTOR2 + "\r\n"
                                            "video 93 in module 09: DP class 01, device 0093\r\n"
                                            "video: palette, font by DMA, text and a 640x480 I8 surface at F01500\r\n"
                                            "video: FILL, DRAWTEXT, RECT_WRITE by DMA; the aperture reads 02 03 01\r\n"
                                            "the video card's vertical blank IRQ took entry 09\r\n"
                                            "usb B2 in module 0B: DEVICES 07, PADS 01, pad 0 0811, ISR 18\r\n"
                                            "console E2 in module 0E: SWR 5A0F12\r\n"
                                            "sound A3 in module 0A: DP class 02, device 00A3\r\n"
                                            "sound: BOOT_LOAD 00, flash page 9 by DMA 00, BOOTSOUND 00\r\n"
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
    // M3's copy left its pattern in the RAM under $F00000, which only the /TOPRAM flag reaches (test API 0.4.0).
    const auto hidden = rig.read_physical(0xF00000, 256, true);
    bool pattern = true;
    for (unsigned i = 0; i < 256; ++i)
        pattern = pattern && hidden[i] == static_cast<uint8_t>(i ^ 0x5A);
    CHECK(pattern);
    // Without it, M4: the video card's aperture, where the ROM's palette is (entry 1, white: $0FFF).
    CHECK_EQ(rig.peek_physical(0xF00002), 0xFF);
    CHECK_EQ(rig.peek_physical(0xF00003), 0x0F);
    CHECK_EQ(rig.peek_cpu(0xF00002), 0xFF);
    CHECK_EQ(rig.peek_cpu(0xF00003), 0x0F);
    // M4's screen (test API 0.5.0): the text layer's top row is the banner, over the surface the ROM drew; M5's
    // lines in rows 2 and 3.
    const std::string text = rig.screen_text();
    CHECK_EQ(text.substr(0, text.find('\n')), std::string("OO-2 proof ROM (ooe-6502, M5)"));
    CHECK_EQ(std::count(text.begin(), text.end(), '\n'), 30);
    CHECK(text.find("\n\nusb B2 in module 0B: DEVICES 07, PADS 01, pad 0 0811, ISR 18\n"
                    "console E2 in module 0E: SWR 5A0F12\n") != std::string::npos);
    REQUIRE(rig.wait_frame(ms(100))); // a whole frame drawn since the registers were set
    const auto *video = rig.session().dp_video();
    REQUIRE(video != nullptr);
    CHECK_EQ(video->peek(DpVideo::STATUS) & DpVideo::ST_SURFBAD, 0); // every handle it shows is fit
    const uint32_t *frame = rig.session().video_frame();
    REQUIRE(frame != nullptr);
    auto pixel = [&](unsigned x, unsigned y) { return frame[y * DpVideo::WIDTH + x]; };
    CHECK_EQ(pixel(0, 0), raster::rgba(0x000));   // the palette's black, under the text
    CHECK_EQ(pixel(0, 32), raster::rgba(0x00A));  // the band, colour 2
    CHECK_EQ(pixel(608, 40), raster::rgba(0xF00)); // the image's corner, colour 3
    CHECK_EQ(pixel(10, 41), raster::rgba(0xFFF));  // DRAWTEXT's 'O', white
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
    CHECK(rig.wait_for("ready\r\n", ms(600))); // M3's lines too: about 300 ms of COM1 at 19,200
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
    CHECK_EQ(b.bus().peek_long(0xFE0005), '3'); // page 3: M3's line for DMA ("page 3 by DMA")
    CHECK_EQ(b.flash_at(4, 0), 0xFF);           // page 4 on: erased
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
    DpVideo *video = b.m->find<DpVideo>();
    REQUIRE(video != nullptr);
    video->memory()[0x10] = 0x6B;                        // M4: the aperture, the video card's run of card memory
    CHECK_EQ(b.read_cycles(0xF00010, &v), 2u);           // a read: its one wait state
    CHECK_EQ(v, 0x6B);
    CHECK_EQ(b.write_cycles(0xF00011, 0x3C), 1u);        // a write: none
    CHECK_EQ(video->memory()[0x11], 0x3C);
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

TEST(the_bridges_registers_in_m2)
{
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    b.read_cycles(NB + Oo2Bridge::STATUS, &v);
    CHECK_EQ(v, 0x52); // revision 5, POWERON
    b.bus().reset();   // the reset button: not the power-on one
    b.read_cycles(NB + Oo2Bridge::STATUS, &v);
    CHECK_EQ(v, 0x50);
    // MODE keeps only APPLE (test_oo2_apple's, Apple IIe mode); SNES's bit and the rest read 0 and keep nothing.
    b.write_cycles(NB + Oo2Bridge::MODE, 0xFE);
    b.read_cycles(NB + Oo2Bridge::MODE, &v);
    CHECK_EQ(v, 0x00);
    // M2's registers answer at reset: IVBASE $FF80, IRQWHO "none", IRQL/H all high, the bridge's ID.
    b.read_cycles(NB + Oo2Bridge::IVBASEL, &v);
    CHECK_EQ(v, 0x80);
    b.read_cycles(NB + Oo2Bridge::IVBASEH, &v);
    CHECK_EQ(v, 0xFF);
    b.read_cycles(NB + Oo2Bridge::IRQWHO, &v);
    CHECK_EQ(v, 0x8F);
    b.read_cycles(NB + Oo2Bridge::IRQL, &v);
    CHECK_EQ(v, 0xFF);
    b.read_cycles(NB + Oo2Bridge::IRQH, &v);
    CHECK_EQ(v, 0xFF);
    // The free offsets still read $FF ($03 among them: EMUCTL's until oo-2 removed it), and so does the block past
    // its 128 bytes.
    for (const uint32_t off : {0x03u, 0x40u, 0x4Fu, 0x7Eu, 0x80u, 0xFFFu})
    {
        b.read_cycles(NB + off, &v);
        CHECK_EQ(v, 0xFF);
    }
}

namespace
{
    constexpr uint32_t COM1 = 0xF86000;

    /// COM1's transmitter-empty interrupt on: OUT2 and IER's THRE (THR is empty, so it pulls D6 at once).
    void serial_irq_on(Board &b)
    {
        b.write_cycles(COM1 + UartChannel::MCR, UartChannel::MCR_OUT2);
        b.write_cycles(COM1 + UartChannel::IER, 0x02);
    }

    /// Native mode's IRQ vector pull at $00FFEE-$00FFEF: the bridge's answer and the cycles each byte took.
    uint16_t pull_irq_vector(Board &b, uint64_t &low_cycles, uint64_t &high_cycles, uint8_t pins = BusCycle::STATUS_VDA)
    {
        b.bus().vector_pull(true);
        uint64_t t0 = b.bus().now();
        const uint8_t lo = b.bus().read_cycle(0x00FFEE, pins);
        low_cycles = b.bus().now() - t0;
        t0 = b.bus().now();
        const uint8_t hi = b.bus().read_cycle(0x00FFEF, pins);
        high_cycles = b.bus().now() - t0;
        b.bus().vector_pull(false);
        return static_cast<uint16_t>(hi << 8 | lo);
    }
} // namespace

TEST(the_poll_and_irqwho_see_the_serial_card)
{
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    serial_irq_on(b);
    b.read_cycles(NB + Oo2Bridge::IRQL, &v);
    CHECK_EQ(v, 0xBF); // D6 low: the serial card
    b.read_cycles(NB + Oo2Bridge::IRQH, &v);
    CHECK_EQ(v, 0xFF);
    b.read_cycles(NB + Oo2Bridge::IRQWHO, &v);
    CHECK_EQ(v, 0x06);
    // The bridge's own tick (ID D) too: the lower ID comes first.
    b.write_cycles(NB + Oo2Bridge::TBCTL, 0xE0); // MSF and OVR cleared, MSIE on
    for (int i = 0; i < 24000 && (b.reg(NB + Oo2Bridge::IRQH) & 0x20); ++i) // its millisecond (10,230 cycles)
        b.read_cycles(0x012000);
    b.read_cycles(NB + Oo2Bridge::IRQH, &v);
    CHECK_EQ(v, 0xDF); // D13 low
    b.read_cycles(NB + Oo2Bridge::IRQWHO, &v);
    CHECK_EQ(v, 0x06);
    b.write_cycles(COM1 + UartChannel::IER, 0x00);
    b.read_cycles(NB + Oo2Bridge::IRQWHO, &v);
    CHECK_EQ(v, 0x0D);
    b.write_cycles(NB + Oo2Bridge::TBCTL, 0xC0); // acknowledged, MSIE off
    b.read_cycles(NB + Oo2Bridge::IRQWHO, &v);
    CHECK_EQ(v, 0x8F);
}

TEST(ivbase_and_the_driven_irq_vector)
{
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    // IVBASE keeps bits 15-6: a 64-byte table.
    b.write_cycles(NB + Oo2Bridge::IVBASEL, 0xFF);
    b.read_cycles(NB + Oo2Bridge::IVBASEL, &v);
    CHECK_EQ(v, 0xC0);
    b.write_cycles(NB + Oo2Bridge::IVBASEL, 0x40);
    b.write_cycles(NB + Oo2Bridge::IVBASEH, 0xF8);
    uint64_t lo = 0, hi = 0;
    // No card: the spurious entry, 15.
    CHECK_EQ(pull_irq_vector(b, lo, hi), 0xF840 + 4 * 15);
    // The serial card: entry 6. The poll's byte takes the bridge's wait state, the second none.
    serial_irq_on(b);
    CHECK_EQ(pull_irq_vector(b, lo, hi), 0xF840 + 4 * 6);
    CHECK_EQ(lo, 2u);
    CHECK_EQ(hi, 1u);
    // Emulation mode's $FFEE-$FFEF (and its $FFFE) are memory's, as stored: no poll.
    b.write_cycles(NB + Oo2Bridge::BOOTCTL, 0);
    b.bus().write_cycle(0x00FFEE, 0x34, BusCycle::STATUS_VDA);
    b.bus().write_cycle(0x00FFEF, 0x12, BusCycle::STATUS_VDA);
    CHECK_EQ(pull_irq_vector(b, lo, hi, BusCycle::STATUS_VDA | BusCycle::STATUS_E), 0x1234);
    // An ordinary read of $00FFEE in native mode is memory's too.
    b.read_cycles(0x00FFEE, &v);
    CHECK_EQ(v, 0x34);
    // A reset puts IVBASE back.
    b.bus().reset();
    b.read_cycles(NB + Oo2Bridge::IVBASEL, &v);
    CHECK_EQ(v, 0x80);
}

TEST(the_timebase_counts_at_10_23_mhz)
{
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    b.read_cycles(NB + Oo2Bridge::MS0, &v);
    const uint8_t t0 = v;
    // 20 ms of cycles: 204,600 at 10.23 MHz (bank 1's RAM: one cycle each, no shadow).
    for (int i = 0; i < 204600; ++i)
        CHECK_EQ(b.read_cycles(0x012000), 1u);
    b.read_cycles(NB + Oo2Bridge::MS0, &v);
    const unsigned counted = static_cast<uint8_t>(v - t0);
    CHECK(counted >= 19 && counted <= 21);
    // TBSUB, latched by that MS0 read, in 0-10,227.
    uint8_t l = 0, h = 0;
    b.read_cycles(NB + Oo2Bridge::TBSUBL, &l);
    b.read_cycles(NB + Oo2Bridge::TBSUBH, &h);
    CHECK((h << 8 | l) <= 10227);
}

TEST(the_rtc_and_the_random_source)
{
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    b.read_cycles(NB + Oo2Bridge::RTCCTL, &v);
    CHECK_EQ(v & 0x01, 0); // BUSY clear after reset's reads
    b.read_cycles(NB + Oo2Bridge::SEC, &v);
    CHECK(v < 0x60 && (v & 0x0F) < 10); // BCD
    b.read_cycles(NB + Oo2Bridge::SEC + 6, &v); // YEAR
    CHECK((v & 0x0F) < 10 && (v >> 4) < 10);
    b.read_cycles(NB + Oo2Bridge::RNGST, &v);
    CHECK(v & 0x80); // READY
    b.read_cycles(NB + Oo2Bridge::RNGCNT, &v);
    CHECK(v > 0 && v <= 32);
}

TEST(nb_03_is_free_and_emulation_mode_has_no_io_view_or_guard)
{
    // oo-2 removed EMUCTL (2026-12-04: the OO-2 runs no OO-1 software): $03 is a free offset, and emulation mode's
    // cycles in bank 0 go where native mode's do.
    Board b;
    REQUIRE(b.ok());
    uint8_t v = 0;
    constexpr uint8_t E = BusCycle::STATUS_VDA | BusCycle::STATUS_E;
    b.write_cycles(NB + Oo2Bridge::BOOTCTL, 0);
    b.write_cycles(NB + 0x03, 0xE0); // EMUCTL's old bits: dropped
    b.read_cycles(NB + 0x03, &v);
    CHECK_EQ(v, 0xFF);
    // No OO-1 I/O view: $00C307 is bank 0's RAM in emulation mode too, with no wait state.
    b.write_cycles(COM1_SCR, 0x5A);
    uint64_t t0 = b.bus().now();
    b.bus().write_cycle(0x00C307, 0x11, E);
    CHECK_EQ(b.bus().now() - t0, 1u);
    b.read_cycles(0x00C307, &v);
    CHECK_EQ(v, 0x11);
    b.read_cycles(COM1_SCR, &v);
    CHECK_EQ(v, 0x5A);
    // No guard: emulation mode's store to the system area lands and pulls no ABORTB.
    b.bus().write_cycle(0x00F900, 0x02, E);
    CHECK(!b.bus().take_abort());
    b.read_cycles(0x00F900, &v);
    CHECK_EQ(v, 0x02);
}

TEST(the_proof_roms_emulation_mode_store_lands)
{
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    CHECK(rig.wait_for("ready\r\n", ms(600)));
    const std::string out = rig.take_output();
    CHECK(out.find("emulation mode: the store at F900 kept; NB+03 reads FF") != std::string::npos);
    CHECK_EQ(rig.peek_cpu(0x00F900), 0xA5);
}

TEST(break_at_long_and_label_long)
{
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    // 24-bit labels from an ld65 -Ln file: emulation mode's store in bank 0's copy, and the ROM's reset in bank $FF.
    const uint32_t reset = 0xFF0000u | rig.regs816().pc;
    const auto path = std::filesystem::temp_directory_path() / ("oo2proof-" + std::to_string(::getpid()) + ".lbl");
    {
        std::ofstream f(path);
        char line[64];
        std::snprintf(line, sizeof line, "al %06X .reset\nal 00F805 .emu_store\n", reset);
        f << line;
    }
    REQUIRE(rig.add_labels(path.string()));
    std::filesystem::remove(path);
    CHECK_EQ(rig.label_long("reset").value_or(0), reset);
    CHECK_EQ(rig.label_long("emu_store").value_or(0), 0x00F805u);
    CHECK(!rig.label("reset")); // past $FFFF: no 16-bit label
    CHECK(!rig.label_long("no_such_label"));
    CHECK(!rig.break_at_long("no_such_label", ms(1)));
    // Emulation mode's store in bank 0's copy, reached by the CPU's run; one instruction on, it has landed.
    CHECK(rig.break_at_long("emu_store", ms(200)));
    CHECK(rig.regs816().e);
    CHECK_EQ(rig.regs816().pbr, 0x00);
    CHECK_EQ(rig.peek_cpu(0xF8D003), 0xFF); // EMUCTL's offset, free
    CHECK_EQ(rig.peek_cpu(0x00F900), 0x00);
    rig.session().run(1); // the store
    CHECK_EQ(rig.regs816().pc, 0xF808);
    CHECK_EQ(rig.peek_cpu(0x00F900), 0xA5);
    // A break where the CPU never goes runs out its limit.
    CHECK(!rig.break_at_long(0x123456, ms(1)));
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

TEST(dma_revision_4_at_the_oo2s_block)
{
    // ID $84 at $F8807F, an I/O cycle; ASPACE ($n3) and DSPACE ($nB) bits 1-0, 0 at /RESET.
    Board b;
    REQUIRE(b.ok());
    auto *dma = b.m->find<DmaController>();
    REQUIRE(dma != nullptr);
    CHECK_EQ(dma->revision(), 4u);
    uint8_t v = 0;
    CHECK_EQ(b.read_cycles(DMA + DmaController::ID_REG, &v), 2u);
    CHECK_EQ(v, 0x84);
    b.read_cycles(DMA + 0x53, &v); // channel 5's ASPACE, DSPACE
    CHECK_EQ(v, 0x00);
    b.write_cycles(DMA + 0x53, 0xFF);
    b.write_cycles(DMA + 0x5B, 0xFE);
    b.read_cycles(DMA + 0x53, &v);
    CHECK_EQ(v, 0x03); // bits 7-2 read 0
    b.read_cycles(DMA + 0x5B, &v);
    CHECK_EQ(v, 0x02);
    CHECK_EQ(dma->peek_channel(5, DmaController::ASPACE), 0x03);
    b.bus().reset();
    CHECK_EQ(dma->peek_channel(5, DmaController::ASPACE), 0x00);
    CHECK_EQ(dma->peek_channel(5, DmaController::DSPACE), 0x00);
    CHECK_EQ(dma->peek(DmaController::CONTROL), 0x70);
    // Its terminal count interrupts as ID 8 in the bridge's poll.
    b.write_physical_bytes(0x020000, {1, 2});
    b.dma_reg(DmaController::IEN, 0x08, 1);
    b.copy(0x020000, 0, 0x020100, 0, 2);
    b.read_cycles(NB + Oo2Bridge::IRQWHO, &v);
    CHECK_EQ(v, 0x08);
    // Revision 3 stays the OO-1's: no spaces, ID $83.
    DmaController rev3;
    CHECK_EQ(rev3.peek(DmaController::ID_REG), 0x83);
    rev3.write(0x03, 0x01);
    CHECK_EQ(rev3.peek(0x03), 0xFF);
    CHECK_EQ(rev3.peek(0x0B), 0xFF);
}

TEST(topram_reaches_the_ram_under_the_top_megabyte_by_dma_only)
{
    Board b;
    REQUIRE(b.ok());
    std::vector<uint8_t> pattern(16);
    for (unsigned i = 0; i < pattern.size(); ++i)
        pattern[i] = static_cast<uint8_t>(0xA0 + i);
    b.write_physical_bytes(0x020000, pattern);
    // To $F00000 with DSPACE's RAM bit: the RAM under the aperture. 16 bytes, memory to memory: the takeover and
    // 2 cycles a byte, no wait state; the CPU's read of RAM after it, 1.
    CHECK_EQ(b.copy(0x020000, 0, 0xF00000, DmaController::SPACE_RAM, 16), 1u + 1u + 32u);
    for (unsigned i = 0; i < pattern.size(); ++i)
        CHECK_EQ(b.bus().peek_physical(0xF00000 + i, true), pattern[i]);
    // The CPU never sees it: its read there is the aperture's (M4: the video card's memory), and so is a plain
    // physical peek.
    DpVideo *video = b.m->find<DpVideo>();
    REQUIRE(video != nullptr);
    video->memory()[0] = 0x6B;
    uint8_t v = 0;
    b.read_cycles(0xF00000, &v);
    CHECK_EQ(v, 0x6B);
    CHECK_EQ(b.bus().peek_long(0xF00000), 0x6B);
    CHECK_EQ(b.bus().peek_physical(0xF00000), 0x6B);
    // Back with ASPACE's RAM bit, WIDE: 2 cycles a word.
    CHECK_EQ(b.copy(0xF00000, DmaController::SPACE_RAM, 0x030000, 0, 16, true), 1u + 1u + 16u);
    for (unsigned i = 0; i < pattern.size(); ++i)
        CHECK_EQ(b.bus().peek_physical(0x030000 + i), pattern[i]);
    // Without the bit the top megabyte is the CPU card's view for a master: under the aperture the video card takes
    // the write (M4), under the I/O and the ROM nothing does, and the RAM there keeps its bytes.
    for (const uint32_t at : {0xF00000u, 0xF8D00Au, 0xFF8000u})
    {
        b.bus().write_physical(at, 0x11, true);
        b.copy(0x020000, 0, at, 0, 1);
        CHECK_EQ(b.bus().peek_physical(at, true), 0x11);
    }
    CHECK_EQ(b.bridge->page(0), 1u); // ROMPG0 untouched: a /MEM-low cycle never reaches a register
    CHECK_EQ(b.flash_at(0, 0x8000), b.bus().peek_long(0xFF8000));
    // Below $F00000 the RAM bit changes nothing: RAM as ever.
    b.copy(0x020000, 0, 0x040000, DmaController::SPACE_RAM, 4);
    CHECK_EQ(b.bus().peek_physical(0x040003), pattern[3]);
    CHECK_EQ(b.bus().peek_physical(0x040003, true), pattern[3]);
}

TEST(the_flash_by_dma_with_one_wait_state)
{
    Board b;
    REQUIRE(b.ok());
    // ASPACE's FLASH: ADDR a 21-bit offset, page 3 at $030000. A read takes one wait state: 3 cycles a byte.
    CHECK_EQ(b.copy(0x030000, DmaController::SPACE_FLASH, 0x050000, 0, 16), 1u + 1u + 48u);
    for (uint32_t i = 0; i < 16; ++i)
        CHECK_EQ(b.bus().peek_physical(0x050000 + i), b.flash_at(3, i));
    CHECK_EQ(b.bus().peek_physical(0x050005), '3'); // "page 3 by DMA"
    // WIDE: 3 cycles a word, the flash 16 bits wide.
    CHECK_EQ(b.copy(0x030000, DmaController::SPACE_FLASH, 0x060000, 0, 16, true), 1u + 1u + 24u);
    CHECK_EQ(b.bus().peek_physical(0x06000F), b.flash_at(3, 15));
    // Any page, without a slot: page 0's last byte, then ADDR wraps within 21 bits, the bits above kept.
    auto *dma = b.m->find<DmaController>();
    b.copy(0xFFFFFF, DmaController::SPACE_FLASH, 0x070000, 0, 2); // offset $1FFFFF, then 0 with $E00000 kept
    CHECK_EQ(b.bus().peek_physical(0x070000), b.flash_at(31, 0xFFFF));
    CHECK_EQ(b.bus().peek_physical(0x070001), b.flash_at(0, 0x0000));
    CHECK_EQ(dma->peek_channel(3, DmaController::ADDR + 2), 0xE0);
    CHECK_EQ(dma->peek_channel(3, DmaController::ADDR), 0x01);
    // Space 0's ROM region: the slots and the fixed page as the CPU sees them, one wait state too.
    CHECK_EQ(b.copy(0xFD0000, 0, 0x070100, 0, 6), 1u + 1u + 18u);
    CHECK_EQ(b.bus().peek_physical(0x070105), '2'); // slot 1: page 2 at reset
    // ASPACE with both bits is reserved and acts as 0; DSPACE's FLASH too: DMA never writes the flash.
    b.write_physical_bytes(0x030000, {0x77});
    b.copy(0x030000, 0x03, 0x070200, DmaController::SPACE_FLASH, 1);
    CHECK_EQ(b.bus().peek_physical(0x070200), 0x77);
    // A card's write to the flash's space is lost: a block from no card (a floating bus) leaves page 3 as it was.
    b.channel(4, 0x030000, DmaController::SPACE_FLASH, 0, 0, 4, DmaController::BLOCK | DmaController::TO_MEMORY,
              DmaController::CARD_NONE);
    b.dma_reg(4 * DmaController::BLOCK_SIZE + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ, 1);
    b.read_cycles(0x000100);
    CHECK_EQ(dma->peek_channel(4, DmaController::COUNT), 0x00);
    CHECK_EQ(b.flash_at(3, 0), 'p');
}

TEST(a_fly_by_from_the_flash_to_the_serial_card)
{
    // The splash's image and the IIe images go to a card this way: memory to card, the flash driving the data. Here
    // page 3's line to COM1's transmitter, on demand, two cycles a byte (the flash's wait state; the card none).
    Board b;
    REQUIRE(b.ok());
    auto *serial = b.m->find<SerialCard>();
    REQUIRE(serial != nullptr);
    std::string sent;
    serial->chip().com(0).on_transmit([&](uint8_t c) { sent += static_cast<char>(c); });
    for (const auto &[reg, v] : std::vector<std::pair<uint32_t, uint8_t>>{
             {3, 0x80}, {0, 6}, {1, 0}, {3, 0x03}, {2, 0x09}, {4, 0x0B}}) // 19,200 8-N-1, FIFOs and DMA mode 1
        b.write_cycles(0xF86000 + reg, v);
    b.write_cycles(0xF86020, 2); // DMASEL1: COM1's transmitter
    const std::string line = "page 3 by DMA";
    b.channel(4, 0x030000, DmaController::SPACE_FLASH, 0, 0, static_cast<uint16_t>(line.size()),
              DmaController::DEMAND | DmaController::TO_CARD, 0x06);
    b.dma_reg(4 * DmaController::BLOCK_SIZE + DmaController::CTRL, DmaController::ENABLE, 1);
    // One take: the takeover, the poll, and 13 transfers of 2 cycles while the FIFO has room.
    CHECK_EQ(b.run_until_tc(0x10), 2u + 2u * line.size());
    // The line's time on the wire: until the transmitter is empty (LSR's TEMT).
    CHECK(b.idle_until([&] { return (b.reg(0xF86000 + UartChannel::LSR) & UartChannel::LSR_TEMT) != 0; }, 400'000));
    CHECK_EQ(sent, line);
}

TEST(the_test_apis_waits_on_a_protocol_card_keep_the_events_they_pass)
{
    // Test API 0.15.0: dp_ready() runs to the card's READY; dp_reply() to the REPLY of its tag, the events before it
    // kept for dp_events(), in order; neither waits on a time. The ROM done first, so its own commands are answered.
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    REQUIRE(rig.dp_ready(0x9, ms(250)));
    CHECK(rig.dp_card(0x9)->ready());
    REQUIRE(rig.wait_for("ready\r\n", ms(600)));
    rig.dp_events(0x9);
    REQUIRE(rig.dp_command(0x9, dp::IDENTIFY, 0x51, {}));
    REQUIRE(rig.dp_command(0x9, dp::IDENTIFY, 0x52, {}));
    const auto second = rig.dp_reply(0x9, 0x52, ms(100));
    REQUIRE(second.has_value());
    CHECK_EQ(second->tag, 0x52);
    const auto kept = rig.dp_events(0x9); // the first REPLY, read on the way and kept
    REQUIRE(kept.size() >= 1u);
    CHECK_EQ(kept[0].kind, dp::EV_REPLY);
    CHECK_EQ(kept[0].tag, 0x51);
    CHECK(!rig.dp_reply(0x9, 0x53, ms(5)).has_value()); // never sent: none, and why
    CHECK(!rig.error().empty());
    CHECK(!rig.dp_ready(0x0, ms(1))); // no card in module 0
    CHECK(!rig.error().empty());
}

TEST(the_sound_cards_beep_reaches_the_sessions_audio)
{
    // The OO-2's audio path: the session's sound engine is the sound card's, and its output the session's stream.
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    REQUIRE(rig.session().sound_engine() != nullptr);
    auto *snd = rig.session().machine().find<DpSound>();
    REQUIRE(snd != nullptr);
    CHECK(rig.session().sound_engine() == &snd->engine());
    CHECK(rig.wait_for("ready\r\n", ms(600))); // the ROM done: its boot sound playing
    rig.session().set_audio_rate(48'000);
    REQUIRE(rig.dp_command(0xA, dp::STOP, 0x41, {})); // stopped, as Break stops it
    REQUIRE(rig.dp_reply(0xA, 0x41, ms(100)));
    std::vector<float> out(2 * 48'000);
    rig.session().take_audio(out.data(), 48'000);
    const auto loudest = [&](size_t n) {
        float m = 0;
        for (size_t i = 0; i < 2 * n; ++i)
            m = std::max(m, std::abs(out[i]));
        return m;
    };
    rig.session().machine().bus().sync();
    CHECK(!snd->firmware().sounding()); // nothing playing on the card,
    rig.run_for(ms(50));                // and none heard: 50 ms of its output (the span heard is the subject)
    CHECK(loudest(rig.session().take_audio(out.data(), 48'000)) < 0.01f); // quiet
    REQUIRE(rig.dp_command(0xA, SoundFw::DP_BEEP, 0x42, {0xE8, 0x03, 100, 0, 0})); // 1 kHz, 100 ms
    rig.run_for(ms(50));
    const size_t n = rig.session().take_audio(out.data(), 48'000);
    CHECK(n >= 2000);
    CHECK(loudest(n) > 0.05f);
}

TEST(the_proof_rom_loads_the_boot_sound_from_flash_by_dma)
{
    // 26b, the OO-2's ROM's path (oo-2's hw/design.md, "The splash's sound"): BOOT_LOAD, the object by DMA channel 2
    // straight from flash pages 9-10 (two runs), XFERDONE, BOOTSOUND with the handle; the card plays it.
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    CHECK(rig.wait_for("ready\r\n", ms(600)));
    rig.session().set_audio_rate(48'000);
    CHECK(rig.take_output().find("sound: BOOT_LOAD 00, flash page 9 by DMA 00, BOOTSOUND 00\r\n") != std::string::npos);
    auto *snd = rig.session().machine().find<DpSound>();
    REQUIRE(snd != nullptr);
    CHECK_EQ(snd->firmware().dp_kind(1), SoundFw::K_BOOT);
    const auto *flash = rig.session().machine().find_as<Flash>("flash");
    REQUIRE(flash != nullptr);
    std::vector<uint8_t> page9;
    for (uint32_t i = 0; i < 64; ++i)
        page9.push_back(flash->Rom::peek(0x090000 + i));
    CHECK(snd->handle_read(1, 0, 64) == page9); // the object as the flash holds it
    std::vector<uint8_t> flash_last;
    for (uint32_t i = 0; i < 64; ++i)
        flash_last.push_back(flash->Rom::peek(0x090000 + 82'426 - 64 + i));
    CHECK(snd->handle_read(1, 82'426 - 64, 64) == flash_last); // and its end, the second run's
    CHECK(snd->firmware().boot_sound_playing());
    std::vector<float> out(2 * 48'000);
    rig.run_for(ms(200));
    const size_t n = rig.session().take_audio(out.data(), 48'000);
    CHECK(n >= 9000);
    float m = 0;
    for (size_t i = 0; i < 2 * n; ++i)
        m = std::max(m, std::abs(out[i]));
    CHECK(m > 0.05f); // heard
}

TEST(the_sound_card_takes_its_loads_by_dma_channel_2)
{
    // The OO-2's sound card (module $A, ID $A3) on the protocol: a plain handle's bytes by MEM_WRITE and a sample's
    // by SAMPLE_LOAD, each from RAM by channel 2 on demand, memory to card.
    Board b;
    REQUIRE(b.ok());
    auto *snd = b.m->find<DpSound>();
    REQUIRE(snd != nullptr);
    b.idle_until([&] { return snd->ready(); }, 600'000); // READY
    REQUIRE(snd->ready());
    std::vector<uint8_t> bytes(64);
    for (size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<uint8_t>(0x80 + 3 * i);
    b.write_physical_bytes(0x050000, bytes);
    snd->write(dp::CTRL, dp::CTRL_DRQ);
    const auto le = [](uint32_t v, unsigned n) {
        std::vector<uint8_t> out;
        for (unsigned i = 0; i < n; ++i)
            out.push_back(static_cast<uint8_t>(v >> (8 * i)));
        return out;
    };
    const auto args = [](std::initializer_list<std::vector<uint8_t>> parts) {
        std::vector<uint8_t> out;
        for (const auto &p : parts)
            out.insert(out.end(), p.begin(), p.end());
        return out;
    };
    const auto by_dma = [&](uint8_t op, const std::vector<uint8_t> &a, uint8_t tag) {
        REQUIRE(snd->host_command(op, tag, a));
        auto ev = snd->host_events();
        REQUIRE(ev.size() == 1u);
        CHECK_EQ(ev[0].status, 0);
        b.channel(2, 0x050000, 0, 0, 0, 64, DmaController::DEMAND | DmaController::TO_CARD, 0x0A);
        b.dma_reg(2 * DmaController::BLOCK_SIZE + DmaController::CTRL, DmaController::ENABLE, 1);
        b.run_until_tc(0x04);
        b.idle_until([&] { return (snd->peek(dp::STATUS) & dp::ST_EVT) != 0; }, 100'000); // XFERDONE, not yet read
        ev = snd->host_events();
        REQUIRE(ev.size() == 1u);
        CHECK_EQ(ev[0].kind, dp::EV_XFERDONE);
        CHECK_EQ(ev[0].tag, tag);
        CHECK_EQ(ev[0].status, 0);
        CHECK_EQ(ev[0].data[0], 64);
    };
    REQUIRE(snd->host_command(dp::MEM_ALLOC, 1, args({le(1, 2), le(256, 4), {0}})));
    CHECK_EQ(snd->host_events().at(0).status, 0);
    by_dma(dp::MEM_WRITE, args({le(1, 2), le(0, 4), le(64, 4)}), 2);
    CHECK(snd->handle_read(1, 0, 64) == bytes);
    by_dma(SoundFw::DP_SAMPLE_LOAD, args({le(2, 2), le(64, 4), {0, 0}, le(8000, 2), le(0, 4), le(0, 4)}), 3);
    CHECK(snd->handle_read(2, 0, 64) == bytes);
    CHECK_EQ(snd->firmware().dp_kind(2), SoundFw::K_SAMPLE);
}

TEST(the_mirror_on_channel_7_through_the_oo2_bridge)
{
    // MIRCTL's mirror (revision 4's, carried): each tick asks channel 7 to write MS0-MS3, fly-by from the bridge;
    // here into the RAM under the top megabyte, ASPACE's RAM bit on a fly-by grant.
    Board b;
    REQUIRE(b.ok());
    b.channel(7, 0xF20000, DmaController::SPACE_RAM, 0, 0, 4, 0x42, 0x0D); // DMA_MIRROR, CARD $0D
    b.dma_reg(7 * DmaController::BLOCK_SIZE + DmaController::CTRL, DmaController::ENABLE, 1);
    b.write_cycles(NB + Oo2Bridge::MIRCTL, 0x80); // MIRE
    b.idle(3 * 10'228);                           // three ticks
    const uint32_t ms = b.bus().peek_physical(0xF20000, true) | b.bus().peek_physical(0xF20001, true) << 8 |
                        b.bus().peek_physical(0xF20002, true) << 16 | b.bus().peek_physical(0xF20003, true) << 24;
    CHECK(ms >= 2 && ms <= 3);
    CHECK(b.m->find<DmaController>()->peek(DmaController::STATUS) & 0x80);
}

TEST(the_sd_cards_word_port)
{
    // Revision 2 (ID $72): DATAW at $14-$15 is DATA's port at two addresses; IDENTIFY's flag bit 2.
    Board b;
    REQUIRE(b.ok());
    auto *sd = b.m->find<SdCard>();
    REQUIRE(sd != nullptr);
    CHECK_EQ(sd->revision(), 2u);
    sd->insert(std::make_shared<MemoryMedia>(proof_card(), "proof"), false);
    b.idle_until([&] { return (b.reg(SD + SdCard::STATUS) & (SdCard::READY | SdCard::BUSY)) == SdCard::READY; },
                 2'000'000); // started up: about 50 ms
    uint8_t v = 0;
    b.read_cycles(SD + SdCard::ID_REG, &v);
    CHECK_EQ(v, 0x72);
    b.read_cycles(SD + SdCard::STATUS, &v);
    CHECK(v & SdCard::READY);
    // IDENTIFY, its flags read through DATA.
    b.write_cycles(SD + SdCard::CMD, SdCard::IDENTIFY);
    b.idle_until([&] { return (b.reg(SD + SdCard::STATUS) & SdCard::DATA_READY) != 0; }, 100'000);
    std::vector<uint8_t> id;
    for (unsigned i = 0; i < 512; ++i)
        id.push_back(b.read_cycles(SD + SdCard::DATA, &v) ? v : 0);
    CHECK_EQ(id[5] & SdCard::ID_WORD, SdCard::ID_WORD);
    // Sector 1 through DATAW: $14, then $15, a byte each, in order.
    for (const auto &[reg, val] : std::vector<std::pair<uint32_t, uint8_t>>{
             {SdCard::LBA, 1}, {SdCard::LBA + 1, 0}, {SdCard::LBA + 2, 0}, {SdCard::LBA + 3, 0},
             {SdCard::COUNT, 1}, {SdCard::COUNT + 1, 0}, {SdCard::CMD, SdCard::READ}})
        b.write_cycles(SD + reg, val);
    b.idle_until([&] { return (b.reg(SD + SdCard::STATUS) & SdCard::DATA_READY) != 0; }, 100'000);
    CHECK_EQ(sd->peek(SdCard::DATAW), 's');
    CHECK_EQ(sd->peek(SdCard::DATAW + 1), 's'); // peeks take nothing
    std::string got;
    for (unsigned i = 0; i < 256; ++i)
    {
        b.read_cycles(SD + SdCard::DATAW, &v);
        got += static_cast<char>(v);
        b.read_cycles(SD + SdCard::DATAW + 1, &v);
        got += static_cast<char>(v);
    }
    CHECK_EQ(got.substr(0, SECTOR1.size()), SECTOR1);
    b.read_cycles(SD + SdCard::DATAW, &v); // DATA clear now: $FF
    CHECK_EQ(v, 0xFF);
    // Sector 2 by DMA, WIDE: a word a grant, one cycle each (no wait state on a fly-by), in one demand take.
    b.channel(0, 0x080000, 0, 0, 0, 512, DmaController::DEMAND | DmaController::TO_MEMORY,
              SdCard::MODULE | DmaController::WIDE);
    b.dma_reg(DmaController::CTRL, DmaController::ENABLE, 1);
    b.write_cycles(SD + SdCard::CTRL, SdCard::CTRL_DMA);
    b.write_cycles(SD + SdCard::COUNT, 1);
    b.write_cycles(SD + SdCard::CMD, SdCard::READ); // LBA moved on to 2
    CHECK_EQ(b.run_until_tc(0x01), 2u + 256u);
    std::string sector;
    for (uint32_t i = 0; i < SECTOR2.size(); ++i)
        sector += static_cast<char>(b.bus().peek_physical(0x080000 + i));
    CHECK_EQ(sector, SECTOR2);
    CHECK_EQ(b.bus().peek_physical(0x0801FF), proof_card()[1024 + 511]);
    // Revision 1 stays the OO-1's: ID $71, no DATAW, no flag, a WIDE grant a byte with D8-D15 floating.
    SdCard rev1;
    CHECK_EQ(rev1.peek(SdCard::ID_REG), 0x71);
    CHECK_EQ(rev1.peek(SdCard::DATAW), 0xFF);
    CHECK_EQ(rev1.dack_read_word(false), 0xFFFF);
}

TEST(the_proof_rom_with_no_sd_card)
{
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    CHECK(rig.wait_for("ready\r\n", ms(600)));
    const std::string out = rig.take_output();
    CHECK(out.find("sd 72: no card\r\nvideo 93 in module 09") != std::string::npos); // M4's lines after it
    CHECK(out.find("vertical blank IRQ took entry 09\r\nusb B2") != std::string::npos); // M5's lines after it
    CHECK(out.find("usb B2 in module 0B: DEVICES 03, PADS 00, pad 0 0000, ISR 00\r\n"
                   "console E2 in module 0E: SWR 000000\r\nsound A3 in module 0A: DP class 02, device 00A3\r\n"
                   "sound: BOOT_LOAD 00, flash page 9 by DMA 00, BOOTSOUND 00\r\nready\r\n") !=
          std::string::npos); // no pad, no switch
    CHECK(out.find("dma 84: 256 bytes to the RAM under F00000 and back") != std::string::npos);
}

TEST(the_machine_files_rev_words)
{
    const std::string bridge = "northbridge oo2\n";
    CHECK_EQ(build_error(bridge + "dma 8000-807F space=io rev=4\n"), "");
    CHECK_EQ(build_error(bridge + "sd 7000-707F space=io drq rev=2\n"), "");
    // The dual-816 card's pair (issue 112): bridge revision 6 with DMA revision 5, and neither without the other.
    const std::string rev6 = "northbridge oo2 rev=6\n";
    CHECK_EQ(build_error(rev6 + "dma 8000-807F space=io rev=5\n"), "");
    CHECK(build_error(bridge + "dma 8000-807F space=io rev=5\n").find("rev=5 is the dual-816 card's") !=
          std::string::npos);
    CHECK(build_error(rev6 + "dma 8000-807F space=io rev=4\n").find("wants 'dma ... rev=5'") != std::string::npos);
    CHECK(build_error(rev6).find("wants 'dma ... rev=5'") != std::string::npos);
    CHECK(build_error(bridge + "dma 8000-807F space=io rev=6\n").find("rev= wants 3 or 4 or 5") != std::string::npos);
    CHECK(build_error(bridge + "sd 7000-707F space=io rev=3\n").find("rev= wants 1 or 2") != std::string::npos);
    // Another line's rev= is still an unknown option (test_video_rev2's video and usb), saying who takes one.
    CHECK(build_error(bridge + "via6522 6040-604F space=io rev=2\n").find("unknown option 'rev' (only a dma line") !=
          std::string::npos);
    // Without rev=, the OO-1's revisions.
    std::string error;
    auto m = Machine::build("cpu w65c816s\nclock master hz=6300000000/22\nclock osc ticks=20\nclock cpu ticks=28\n"
                            "clock apple ticks=280 long=320/65\nnorthbridge oo2\ndma 8000-807F space=io\n"
                            "sd 7000-707F space=io\n",
                            "inline", {}, error);
    REQUIRE(m != nullptr);
    CHECK_EQ(m->find<DmaController>()->peek(DmaController::ID_REG), 0x83);
    CHECK_EQ(m->find<SdCard>()->peek(SdCard::ID_REG), 0x71);
}

TEST(the_console_examines_and_deposits_while_the_rom_runs)
{
    // M5's external grant on the running machine: the test API's dep() and exam() (0.6.0), as the Console card's
    // remote panel makes them. Running, each waits for the arbiter's grant and takes its cycles from the CPU; the
    // trace shows the grant, the take, the access and the idle cycle. The ROM's idle loop sees the deposited byte.
    Rig rig;
    REQUIRE(rig.load(MACHINE));
    CHECK(rig.wait_for("ready\r\n", ms(600)));
    rig.take_output();
    rig.session().set_trace(true, 64);
    const uint64_t c0 = rig.cycles();
    REQUIRE(rig.dep(0x002000, 0xA7)); // POKE, which the idle loop watches
    std::vector<Session::TraceRow> rows(64);
    rows.resize(rig.session().trace(rows.data(), rows.size()));
    size_t g = rows.size();
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].flags & Session::TRACE_GRANT)
            g = i;
    REQUIRE(g + 4 < rows.size());
    CHECK_EQ(rows[g].module, 0xE);                       // /DMA and /IACK low, PS0-PS3 $E
    CHECK_EQ(rows[g + 1].flags, Session::TRACE_MASTER | Session::TRACE_IDLE); // the take
    CHECK_EQ(rows[g + 1].cycle, rows[g].cycle + 1);
    CHECK_EQ(rows[g + 2].flags, Session::TRACE_MASTER | Session::TRACE_WRITE); // the DEP's cycle
    CHECK_EQ(rows[g + 2].physical, 0x002000u);
    CHECK_EQ(rows[g + 2].data, 0xA7);
    CHECK_EQ(rows[g + 3].flags, Session::TRACE_MASTER | Session::TRACE_IDLE); // the idle cycle, then the CPU's again
    CHECK_EQ(rows[g + 3].cycle, rows[g].cycle + 3);
    CHECK(rows[g + 4].cycle > rows[g + 3].cycle); // the held cycle: in time, after the grant's
    CHECK(rows[g + 4].flags & Session::TRACE_SYNC);
    CHECK(rig.cycles() > c0);
    CHECK(rig.wait_for("deposited A7\r\n", ms(10)));
    CHECK_EQ(rig.exam(0x002000).value_or(0xEE), 0x00); // the ROM cleared it

    // EXAM's reach: M3's pattern in the RAM under the top megabyte (/TOPRAM), the aperture without it (M4's palette),
    // the USB card's ID by an I/O cycle, and $FF from the bridge's registers and the flash, the CPU card's own.
    CHECK_EQ(rig.exam(0xF00001, true).value_or(0), 0x01 ^ 0x5A);
    CHECK_EQ(rig.exam(0xF00003).value_or(0), 0x0F);
    CHECK_EQ(rig.exam(0xF8B07F).value_or(0), 0xB2);
    CHECK_EQ(rig.exam(0xF8D07F).value_or(0), 0xFF);
    CHECK_EQ(rig.exam(0xFF0000).value_or(0), 0xFF);

    // Halted (the panel's HALT switch), time stands still: the grant's cycles in the trace at one cycle number.
    rig.session().set_panel(true, false);
    CHECK(rig.run(100).why == Session::Stop::Halted);
    const uint64_t c1 = rig.cycles();
    rig.session().set_trace(true, 64);
    REQUIRE(rig.dep(0x002001, 0x3C));
    CHECK_EQ(rig.exam(0x002001).value_or(0), 0x3C);
    CHECK_EQ(rig.cycles(), c1);
    rows.assign(64, {});
    rows.resize(rig.session().trace(rows.data(), rows.size()));
    REQUIRE(rows.size() == 8u); // two grants of four cycles, and nothing of the CPU's
    for (const Session::TraceRow &r : rows)
        CHECK_EQ(r.cycle, rows[0].cycle);
    CHECK(rows[0].flags & Session::TRACE_GRANT);
    CHECK(rows[4].flags & Session::TRACE_GRANT);
    rig.session().set_panel(false, false);
    rig.session().press(ConsoleCard::CONT);
    CHECK(rig.run(1000).why == Session::Stop::Budget);
}

int main()
{
    return run_all();
}
