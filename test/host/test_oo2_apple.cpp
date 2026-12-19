/**
 * @file test_oo2_apple.cpp
 * @brief The OO-2's Apple IIe mode (stage A1, the emulator's side): the north bridge's IIe map and clock, the Disk
 *        II in slot 6, the $C000 page's lines, $C019, and the DMA controller and the protocol cards quiet.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md, "Apple IIe Mode" and the north bridge's "Apple II mode", checked on the proof machine's bus by
 * hand, with no CPU and no fixtures. The IIe itself, booted by the ROM's launcher from the owner's ROMs (Applesoft,
 * the keyboard, the speaker, the character set on the video card, Ctrl-Reset, START and DOS 3.3 from slot 6), is
 * test_oo2_kit_13's, on the latest kit (BIOS 0.5's, stage A2): it replaced the stand-in launcher this suite carried
 * until the ROM had one.
 */

#include "harness.h"
#include "test_support.h"

#include "disk2_card.h"
#include "dma_controller.h"
#include "dp_video.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "usb_card.h"

#include <cstdio>
#include <memory>
#include <string>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    const std::string MACHINE = EMU_OO2_PROOF;
    constexpr uint64_t FRAME = 17'030; // an Apple frame of cycles

    constexpr uint32_t NB = 0xF8D000, DMA = 0xF88000, DISK2 = 0xF8C000;

    /// The proof machine, built and reset, with no CPU: the bus driven by hand, the pins emulation mode's.
    struct Board
    {
        std::unique_ptr<Machine> m;
        Oo2Bridge *bridge{nullptr};

        Board()
        {
            std::string error;
            m = Machine::load(MACHINE, {}, error);
            if (!m)
                std::printf("  %s\n", error.c_str());
            else
            {
                bridge = m->find<Oo2Bridge>();
                m->bus().reset();
            }
        }
        bool ok() const { return m && bridge; }
        Decoder &bus() { return m->bus(); }
        uint8_t read(uint32_t addr) { return bus().read_cycle(addr, BusCycle::STATUS_VDA | BusCycle::STATUS_E); }
        void write(uint32_t addr, uint8_t data)
        {
            bus().write_cycle(addr, data, BusCycle::STATUS_VDA | BusCycle::STATUS_E);
        }
        /// MODE's APPLE written, and the pulse it asks for made, as the run loop makes it.
        bool enter()
        {
            write(NB + Oo2Bridge::MODE, Oo2Bridge::MODE_APPLE);
            if (!bus().take_reset())
                return false;
            bus().pulse_reset();
            return true;
        }
    };
} // namespace

// ---- the bridge on the bus, no CPU, no fixtures ----------------------------------------------------------------

TEST(mode_apple_switches_the_map_and_the_clock_and_asks_for_a_reset)
{
    Board b;
    REQUIRE(b.ok());
    CHECK_EQ(b.read(NB + Oo2Bridge::MODE), 0x00);
    CHECK_EQ(b.bus().clock_hz(), 0u);
    b.write(NB + Oo2Bridge::MODE, 0x04); // SNES's bit, reserved: ignored, no pulse
    CHECK(!b.bus().take_reset());
    CHECK_EQ(b.bridge->peek(Oo2Bridge::MODE), 0x00);
    REQUIRE(b.enter());
    CHECK(b.bridge->apple());
    CHECK_EQ(b.bridge->peek(Oo2Bridge::MODE), Oo2Bridge::MODE_APPLE);
    CHECK(!b.bridge->shadow()); // the pulse that enters leaves the boot shadow off
    // The `apple` domain: 64 cycles of 280 ticks and one of 320, the CPU's clock until a hard reset.
    CHECK_EQ(b.bus().clock_hz(), b.bridge->clock_hz());
    CHECK_EQ(b.m->cpu_hz(), static_cast<uint32_t>(b.m->clock("apple")->hz().floor()));
    CHECK_EQ(b.bus().timeline().domain().ticks_per_cycle(), b.m->clock("apple")->ticks_per_cycle());
    b.bus().pulse_reset(); // Ctrl-Reset: APPLE survives
    CHECK(b.bridge->apple());
    b.bus().reset(); // a hard reset: native again, the shadow back on
    CHECK(!b.bridge->apple());
    CHECK(b.bridge->shadow());
    CHECK_EQ(b.bus().clock_hz(), 0u);
    CHECK_EQ(b.m->cpu_hz(), b.m->own_cpu_hz());
}

TEST(the_iie_map_ignores_the_bank_byte_and_takes_the_bank_from_the_switches)
{
    Board b;
    REQUIRE(b.ok());
    REQUIRE(b.enter());
    b.write(0x123456, 0xA1); // the CPU's bank byte ignored: main memory
    CHECK_EQ(b.bus().peek_physical(0x003456), 0xA1);
    CHECK_EQ(b.bus().peek_physical(0x123456), 0x00);
    b.write(0xC005, 0); // RAMWRT on: writes to auxiliary memory, bank $01
    b.write(0x3456, 0xB2);
    CHECK_EQ(b.bus().peek_physical(0x013456), 0xB2);
    CHECK_EQ(b.read(0x3456), 0xA1); // reads still main (RAMRD off)
    b.write(0xC004, 0);
    b.write(0xC009, 0); // ALTZP: zero page and the stack in bank $01
    b.write(0x0080, 0xC3);
    CHECK_EQ(b.bus().peek_physical(0x010080), 0xC3);
    b.write(0xC008, 0);
    // /RESET leaves the language card reading the ROM image (bank $0E) and writing its RAM, bank $02.
    b.bus().write_physical(0x0EF000, 0x5A);
    CHECK_EQ(b.read(0xF000), 0x5A);
    b.write(0xF000, 0x66);
    CHECK_EQ(b.bus().peek_physical(0x0EF000), 0x5A); // the image is never written
    CHECK_EQ(b.bus().peek_physical(0x02F000), 0x66);
    b.read(0xC08B); // two reads of $C08B: read and write RAM, bank 1: $D000 at bank $04
    b.read(0xC08B);
    b.write(0xD000, 0x77);
    CHECK_EQ(b.bus().peek_physical(0x04D000), 0x77);
    CHECK_EQ(b.read(0xD000), 0x77);
    // Nothing of the top megabyte: an address there is the IIe's own.
    CHECK(b.read(0xF8D07F) != Oo2Bridge::ID_V5);
    CHECK_EQ(b.bus().wait_states(), 0u); // no wait state in the mode
}

TEST(the_c000_page_answers_by_the_cards_and_carries_their_ids)
{
    Board b;
    REQUIRE(b.ok());
    CHECK_EQ(b.read(DISK2 + 0x7F), Disk2Card::ID); // native mode: the Disk II's block, ID $C1
    REQUIRE(b.enter());
    const Decoder &bus = b.bus();
    CHECK_EQ(bus.physical_long(0x00C000), 0x00C000u);
    CHECK_EQ(bus.module_at_long(0x00C000), Oo2Bridge::USB_MODULE); // the keyboard
    CHECK_EQ(bus.module_at_long(0x00C030), Oo2Bridge::USB_MODULE); // the speaker
    CHECK_EQ(bus.module_at_long(0x00C054), Oo2Bridge::MODULE);     // the display switches: the bridge
    CHECK_EQ(bus.module_at_long(0x00C08B), Oo2Bridge::MODULE);     // the language card
    CHECK_EQ(bus.module_at_long(0x00C0EC), Oo2Bridge::DISK2_MODULE);
    CHECK_EQ(bus.module_at_long(0x00C0A0), Oo2Bridge::NO_CARD); // an empty slot
    CHECK_EQ(bus.physical_long(0x00C300), 0x0EC300u);           // $C3xx, the 80-column firmware: bank $0E
    CHECK_EQ(bus.module_at_long(0x00C100), Oo2Bridge::NO_CARD);   // slot 1, empty
    b.write(0xC006, 0);                                           // SLOTCXROM: the slots' own
    CHECK_EQ(bus.module_at_long(0x00C600), Oo2Bridge::DISK2_MODULE);
    b.write(0xC000, 0); // a write to $C00x is the bridge's
    CHECK_EQ(bus.last_access().module, Oo2Bridge::MODULE);
    // The speaker, through the bridge to the USB card.
    UsbCard *usb = b.m->find<UsbCard>();
    REQUIRE(usb);
    const uint64_t clicks = usb->speaker_toggles();
    b.read(0xC030);
    CHECK_EQ(usb->speaker_toggles(), clicks + 1);
    // The Disk II's switches in slot 6: the motor on.
    Disk2Card *disk = b.m->find<Disk2Card>();
    REQUIRE(disk);
    b.read(0xC0E9);
    CHECK(disk->status().motor);
    CHECK_EQ(disk->clock(), Disk2Card::Clock::Native); // its own `disk2` domain in either mode
}

TEST(c019_counts_the_vertical_blank_in_the_modes_cycles)
{
    Board b;
    REQUIRE(b.ok());
    REQUIRE(b.enter());
    unsigned blank = 0, samples = 0;
    for (uint64_t i = 0; i < FRAME; i += 13) // a frame of the mode's cycles, every 13th
    {
        blank += !(b.read(0xC019) & 0x80);
        ++samples;
        for (int k = 0; k < 12; ++k)
            b.bus().idle();
    }
    const double share = static_cast<double>(blank) / samples;
    CHECK(share > 0.25 && share < 0.29); // 70 lines of 262
}

TEST(entering_quiets_the_dma_controller_and_the_protocol_cards)
{
    Board b;
    REQUIRE(b.ok());
    b.write(DMA + DmaController::CONTROL, DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE);
    REQUIRE(b.enter());
    DmaController *dma = b.m->find<DmaController>();
    REQUIRE(dma);
    CHECK_EQ(dma->peek(DmaController::CONTROL) & DmaController::MASTER_ENABLE, 0); // held idle
    DpVideo *video = b.m->find<DpVideo>();
    REQUIRE(video);
    CHECK(video->apple_mode()); // AMODE: the card draws the IIe's display
    CHECK_EQ(video->peek(dp::CTRL), 0x00);
}

int main()
{
    return run_all();
}
