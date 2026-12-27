/**
 * @file test_dma.cpp
 * @brief The DMA controller, revision 3 (hw/design.md, "The DMA controller, revision 3"), and cycle stealing.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The controller takes the bus before a CPU cycle, so these mostly watch
 * the decoder: each CPU access reports the cycles it was held for
 * (wait_states()), which is exactly the DMA's cycles: one to take the bus,
 * one to poll the cards when /DREQ is low and a channel serving a card is
 * armed, then one per fly-by transfer or two per memory-to-memory transfer,
 * a transfer being a byte, or a word with WIDE. Test
 * cards, wired to /DREQ and answering by their module IDs, stand in for the
 * modelled ones. The last cases run real 6502 code on the backplane machine, and then revision 5's, the dual-816
 * card's, whose transfers run alongside a 65816 (oo-2's hw/design.md, "Revision 5: alongside the CPUs").
 */

#include "harness.h"

#include "bus_cycle.h"
#include "cpu6502.h"
#include "cpu65816.h"
#include "decoder.h"
#include "dma_controller.h"
#include "machine.h"
#include "memory_devices.h"

#include <deque>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint16_t DMA = 0xC400;
    constexpr uint16_t CONTROL = DMA + DmaController::CONTROL;
    constexpr uint16_t STATUS = DMA + DmaController::STATUS;
    constexpr uint16_t ABORT = DMA + DmaController::ABORT;
    constexpr uint16_t REQUESTS = DMA + DmaController::REQ_REG;

    /// A card with a receive FIFO (to memory) and a transmit log (from memory).
    struct Card : Device
    {
        size_t size() const override { return 4; }
        uint8_t read(uint32_t) override { return 0; }
        uint8_t peek(uint32_t) const override { return 0; }
        void write(uint32_t, uint8_t) override {}
        bool drq() const override { return want >= 0 ? want > 0 : !fifo.empty(); }
        uint8_t dack_read(bool tc) override
        {
            tcs.push_back(tc);
            widths.push_back(1);
            return next();
        }
        void dack_write(uint8_t data, bool tc) override
        {
            tcs.push_back(tc);
            widths.push_back(1);
            sent.push_back(data);
        }
        /// A word grant (WIDE): the FIFO's next two bytes, the even first, as a card whose register takes
        /// words; with `words` false, Device's defaults (a card with D0-D7 only).
        uint16_t dack_read_word(bool tc) override
        {
            if (!words)
                return Device::dack_read_word(tc);
            tcs.push_back(tc);
            widths.push_back(2);
            const uint8_t lo = next();
            return static_cast<uint16_t>(next() << 8 | lo);
        }
        void dack_write_word(uint16_t data, bool tc) override
        {
            if (!words)
                return Device::dack_write_word(data, tc);
            widths.push_back(2);
            tcs.push_back(tc);
            sent.push_back(static_cast<uint8_t>(data));
            sent.push_back(static_cast<uint8_t>(data >> 8));
        }
        std::deque<uint8_t> fifo;
        std::vector<uint8_t> sent;
        std::vector<bool> tcs;
        std::vector<int> widths; ///< per grant: 1 a byte, 2 a word
        uint8_t next()
        {
            const uint8_t v = fifo.empty() ? 0xEE : fifo.front();
            if (!fifo.empty())
                fifo.pop_front();
            return v;
        }
        int want{-1}; ///< force the request: 1 on, 0 off, -1 = while the FIFO has data
        bool words{true}; ///< the card's register takes words
    };

    /// 64 KB of RAM, the controller at $C400, and a card on module 7 (channel 0's CARD at reset), wired to /DREQ.
    /// The helpers reach channel n's block at $C400 + $10 n.
    struct Rig
    {
        Rig()
        {
            dma.attach(&bus);
            bus.set_master(&dma);
            bus.map({0x00000, 0x0FFFF, &ram});
            bus.map({DMA, DMA + 0x7F, &dma, DmaController::MODULE, true});
            bus.map({0x0D000, 0x0D003, &card, 0x7, false, 0, Dreq::Wired});
        }

        /// Where channel `n`'s registers are: its block.
        static uint16_t base(unsigned n) { return static_cast<uint16_t>(DMA + DmaController::BLOCK_SIZE * n); }
        static uint16_t status() { return STATUS; }
        static uint16_t abort_reg() { return ABORT; }
        static uint16_t requests() { return REQUESTS; }

        void channel(unsigned n, uint32_t addr, uint32_t count, uint8_t mode, uint32_t dest = 0)
        {
            const uint16_t b = base(n);
            for (unsigned i = 0; i < 3; ++i)
            {
                bus.poke(static_cast<uint16_t>(b + DmaController::ADDR + i), static_cast<uint8_t>(addr >> (8 * i)));
                bus.poke(static_cast<uint16_t>(b + DmaController::DEST + i), static_cast<uint8_t>(dest >> (8 * i)));
            }
            bus.poke(static_cast<uint16_t>(b + DmaController::COUNT), static_cast<uint8_t>(count));
            bus.poke(static_cast<uint16_t>(b + DmaController::COUNT + 1), static_cast<uint8_t>(count >> 8));
            bus.poke(static_cast<uint16_t>(b + DmaController::MODE), mode);
        }
        void card_of(unsigned n, uint8_t module) { bus.poke(static_cast<uint16_t>(base(n) + DmaController::CARD), module); }
        void arm(unsigned n, uint8_t ctrl = DmaController::ENABLE)
        {
            bus.poke(static_cast<uint16_t>(base(n) + DmaController::CTRL), ctrl);
        }
        /// IEN: the channels whose terminal counts interrupt.
        void ien(uint8_t channels) { bus.poke(DMA + DmaController::IEN, channels); }
        /// CONTROL written whole.
        void on(uint8_t control = DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE) { bus.poke(CONTROL, control); }
        /// Channel `n`'s register `reg`, in its block.
        uint8_t at(unsigned n, uint8_t reg) { return bus.peek(static_cast<uint16_t>(base(n) + reg)); }
        /// One CPU read cycle; @return the cycles the DMA held it for.
        unsigned cpu_cycle()
        {
            bus.read(0x0000);
            return bus.wait_states();
        }

        DmaController dma;
        Decoder bus;
        Ram ram{0x10000};
        Card card;
    };
} // namespace

TEST(registers_read_back_and_reset)
{
    Rig r;
    r.channel(1, 0xABCDE, 0x1234, 0x5A, 0xF1234);
    CHECK_EQ(r.bus.peek(DMA + 0x10), 0xDE);   // channel 1's block
    CHECK_EQ(r.bus.peek(DMA + 0x12), 0x0A);
    CHECK_EQ(r.bus.peek(DMA + 0x14), 0x34);
    CHECK_EQ(r.bus.peek(DMA + 0x15), 0x12);
    CHECK_EQ(r.bus.peek(DMA + 0x16), 0x5A);
    CHECK_EQ(r.bus.peek(DMA + 0x1A), 0x0F);
    CHECK_EQ(r.bus.peek(DMA + 0x1C), 0x09);   // CARD: the video card's module, channel 1's at reset
    r.channel(1, 0xABCDEF, 0x1234, 0x5A, 0xF12345);
    CHECK_EQ(r.bus.peek(DMA + 0x12), 0xAB);   // 24 bits, A0-A23
    CHECK_EQ(r.bus.peek(DMA + 0x1A), 0xF1);
    CHECK_EQ(r.bus.peek(DMA + 0x00), 0x00);   // channel 0's block untouched
    CHECK_EQ(r.bus.peek(CONTROL), 0x70);
    CHECK_EQ(r.bus.peek(DMA + DmaController::ID_REG), 0x83);
    CHECK_EQ(r.bus.peek(ABORT), 0xFF);
    CHECK_EQ(r.bus.peek(DMA + 0x50 + 0x0E), 0xFF); // reserved: channel 5's spare byte
    r.card.fifo = {1};
    CHECK_EQ(r.bus.peek(STATUS), 0x00);       // terminal counts only: no request bits
    CHECK_EQ(r.bus.peek(REQUESTS), 0x00);     // no poll yet
    r.channel(0, 0x5000, 1, DmaController::SINGLE | DmaController::TO_MEMORY);
    r.arm(0);
    r.on();
    CHECK_EQ(r.cpu_cycle(), 3u);              // the takeover, the poll, the byte
    CHECK_EQ(r.bus.peek(REQUESTS), 0x01);     // channel 0's module was requesting at the poll
    r.bus.poke(REQUESTS, 0x00);
    CHECK_EQ(r.bus.peek(REQUESTS), 0x01);     // read only
    r.dma.reset();
    CHECK_EQ(r.bus.peek(CONTROL), 0x70);
    CHECK_EQ(r.bus.peek(DMA + 0x0C), 0x07);   // CARD at its reset value
    CHECK_EQ(r.bus.peek(DMA + 0x00), 0x00);
    CHECK_EQ(r.dma.peek_channel(1, DmaController::ADDR), 0x00);
    CHECK_EQ(r.bus.peek(STATUS), 0x00);
    CHECK_EQ(r.bus.peek(REQUESTS), 0x00);
}

TEST(peek_channel_reads_each_channel_with_no_effect)
{
    // The side door for tests and tools (b2-plan.md, U2): a channel's registers by channel number, with nothing
    // changed and no cycle taken.
    Rig r;
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        r.channel(n, 0x10203 * (n + 1), 0x0102 * (n + 1), static_cast<uint8_t>(0x40 + n), 0x30405 * (n + 1));
    r.arm(2, DmaController::ENABLE);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n) // channels 4-7 too: must fail with the guard at 4
        for (uint8_t reg = 0; reg <= DmaController::CARD; ++reg) // the block's own ($nD-$nF: some are shared)
            CHECK_EQ(r.dma.peek_channel(n, reg), r.at(n, reg));
    const uint64_t before = r.bus.now();
    CHECK_EQ(r.dma.peek_channel(1, DmaController::ADDR), 0x06);   // $20406's low byte
    CHECK_EQ(r.dma.peek_channel(3, DmaController::MODE), 0x43);
    CHECK_EQ(r.dma.peek_channel(2, DmaController::CTRL), DmaController::ENABLE);
    CHECK_EQ(r.dma.peek_channel(0, DmaController::CTRL), 0x00);
    CHECK_EQ(r.dma.peek_channel(1, DmaController::CARD), 0x09);
    CHECK_EQ(r.dma.peek_channel(7, DmaController::MODE), 0x47);                       // channels 4-7 live (B3)
    CHECK_EQ(r.dma.peek_channel(5, DmaController::ADDR), 0x12);                       // $10203 x 6 = $060C12
    CHECK_EQ(r.dma.peek_channel(4, DmaController::CARD), 0x08);                       // none, at reset
    CHECK_EQ(r.dma.peek_channel(DmaController::CHANNELS, DmaController::CTRL), 0xFF); // no such channel
    CHECK_EQ(r.dma.peek_channel(0, DmaController::ADDR + 3), 0xFF);                   // reserved
    CHECK_EQ(r.dma.peek_channel(0, 0x10), 0xFF);                                      // nor register
    CHECK_EQ(r.bus.now(), before);
    CHECK_EQ(r.dma.peek_channel(2, DmaController::CTRL), DmaController::ENABLE); // still armed
}

TEST(card_resets_to_todays_wiring)
{
    // Must fail if reset() leaves CARD alone: the SD boot would never be granted after a stray CARD.
    Rig r;
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
    {
        r.card_of(n, 0xFF);
        CHECK_EQ(r.at(n, DmaController::CARD), 0x1F); // MODULE and WIDE; bits 7-5 read 0
    }
    r.card_of(0, DmaController::WIDE | 0x7);
    CHECK_EQ(r.at(0, DmaController::CARD), 0x17);     // WIDE stored and read back (what it does: the WIDE cases below)
    r.dma.reset();
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(r.dma.peek_channel(n, DmaController::CARD), DmaController::CARD_RESET[n]);
    CHECK_EQ(r.dma.peek_channel(0, DmaController::CARD), 0x07); // mass storage
    CHECK_EQ(r.dma.peek_channel(1, DmaController::CARD), 0x09); // video
    CHECK_EQ(r.dma.peek_channel(2, DmaController::CARD), 0x0A); // sound
    CHECK_EQ(r.dma.peek_channel(3, DmaController::CARD), 0x08); // none

    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        r.card_of(n, 0x05);
    r.on(0x01);                                       // master on, BURST 0
    r.bus.pulse_reset();                              // Apple II mode's /RESET
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(r.dma.peek_channel(n, DmaController::CARD), DmaController::CARD_RESET[n]);
    CHECK_EQ(r.bus.peek(CONTROL), 0x70);
    CHECK_EQ(r.bus.peek(REQUESTS), 0x00);
}

TEST(addresses_are_24_bits)
{
    // Must fail with the mask left at 20 bits: the source's top nibble dropped (reading $0FFFFF) and the
    // destination's too (writing RAM at $000000 instead of $E00000).
    Rig r;
    Ram top{0x10000}, high{0x10000};
    r.bus.map({0xFF0000, 0xFFFFFF, &top});
    r.bus.map({0xE00000, 0xE0FFFF, &high});
    top.write(0xFFFF, 0x5A);
    r.ram.write(0x0000, 0xA5);
    r.ram.write(0x0001, 0x3C);
    r.on();
    r.channel(3, 0xFFFFFF, 3, DmaController::MEM_TO_MEM, 0xE00000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 3);
    CHECK_EQ(high.peek(0x0000), 0x5A);        // from $FFFFFF
    CHECK_EQ(high.peek(0x0001), 0xA5);        // then $000000: the address wrapped within 24 bits
    CHECK_EQ(high.peek(0x0002), 0x3C);
    CHECK_EQ(r.at(3, DmaController::ADDR + 2), 0x00);
    CHECK_EQ(r.at(3, DmaController::ADDR), 0x02);
    CHECK_EQ(r.at(3, DmaController::DEST + 2), 0xE0); // DEST reached $E00003
    CHECK_EQ(r.at(3, DmaController::DEST), 0x03);
}

TEST(nothing_moves_until_the_master_enable)
{
    Rig r;
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 0u);               // CONTROL resets to $70: off
    r.on();
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 4);       // take the bus, then 2 cycles a byte: no card channel, no poll
    CHECK_EQ(r.cpu_cycle(), 0u);
}

TEST(memory_to_memory_copy_fill_and_count_down)
{
    Rig r;
    for (uint32_t i = 0; i < 16; ++i)
        r.ram.write(0x1000 + i, static_cast<uint8_t>(i + 1));
    r.on();
    r.channel(3, 0x1000, 16, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 33u);
    for (uint32_t i = 0; i < 16; ++i)
        CHECK_EQ(r.ram.read(0x2000 + i), i + 1);
    CHECK_EQ(r.at(3, DmaController::CTRL), 0x00); // ENABLE and REQ clear at terminal count
    CHECK_EQ(r.bus.peek(STATUS), 0x08);

    r.ram.write(0x1100, 0x5A);                 // HOLD on the source: a fill
    r.channel(2, 0x1100, 8, DmaController::MEM_TO_MEM | DmaController::HOLD, 0x3000);
    r.arm(2, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();
    for (uint32_t i = 0; i < 8; ++i)
        CHECK_EQ(r.ram.read(0x3000 + i), 0x5A);
    CHECK_EQ(r.ram.read(0x3008), 0x00);

    r.channel(2, 0x100F, 4, DmaController::MEM_TO_MEM | DmaController::DEC, 0x400F); // both count down
    r.arm(2, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();
    CHECK_EQ(r.ram.read(0x400F), 16);
    CHECK_EQ(r.ram.read(0x400C), 13);
    CHECK_EQ(r.ram.read(0x400B), 0x00);
    CHECK_EQ(r.at(2, DmaController::ADDR), 0x0B); // ADDR read back: the current address
}

TEST(count_0_is_65536_however_the_channel_got_it)
{
    Rig r;
    r.on();
    // COUNT never written since reset: 0, which means 65,536 (not 4G, a hang that writes all of memory)
    for (unsigned i = 0; i < 3; ++i)
        r.bus.poke(static_cast<uint16_t>(Rig::base(3) + DmaController::DEST + i), static_cast<uint8_t>(0x10000 >> (8 * i)));
    r.bus.poke(static_cast<uint16_t>(Rig::base(3) + DmaController::MODE), DmaController::MEM_TO_MEM);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 0x10000);
    CHECK_EQ(r.bus.peek(STATUS) & 0x0F, 0x08);
    CHECK_EQ(r.at(3, DmaController::ADDR), 0x00); // ADDR moved on by exactly 65,536
    CHECK_EQ(r.at(3, DmaController::ADDR + 2), 0x01);
    // Re-armed after terminal count without a new COUNT: 0 again, so 65,536 again
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 0x10000);
    CHECK_EQ(r.at(3, DmaController::ADDR + 2), 0x02);
}

TEST(single_mode_gives_the_cpu_a_cycle_after_each_byte)
{
    Rig r;
    r.on();
    r.card.fifo = {0x11, 0x22, 0x33};
    r.channel(0, 0x5000, 3, DmaController::SINGLE | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 3u);               // take the bus + the poll + one fly-by byte
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK_EQ(r.ram.read(0x5000), 0x11);
    CHECK_EQ(r.ram.read(0x5002), 0x33);
    CHECK(r.card.tcs == (std::vector<bool>{false, false, true}));
}

TEST(demand_mode_runs_while_drq_is_held_up_to_the_burst)
{
    Rig r;
    r.on();
    r.card.fifo = {1, 2, 3, 4, 5};
    r.channel(0, 0x5000, 100, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 5);           // a poll each take, then until the card lets go
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK_EQ(r.at(0, DmaController::COUNT), 95); // COUNT left
    CHECK_EQ(r.at(0, DmaController::CTRL), DmaController::ENABLE); // still armed

    r.on(0x10 | DmaController::MASTER_ENABLE); // BURST 1: two bytes, then a CPU cycle
    r.card.fifo = {6, 7, 8, 9, 10};
    CHECK_EQ(r.cpu_cycle(), 4u);
    CHECK_EQ(r.cpu_cycle(), 4u);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.ram.read(0x5009), 10);
}

TEST(block_mode_finishes_the_count_once_started)
{
    Rig r;
    r.on(0x00 | DmaController::MASTER_ENABLE); // BURST 0: one byte per take
    r.card.want = 0;                           // the card never requests: REQ starts it
    r.channel(1, 0x6000, 3, DmaController::BLOCK | DmaController::TO_CARD);
    r.card_of(1, 0x07);                        // channel 1 serves the card too, by its module
    for (uint32_t i = 0; i < 3; ++i)
        r.ram.write(0x6000 + i, static_cast<uint8_t>(0xA0 + i));
    r.arm(1, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 2u);
    CHECK_EQ(r.cpu_cycle(), 2u);               // carries on without a request or REQ
    CHECK_EQ(r.cpu_cycle(), 2u);
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK(r.card.sent == (std::vector<uint8_t>{0xA0, 0xA1, 0xA2}));
    REQUIRE(!r.card.tcs.empty()); // no byte reached the card: fail here, not on back() of nothing
    CHECK(r.card.tcs.back());
}

TEST(block_mode_started_by_drq_carries_on_after_it_drops)
{
    Rig r;
    r.on(0x00 | DmaController::MASTER_ENABLE); // BURST 0: one byte per take
    r.card.fifo = {0x51};                      // a request for one byte only
    r.channel(0, 0x6100, 3, DmaController::BLOCK | DmaController::TO_MEMORY);
    r.arm(0);                                  // no REQ: the card's request starts it
    CHECK_EQ(r.cpu_cycle(), 3u);               // the poll found it
    CHECK(!r.card.drq());
    CHECK_EQ(r.cpu_cycle(), 2u);               // a block, once started, runs to the count, /DREQ high
    CHECK_EQ(r.cpu_cycle(), 2u);
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK_EQ(r.ram.read(0x6100), 0x51);
    CHECK_EQ(r.ram.read(0x6102), 0xEE);        // the card's empty FIFO
    REQUIRE(!r.card.tcs.empty()); // no byte reached the card: fail here, not on back() of nothing
    CHECK(r.card.tcs.back());
}

TEST(terminal_count_interrupt_and_auto_reload)
{
    Rig r;
    r.on();
    r.card.fifo = {1, 2};
    r.channel(0, 0x5000, 2, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    r.cpu_cycle();
    CHECK_EQ(r.bus.peek(STATUS) & 0x0F, 0x01);
    CHECK(!r.bus.irq());                       // no IEN bit: status only
    r.bus.write(STATUS, 0x01);
    CHECK_EQ(r.bus.peek(STATUS) & 0x0F, 0x00);

    r.card.fifo = {1, 2, 3, 4, 5};
    r.channel(0, 0x5100, 2, DmaController::DEMAND | DmaController::TO_MEMORY | DmaController::AUTO);
    r.ien(0x01);                               // channel 0's terminal count interrupts
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 4u);               // stops at terminal count, even with the request up
    CHECK(r.bus.irq());
    CHECK_EQ(r.at(0, DmaController::CTRL), DmaController::ENABLE); // AUTO: still armed
    CHECK_EQ(r.at(0, DmaController::ADDR), 0x00); // and back at the start
    CHECK_EQ(r.at(0, DmaController::COUNT), 2);   // with the count reloaded
    CHECK_EQ(r.cpu_cycle(), 4u);               // a ring buffer: the same 2 bytes again
    CHECK_EQ(r.ram.read(0x5100), 3);
    CHECK(r.card.drq());                       // the 5th byte waits: TC stopped it
    r.bus.write(STATUS, 0x01);
    CHECK(!r.bus.irq());
}

TEST(channel_0_goes_first_and_abort_stops_a_channel)
{
    Rig r;
    r.on(0x00 | DmaController::MASTER_ENABLE); // BURST 0
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    r.card.fifo = {9};
    r.channel(0, 0x5000, 10, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 3u);               // channel 0's fly-by byte first, after the poll
    CHECK_EQ(r.ram.read(0x5000), 9);
    CHECK_EQ(r.cpu_cycle(), 3u);               // then channel 3, one byte a take, /DREQ high: no poll
    r.bus.write(ABORT, 0x08);
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK_EQ(r.at(3, DmaController::COUNT), 2); // COUNT kept where it stopped
    CHECK_EQ(r.at(3, DmaController::ADDR), 0x02);
    CHECK_EQ(r.at(3, DmaController::CTRL), 0x00);
}

TEST(a_card_is_granted_by_its_module)
{
    // Must fail if a card is found by its channel's index: the grant naming the wrong card on PS0-PS3.
    Rig r;
    Card other;
    r.bus.map({0x0D010, 0x0D013, &other, 0x5, false, 0, Dreq::Wired});
    r.card.want = 0;                           // module 7, channel 0's at reset: quiet
    other.fifo = {0x61, 0x62};
    r.on();
    r.channel(0, 0x5000, 10, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    r.channel(1, 0x5100, 10, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.card_of(1, 0x05);                        // channel 1 serves module 5
    r.arm(1);
    CHECK_EQ(r.cpu_cycle(), 2u + 2);           // the poll finds module 5: channel 1, two bytes
    CHECK_EQ(r.bus.peek(REQUESTS), 0x02);
    CHECK_EQ(r.ram.read(0x5100), 0x61);
    CHECK_EQ(r.ram.read(0x5101), 0x62);
    CHECK_EQ(r.ram.read(0x5000), 0x00);        // channel 0 moved nothing
    CHECK_EQ(r.at(0, DmaController::COUNT), 10);
    CHECK(r.card.tcs.empty());                 // and its card took no grant

    // MODULE none on a card direction: a floating bus, and no card named.
    r.ram.write(0x5200, 0x00);
    r.channel(2, 0x5200, 1, DmaController::BLOCK | DmaController::TO_MEMORY);
    r.card_of(2, DmaController::CARD_NONE);
    r.arm(2, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 2u);
    CHECK_EQ(r.ram.read(0x5200), 0xFF);
    CHECK(r.card.tcs.empty());
    CHECK_EQ(other.tcs.size(), size_t{2});
}

TEST(channels_4_to_7_copy_memory_to_memory)
{
    // B3: channels 4-7 are served like 0-3. Must fail with the take's armed-channel scan left at four channels
    // (a CPLD's request logic built for four: a driver on channel 5 waits for ever).
    Rig r;
    for (uint32_t i = 0; i < 4; ++i)
    {
        r.ram.write(0x1500 + i, static_cast<uint8_t>(0x50 + i));
        r.ram.write(0x1700 + i, static_cast<uint8_t>(0x70 + i));
    }
    r.on();
    r.channel(5, 0x1500, 4, DmaController::MEM_TO_MEM, 0x2500);
    r.arm(5, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 4);       // 1 + 2n: no card channel, no poll
    for (uint32_t i = 0; i < 4; ++i)
        CHECK_EQ(r.ram.read(0x2500 + i), 0x50 + i);
    CHECK_EQ(r.bus.peek(STATUS), 0x20);
    CHECK_EQ(r.at(5, DmaController::CTRL), 0x00); // no AUTO: ENABLE and REQ clear,
    CHECK_EQ(r.at(5, DmaController::COUNT), 0x00); // and COUNT run out
    r.channel(7, 0x1700, 4, DmaController::MEM_TO_MEM, 0x2700);
    r.arm(7, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 4);
    for (uint32_t i = 0; i < 4; ++i)
        CHECK_EQ(r.ram.read(0x2700 + i), 0x70 + i);
    CHECK_EQ(r.bus.peek(STATUS), 0xA0);
    CHECK_EQ(r.at(7, DmaController::CTRL), 0x00);
    CHECK_EQ(r.at(7, DmaController::COUNT), 0x00);
    CHECK_EQ(r.cpu_cycle(), 0u);
}

TEST(a_card_on_channel_5_is_granted_by_its_module)
{
    // B3: a card served by a channel 4-7. Must fail with the poll's REQ latch left at four channels: the card is
    // never granted (the bus goes back after the poll and the hold-off runs).
    Rig r;
    r.on();
    r.card_of(0, DmaController::CARD_NONE);   // channel 0 no longer serves module 7
    r.channel(0, 0x6600, 3, DmaController::DEMAND | DmaController::TO_MEMORY);   // programmed, never armed
    r.channel(5, 0x5500, 10, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.card_of(5, 0x07);                        // channel 5 does: the Rig's card
    r.arm(5);
    r.card.fifo = {0x91, 0x92};
    CHECK_EQ(r.cpu_cycle(), 2u + 2);           // the takeover, the poll, two fly-by bytes
    CHECK_EQ(r.bus.peek(REQUESTS), 0x20);      // channel 5's module, and channel 0's bit stays 0
    CHECK_EQ(r.ram.read(0x5500), 0x91);
    CHECK_EQ(r.ram.read(0x5501), 0x92);
    CHECK_EQ(r.card.tcs.size(), size_t{2});    // the grant named module 7
    CHECK_EQ(r.at(5, DmaController::COUNT), 8);
    CHECK_EQ(r.at(0, DmaController::COUNT), 3);   // channel 0 untouched by the grant
    CHECK_EQ(r.ram.read(0x6600), 0x00);
}

TEST(status_abort_and_the_interrupt_cover_channels_4_to_7)
{
    // B3: channel n's bit in STATUS, ABORT and the interrupt (IEN) for 4-7. Must fail with irq() looking at four
    // channels (an interrupt from channel 6 that never comes), ABORT's walk cut to four (Break unable to stop a channel
    // 4-7), or a bit aliased onto 0-3 (ABORT $10 stopping the SD card's channel 0).
    Rig r;
    r.ram.write(0x1600, 0x66);
    r.on(0x00 | DmaController::MASTER_ENABLE); // BURST 0: one byte per take
    r.channel(6, 0x1600, 1, DmaController::MEM_TO_MEM, 0x2600);
    r.ien(0x40);                               // channel 6's terminal count interrupts
    r.arm(6, DmaController::ENABLE | DmaController::REQ);
    CHECK(!r.bus.irq());
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.ram.read(0x2600), 0x66);
    CHECK_EQ(r.bus.peek(STATUS), 0x40);        // channel 6's terminal count, and only it
    CHECK(r.bus.irq());                        // its IEN bit: it pulls the line
    r.bus.write(STATUS, 0x04);                 // bit 2 is not channel 6's
    CHECK(r.bus.irq());
    r.bus.write(STATUS, 0x40);
    CHECK_EQ(r.bus.peek(STATUS), 0x00);
    CHECK(!r.bus.irq());

    r.channel(7, 0x1000, 10, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(7, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.cpu_cycle(), 3u);
    r.bus.write(ABORT, 0x80);                  // stops channel 7 mid-block (the write's own cycle took a byte)
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK_EQ(r.at(7, DmaController::COUNT), 7); // its count left part way
    CHECK_EQ(r.at(7, DmaController::CTRL), 0x00);
    CHECK_EQ(r.bus.peek(STATUS), 0x00);        // no terminal count

    r.channel(0, 0x1000, 4, DmaController::MEM_TO_MEM, 0x3000);
    r.arm(0, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 3u);
    r.bus.write(ABORT, 0x10);                  // channel 4, idle: channel 0 runs on
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.at(0, DmaController::CTRL), DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.at(0, DmaController::COUNT), 1); // a byte for each take, the ABORT write's included
}

TEST(priority_runs_from_channel_0_to_7)
{
    // B3: the fixed priority covers 4-7 in order. Channels 3, 4 and 7 started at once, memory to memory with
    // BURST 0, each run to its count in turn; then channel 4, started while 7 is part way, cuts in. Must fail
    // with the priority scan reversed or wrapped for 4-7 (a later driver starving the SD card or the screen).
    struct Writes : CycleObserver
    {
        void on_cycle(const BusCycle &c) override
        {
            if (c.dma && c.write)
                addrs.push_back(c.addr);
        }
        std::vector<uint16_t> addrs;
    } writes;
    Rig r;
    r.bus.set_dma_observer(&writes);
    r.on(0x00 | DmaController::MASTER_ENABLE); // BURST 0: one byte per take
    r.channel(7, 0x1000, 2, DmaController::MEM_TO_MEM, 0x2700);
    r.channel(4, 0x1000, 2, DmaController::MEM_TO_MEM, 0x2400);
    r.channel(3, 0x1000, 2, DmaController::MEM_TO_MEM, 0x2300);
    r.arm(7, DmaController::ENABLE | DmaController::REQ);
    r.arm(4, DmaController::ENABLE | DmaController::REQ);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    for (unsigned i = 0; i < 6; ++i)
        CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK(writes.addrs == (std::vector<uint16_t>{0x2300, 0x2301, 0x2400, 0x2401, 0x2700, 0x2701}));
    CHECK_EQ(r.bus.peek(STATUS), 0x98);

    writes.addrs.clear();
    r.channel(7, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2780);
    r.arm(7, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 3u);               // channel 7's first byte
    r.channel(4, 0x1000, 2, DmaController::MEM_TO_MEM, 0x2480);
    r.arm(4, DmaController::ENABLE | DmaController::REQ);
    for (unsigned i = 0; i < 5; ++i)
        CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.cpu_cycle(), 0u);
    CHECK(writes.addrs == (std::vector<uint16_t>{0x2780, 0x2480, 0x2481, 0x2781, 0x2782, 0x2783}));
}

TEST(channel_7_starts_only_on_the_internal_line)
{
    // North bridge revision 4's mirror: channel 7 never samples /DREQ and takes no poll. Armed for module 7's card
    // (requesting on /DREQ), it is never granted. With CARD $0D (the bridge's module) and the bridge's request up it
    // starts after the takeover alone: 1 + 4 cycles for a 4-byte block, the bytes the source's, TC with the last,
    // AUTO reloading ADDR and COUNT; with the request down nothing. Must fail with channel 7 waiting on /DREQ as
    // channels 0-6 do.
    struct Source : Device, MirrorSource
    {
        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t) override { return 0xFF; }
        uint8_t peek(uint32_t) const override { return 0xFF; }
        void write(uint32_t, uint8_t) override {}
        bool mirror_request() const override { return up; }
        uint8_t dack_read(bool tc) override
        {
            tcs.push_back(tc);
            if (tc)
                up = false;
            return static_cast<uint8_t>(0x40 + tcs.size());
        }
        bool up{false};
        std::vector<bool> tcs;
    };
    Rig r;
    Source source;
    r.bus.map({0x0D680, 0x0D6FF, &source, 0xD});
    r.on();
    r.card_of(0, DmaController::CARD_NONE);
    r.card.fifo = {0x11, 0x12, 0x13};          // module 7 requesting on /DREQ
    r.channel(7, 0x7000, 4, DmaController::BLOCK | DmaController::AUTO | DmaController::TO_MEMORY);
    r.card_of(7, 0x07);
    r.arm(7);
    for (int i = 0; i < 3; ++i)
        CHECK_EQ(r.cpu_cycle(), 0u);           // no poll, no grant
    CHECK(r.card.tcs.empty());
    CHECK_EQ(r.bus.peek(r.requests()), 0x00);
    r.card_of(7, 0x0D);
    CHECK_EQ(r.cpu_cycle(), 0u);               // the request down
    source.up = true;
    CHECK_EQ(r.cpu_cycle(), 1u + 4);           // the takeover, four fly-by bytes
    CHECK(source.tcs == (std::vector<bool>{false, false, false, true}));
    for (unsigned i = 0; i < 4; ++i)
        CHECK_EQ(r.ram.read(0x7000 + i), 0x41 + i);
    CHECK_EQ(r.at(7, DmaController::ADDR), 0x00); // AUTO: ADDR and COUNT back
    CHECK_EQ(r.at(7, DmaController::COUNT), 4);
    CHECK_EQ(r.at(7, DmaController::CTRL), DmaController::ENABLE);
    CHECK_EQ(r.bus.peek(r.status()), 0x80);
    CHECK_EQ(r.cpu_cycle(), 0u);               // TC took the request
    CHECK(r.card.tcs.empty());
}

TEST(a_stray_request_costs_2_cycles_in_64)
{
    // A card requesting with no channel for it, beside an armed channel whose card is quiet. Must fail on a
    // poll every cycle (a stray card halving the CPU's speed).
    Rig r;
    Card stray;
    r.bus.map({0x0D010, 0x0D013, &stray, 0x5, false, 0, Dreq::Wired});
    stray.want = 1;
    r.card.want = 0;
    r.on();
    r.channel(0, 0x5000, 10, DmaController::SINGLE | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u);               // the takeover and the poll, then the bus goes back
    CHECK_EQ(r.bus.peek(REQUESTS), 0x00);      // no channel serves module 5
    unsigned stolen = 0;
    for (unsigned i = 0; i < 61; ++i)          // the 64 cycles from the take's first, less its 3
        stolen += r.cpu_cycle();
    CHECK_EQ(stolen, 0u);
    CHECK_EQ(r.cpu_cycle(), 2u);               // 64 cycles on: another poll

    // The accepted cost (b2-plan.md, question 1): a card that becomes ready meanwhile waits for the hold-off.
    r.card.want = -1;
    r.card.fifo = {0x77};
    stolen = 0;
    for (unsigned i = 0; i < 61; ++i)
        stolen += r.cpu_cycle();
    CHECK_EQ(stolen, 0u);
    CHECK_EQ(r.ram.read(0x5000), 0x00);
    CHECK_EQ(r.cpu_cycle(), 3u);               // then served: the takeover, the poll, the byte
    CHECK_EQ(r.ram.read(0x5000), 0x77);
}

TEST(a_stray_request_with_no_card_channel_armed_costs_nothing)
{
    // The owner's answer 2: a take polls only with a card channel armed, so a stray request (the sound card's
    // standing one, say) costs memory to memory nothing. Must fail on a controller that polls every take with
    // /DREQ low: 2 + 2n, not 1 + 2n, with the sound card fitted.
    Rig r;
    Card stray;
    r.bus.map({0x0D010, 0x0D013, &stray, 0x5, false, 0, Dreq::Wired});
    stray.want = 1;                            // module 5: no channel's CARD names it
    r.card.want = 0;
    r.on();
    REQUIRE(r.bus.dreq());                     // /DREQ low throughout
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 4);       // the takeover and 2 cycles a byte: no poll
    CHECK_EQ(r.bus.peek(REQUESTS), 0x00);      // REQ: no poll was made
    CHECK_EQ(r.at(3, DmaController::CTRL), 0x00);
    CHECK_EQ(r.cpu_cycle(), 0u);

    // Nothing armed at all: no take, so no stray polls, not even 2 cycles in 64.
    unsigned stolen = 0;
    for (unsigned i = 0; i < 130; ++i)
        stolen += r.cpu_cycle();
    CHECK_EQ(stolen, 0u);
    CHECK_EQ(r.bus.peek(REQUESTS), 0x00);
}

TEST(the_hold_off_ends_on_a_ctrl_write_and_on_dreq_high_then_low)
{
    // Must fail if only the 64 cycles end it: a freshly armed channel starting late, a card made ready waiting.
    Rig r;
    Card stray;
    r.bus.map({0x0D010, 0x0D013, &stray, 0x5, false, 0, Dreq::Wired});
    stray.want = 1;
    r.card.want = 0;
    r.on();
    r.channel(0, 0x5000, 10, DmaController::SINGLE | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u);               // a poll that grants nothing
    CHECK_EQ(r.cpu_cycle(), 0u);               // held off
    r.bus.write(DMA + DmaController::CTRL, DmaController::ENABLE); // (channel 0's) a CTRL write ends it
    CHECK_EQ(r.cpu_cycle(), 2u);               // so the next take polls again

    CHECK_EQ(r.cpu_cycle(), 0u);               // held off again
    stray.want = 0;                            // /DREQ high...
    CHECK_EQ(r.cpu_cycle(), 0u);
    stray.want = 1;                            // ...and low again: a new request
    CHECK_EQ(r.cpu_cycle(), 2u);

    r.bus.write(DMA + DmaController::CTRL, DmaController::ENABLE); // and a card made ready is polled at once
    r.card.want = 1;
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.ram.read(0x5000), 0xEE);
}

TEST(a_demand_transfer_ends_when_the_granted_card_lets_go)
{
    // The release rule: in a grant only the card named on PS0-PS3 counts. Must fail if the grant samples the
    // OR of /DREQ: with a second card holding it, the transfer would run on past the first card's data.
    Rig r;
    Card other;
    r.bus.map({0x0D010, 0x0D013, &other, 0x5, false, 0, Dreq::Wired});
    other.want = 1;                            // holds /DREQ throughout, with no channel for it
    r.card.fifo = {1, 2, 3};
    r.on();
    r.channel(0, 0x5000, 100, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 3);           // the poll, then the card's three bytes
    CHECK_EQ(r.ram.read(0x5002), 3);
    CHECK_EQ(r.ram.read(0x5003), 0x00);        // and no more
    CHECK_EQ(r.at(0, DmaController::COUNT), 97);
    CHECK(other.tcs.empty());
}

TEST(the_poll_takes_no_wait_and_a_fly_by_takes_the_cards)
{
    // /WAIT (hw/design.md): the takeover and the poll are the controller's own cycles; a grant is stretched
    // by the longer of the memory's and the named card's /WAIT. Must fail if the card's side of a fly-by
    // isn't counted, or the poll takes /WAIT.
    Rig r;
    Card slow;
    r.bus.map({0x0D010, 0x0D013, &slow, 0x5, false, 2, Dreq::Wired});
    r.card.want = 0;
    slow.fifo = {0x42};
    r.channel(0, 0x5000, 1, DmaController::SINGLE | DmaController::TO_MEMORY);
    r.card_of(0, 0x05);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 0u);               // the master off costs nothing, a card requesting or not
    r.on();
    CHECK_EQ(r.cpu_cycle(), 1u + 1 + (1 + 2)); // the takeover, the poll, a byte held 2 cycles by the card
    CHECK_EQ(r.ram.read(0x5000), 0x42);
}

TEST(the_take_order_serves_software_started_channels_beside_a_poll)
{
    // b2-plan.md [C4]: a software-started channel 3 and a stray request at once. Must fail if the hold-off
    // starts on any poll that found no card to grant, or if software-started channels are skipped while
    // /DREQ is low.
    Rig r;
    Card stray;
    r.bus.map({0x0D010, 0x0D013, &stray, 0x5, false, 0, Dreq::Wired});
    stray.want = 1;
    r.card.want = 0;
    for (uint32_t i = 0; i < 4; ++i)
        r.ram.write(0x1000 + i, static_cast<uint8_t>(0x30 + i));
    r.on();
    r.channel(0, 0x5000, 10, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);                                  // a card channel, armed, its card quiet
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 1 + 2 * 4);   // the take polls, and grants channel 3 in the same take
    CHECK_EQ(r.ram.read(0x2003), 0x33);
    CHECK_EQ(r.cpu_cycle(), 2u);               // no hold-off yet: this poll's set is empty, so now
    CHECK_EQ(r.cpu_cycle(), 0u);

    // A card channel of higher priority that requested at the poll goes before channel 3.
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x3000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ); // (a CTRL write: the hold-off ends)
    r.card.want = -1;
    r.card.fifo = {0x99};
    CHECK_EQ(r.cpu_cycle(), 1u + 1 + 1);       // channel 0's byte; the card lets go
    CHECK_EQ(r.ram.read(0x5000), 0x99);
    CHECK_EQ(r.ram.read(0x3000), 0x00);        // channel 3 not yet
    CHECK_EQ(r.cpu_cycle(), 1u + 1 + 2 * 4);   // then channel 3, beside the stray request's poll
    CHECK_EQ(r.ram.read(0x3003), 0x33);
}

TEST(timers_and_the_cpu_clock_run_through_dma_cycles)
{
    struct Clock : Ram
    {
        Clock() : Ram(16) {}
        bool timed() const override { return true; }
        void advance_to(timebase::Tick t) override { total = timeline()->cycle_at(t); } // the bus's cycles by t
        uint8_t read(uint32_t) override { return static_cast<uint8_t>(total); }
        uint64_t total{0};
    };
    Rig r;
    Clock clock;
    r.bus.map({0x0E000, 0x0E00F, &clock});
    r.on();
    r.channel(3, 0x1000, 10, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    const uint64_t before = r.bus.now();
    CHECK_EQ(r.bus.read(0xE000), static_cast<uint8_t>(before + 21)); // ticked through the DMA too
    CHECK_EQ(r.bus.now(), before + 22);
}

// Revision 3's map (hw/design.md, "The DMA controller, revision 3", option A): a block per channel at $n0-$nC, the shared registers in the
// spare bytes ($0D STATUS, $0E ABORT, $0F REQ, $1D IEN, $1E ACTIVE), CONTROL at $7E without SELECT, the ID $83, and
// IEN in place of revision 2's MODE IRQ bit.

namespace
{
    constexpr uint16_t IEN = DMA + DmaController::IEN;
    constexpr uint16_t ACTIVE = DMA + DmaController::ACTIVE;
    /// The registers of a channel's block, each with a value for channel n (the CTRL write arms the even ones).
    constexpr uint8_t BLOCK_REGS[] = {0x0, 0x1, 0x2, 0x4, 0x5, 0x6, 0x8, 0x9, 0xA, 0xC};
    uint8_t block_value(unsigned n, uint8_t reg)
    {
        if (reg == DmaController::MODE)
            return static_cast<uint8_t>(0x40 | n);                 // bit 7 left clear: it reads 0 on revision 3
        if (reg == DmaController::CARD)
            return static_cast<uint8_t>(0x10 | ((n + 1) & 0x0F)); // WIDE and a module
        return static_cast<uint8_t>(n << 4 | reg);
    }
    /// Every register of every channel's block written through its own block, the CTRL of the even ones ENABLE.
    void program_blocks(Rig &r)
    {
        for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        {
            for (const uint8_t reg : BLOCK_REGS)
                r.bus.write(static_cast<uint16_t>(r.base(n) + reg), block_value(n, reg));
            r.bus.write(static_cast<uint16_t>(r.base(n) + DmaController::CTRL), n % 2 ? 0 : DmaController::ENABLE);
        }
    }
    /// Whether every channel's block holds what program_blocks() wrote, read by peek_channel() and by the bus.
    bool blocks_as_programmed(Rig &r)
    {
        bool ok = true;
        for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        {
            for (const uint8_t reg : BLOCK_REGS)
            {
                ok = ok && r.dma.peek_channel(n, reg) == block_value(n, reg);
                ok = ok && r.bus.peek(static_cast<uint16_t>(r.base(n) + reg)) == block_value(n, reg);
            }
            ok = ok && r.dma.peek_channel(n, DmaController::CTRL) == (n % 2 ? 0 : DmaController::ENABLE);
        }
        return ok;
    }
} // namespace

TEST(revision_3_s_registers_read_back)
{
    Rig r;
    CHECK_EQ(r.bus.peek(DMA + DmaController::ID_REG), 0x83);
    CHECK_EQ(r.bus.peek(CONTROL), 0x70);
    r.bus.write(CONTROL, 0xFF);               // no SELECT: bits 1-3 and 7 read 0
    CHECK_EQ(r.bus.peek(CONTROL), 0x71);
    r.bus.write(CONTROL, 0x70);
    CHECK_EQ(r.bus.peek(IEN), 0x00);
    r.bus.write(IEN, 0xA5);
    CHECK_EQ(r.bus.peek(IEN), 0xA5);
    CHECK_EQ(r.bus.peek(DMA + DmaController::ABORT), 0xFF); // write only
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(r.bus.peek(static_cast<uint16_t>(r.base(n) + DmaController::CARD)), DmaController::CARD_RESET[n]);
    r.channel(1, 0xABCDEF, 0x1234, 0xDA, 0xF12345);
    CHECK_EQ(r.bus.peek(DMA + 0x10), 0xEF);
    CHECK_EQ(r.bus.peek(DMA + 0x12), 0xAB);   // 24 bits
    CHECK_EQ(r.bus.peek(DMA + 0x15), 0x12);
    CHECK_EQ(r.bus.peek(DMA + 0x16), 0x5A);   // MODE: bit 7 (revision 2's IRQ) reads 0
    CHECK_EQ(r.bus.peek(DMA + 0x1A), 0xF1);
    CHECK_EQ(r.bus.peek(DMA + 0x00), 0x00);   // channel 0's block untouched
}

TEST(each_channel_s_block_reaches_only_its_channel)
{
    // Must fail with the channel decoded from A4-A5 only (a CPLD with A6 miswired: a driver on channel 4-7
    // reprogramming channel 0-3, the SD card's among them).
    Rig r;
    program_blocks(r);
    CHECK(blocks_as_programmed(r));
    CHECK_EQ(r.bus.peek(ACTIVE), 0x55);       // the even channels armed (the master is off: nothing moves)
    // One channel rewritten: only it changes.
    for (const uint8_t reg : BLOCK_REGS)
        r.bus.write(static_cast<uint16_t>(r.base(5) + reg), 0x03);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        for (const uint8_t reg : BLOCK_REGS)
            CHECK_EQ(r.dma.peek_channel(n, reg), n == 5 ? 0x03 : block_value(n, reg));
    r.bus.write(static_cast<uint16_t>(r.base(1) + DmaController::CTRL), DmaController::ENABLE);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x57);
}

TEST(the_spare_bytes_alias_nothing)
{
    // $n3, $nB, and the $nD-$nF of each block but the shared registers', read $FF and ignore writes, $00 and
    // $FF alike. Must fail with the shared registers decoded in every block (a CPLD decoding A0-A3 alone for
    // them: a write to channel 2's spare byte clearing STATUS, stopping channels, or setting IEN).
    Rig r;
    for (uint32_t i = 0; i < 4; ++i)
        r.ram.write(0x1000 + i, static_cast<uint8_t>(0x10 + i));
    r.on();
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();                            // a terminal count in STATUS
    r.on(DmaController::CONTROL_RESET);       // the master off, so the blocks below stay as written
    program_blocks(r);
    r.bus.write(IEN, 0x5A);
    const uint8_t status = r.bus.peek(r.status());
    REQUIRE(status == 0x08);
    const auto shared = [](uint32_t off) {
        return off == DmaController::STATUS || off == DmaController::ABORT || off == DmaController::REQ_REG ||
               off == DmaController::IEN || off == DmaController::ACTIVE || off == DmaController::CONTROL ||
               off == DmaController::ID_REG;
    };
    unsigned spare = 0;
    for (uint32_t off = 0; off < 0x80; ++off)
    {
        const uint32_t reg = off & 0x0F;
        const bool in_block = reg <= 0x0C && reg != 0x03 && reg != 0x0B;
        if (in_block || shared(off))
            continue;
        ++spare;
        CHECK_EQ(r.bus.peek(static_cast<uint16_t>(DMA + off)), 0xFF);
        r.bus.write(static_cast<uint16_t>(DMA + off), 0xFF);
        r.bus.write(static_cast<uint16_t>(DMA + off), 0x00);
    }
    CHECK_EQ(spare, 8u * 5 - 7);              // five spare bytes a block, less the seven shared registers
    CHECK(blocks_as_programmed(r));
    CHECK_EQ(r.bus.peek(r.status()), status);
    CHECK_EQ(r.bus.peek(IEN), 0x5A);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x55);
    CHECK_EQ(r.bus.peek(CONTROL), 0x70);
}

TEST(an_interrupt_between_two_register_writes_disturbs_nothing)
{
    // Main code starts setting channel 0, an interrupt handler programs and runs channel 1, then main code
    // finishes channel 0 and runs it: both copies land. The failure SELECT made possible (a handler that moved
    // the window); must fail with a shared "last channel written" window.
    Rig r;
    for (uint32_t i = 0; i < 8; ++i)
    {
        r.ram.write(0x1000 + i, static_cast<uint8_t>(0xA0 + i));
        r.ram.write(0x1100 + i, static_cast<uint8_t>(0xB0 + i));
    }
    r.on();
    r.bus.write(DMA + DmaController::ADDR, 0x00);             // main: channel 0's ADDR, its low byte
    r.channel(1, 0x1100, 8, DmaController::MEM_TO_MEM, 0x3000); // the handler: channel 1, whole
    r.arm(1, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();
    r.bus.write(DMA + DmaController::ADDR + 1, 0x10);         // main again: the rest of channel 0
    r.bus.write(DMA + DmaController::ADDR + 2, 0x00);
    r.bus.write(DMA + DmaController::DEST, 0x00);
    r.bus.write(DMA + DmaController::DEST + 1, 0x20);
    r.bus.write(DMA + DmaController::DEST + 2, 0x00);
    r.bus.write(DMA + DmaController::COUNT, 8);
    r.bus.write(DMA + DmaController::COUNT + 1, 0);
    r.bus.write(DMA + DmaController::MODE, DmaController::MEM_TO_MEM);
    r.bus.write(DMA + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();
    for (uint32_t i = 0; i < 8; ++i)
    {
        CHECK_EQ(r.ram.peek(0x3000 + i), 0xB0 + i);
        CHECK_EQ(r.ram.peek(0x2000 + i), 0xA0 + i);
    }
    CHECK_EQ(r.bus.peek(r.status()), 0x03);
}

TEST(ien_gates_the_interrupt_and_status_records_it_either_way)
{
    // Must fail with the interrupt raised from STATUS alone (every terminal count interrupting: the mirror's
    // every millisecond, below, and each port piece's).
    Rig r;
    r.on();
    r.channel(2, 0x1000, 4, DmaController::MEM_TO_MEM | 0x80, 0x2000); // MODE bit 7 set: it does nothing now
    r.arm(2, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();
    CHECK_EQ(r.bus.peek(r.status()), 0x04);   // recorded
    CHECK(!r.bus.irq());                      // IEN 0: no interrupt
    r.bus.write(IEN, 0xFB);                   // every bit but channel 2's
    CHECK(!r.bus.irq());
    r.bus.write(IEN, 0x04);                   // channel 2's: STATUS AND IEN, so it pulls the line now
    CHECK(r.bus.irq());
    r.bus.write(r.status(), 0x01);            // another channel's bit: no change
    CHECK(r.bus.irq());
    r.bus.write(r.status(), 0x04);            // cleared: the interrupt ends
    CHECK_EQ(r.bus.peek(r.status()), 0x00);
    CHECK(!r.bus.irq());
    r.channel(2, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000); // again, IEN set: it interrupts at terminal count
    r.arm(2, DmaController::ENABLE | DmaController::REQ);
    r.cpu_cycle();
    CHECK(r.bus.irq());
    r.bus.write(IEN, 0x00);                   // and IEN cleared ends it, STATUS kept
    CHECK(!r.bus.irq());
    CHECK_EQ(r.bus.peek(r.status()), 0x04);
}

TEST(the_mirror_s_terminal_count_each_ms_raises_no_interrupt)
{
    // OODOS programs channel 7 as the bridge's mirror (AUTO, a terminal count each millisecond) and enables only
    // the stream's channel 2 in IEN. Must fail with the interrupt raised from STATUS alone: an interrupt a
    // millisecond that no handler clears.
    struct Source : Device, MirrorSource
    {
        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t) override { return 0xFF; }
        uint8_t peek(uint32_t) const override { return 0xFF; }
        void write(uint32_t, uint8_t) override {}
        bool mirror_request() const override { return up; }
        uint8_t dack_read(bool tc) override
        {
            if (tc)
                up = false;
            return 0x42;
        }
        bool up{false};
    };
    Rig r;
    Source source;
    r.bus.map({0x0D680, 0x0D6FF, &source, 0xD});
    r.on();
    r.bus.write(IEN, 0x04);
    r.channel(7, 0x7000, 4, DmaController::BLOCK | DmaController::AUTO | DmaController::TO_MEMORY);
    r.card_of(7, 0x0D);
    r.arm(7);
    for (int ms = 0; ms < 3; ++ms)
    {
        source.up = true;
        CHECK_EQ(r.cpu_cycle(), 1u + 4);
        CHECK_EQ(r.bus.peek(r.status()) & 0x80, 0x80);
        CHECK(!r.bus.irq());
    }
    CHECK_EQ(r.ram.peek(0x7003), 0x42);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x80);       // AUTO: still armed
}

TEST(active_follows_each_channel_s_enable)
{
    // ACTIVE bit n is channel n's ENABLE: set by CTRL, cleared at terminal count (without AUTO), by ABORT and by
    // CTRL. Must fail with ACTIVE not cleared at terminal count (a busy test that never sees the copy end).
    Rig r;
    CHECK_EQ(r.bus.peek(ACTIVE), 0x00);
    r.channel(0, 0x5000, 100, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    r.channel(3, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    r.channel(5, 0x1000, 4, DmaController::MEM_TO_MEM, 0x2100);
    r.arm(5, DmaController::ENABLE);          // armed, never started
    r.channel(6, 0x1000, 2, DmaController::MEM_TO_MEM | DmaController::AUTO, 0x2200);
    r.arm(6, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x69);
    r.bus.write(ACTIVE, 0x00);                // read only
    CHECK_EQ(r.bus.peek(ACTIVE), 0x69);
    r.card.want = 0;
    r.on();
    r.cpu_cycle();                            // channel 3 runs to its count, then (a take each) channel 6, AUTO
    r.cpu_cycle();
    CHECK_EQ(r.bus.peek(r.status()), 0x48);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x61);       // 3 done; 6 still armed (AUTO)
    r.bus.write(r.abort_reg(), 0x20);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x41);
    r.arm(0, 0);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x40);
}

TEST(reset_clears_ien_and_wide_control_70)
{
    // /RESET (Break, Apple II mode's entry): IEN 0, CONTROL $70, every CARD at its reset value with WIDE 0, ACTIVE
    // 0. Must fail with IEN kept through /RESET (a stale enable interrupting the ROM at its first terminal count).
    Rig r;
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
    {
        r.card_of(n, static_cast<uint8_t>(DmaController::WIDE | 0x05));
        r.arm(n);
    }
    r.bus.write(IEN, 0xFF);
    r.bus.write(CONTROL, 0x01);
    REQUIRE(r.bus.peek(IEN) == 0xFF);
    r.bus.pulse_reset();
    CHECK_EQ(r.bus.peek(IEN), 0x00);
    CHECK_EQ(r.bus.peek(CONTROL), 0x70);
    CHECK_EQ(r.bus.peek(ACTIVE), 0x00);
    CHECK_EQ(r.bus.peek(r.status()), 0x00);
    for (unsigned n = 0; n < DmaController::CHANNELS; ++n)
        CHECK_EQ(r.bus.peek(static_cast<uint16_t>(r.base(n) + DmaController::CARD)), DmaController::CARD_RESET[n]);
    r.bus.write(IEN, 0x10);
    r.dma.reset();
    CHECK_EQ(r.bus.peek(IEN), 0x00);
}

TEST(overlapping_wide_copies_by_2_repeat_the_word_and_by_1_the_byte)
{
    // crt.s's FILL copies forward by 2 and DM_FILL by 1, under WIDE (CARD $18): by 2 the parities match, so it
    // moves words and must repeat the first word through the destination; by 1 they differ, so it moves bytes and
    // repeats the first byte. Must fail with a controller that reads ahead of its writes (a read-ahead latch).
    Rig r;
    r.on();
    r.card_of(3, static_cast<uint8_t>(DmaController::WIDE | DmaController::CARD_NONE));
    r.ram.write(0x1000, 0xA1);
    r.ram.write(0x1001, 0xB2);
    r.channel(3, 0x1000, 30, DmaController::MEM_TO_MEM, 0x1002);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 15);     // 15 words
    for (uint32_t i = 0; i < 32; i += 2)
    {
        CHECK_EQ(r.ram.peek(0x1000 + i), 0xA1);
        CHECK_EQ(r.ram.peek(0x1001 + i), 0xB2);
    }
    CHECK_EQ(r.ram.peek(0x1020), 0x00);

    r.ram.write(0x1100, 0x5C);
    r.channel(3, 0x1100, 31, DmaController::MEM_TO_MEM, 0x1101);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2 * 31);     // 31 bytes: the parities differ
    for (uint32_t i = 0; i < 32; ++i)
        CHECK_EQ(r.ram.peek(0x1100 + i), 0x5C);
    CHECK_EQ(r.ram.peek(0x1120), 0x00);
}

// 16-bit transfers (step B4, hw/design.md "16-bit transfers"): CARD's WIDE moves a word a transfer where the rules
// allow. COUNT stays in bytes; a word costs what a byte does.

namespace
{
    constexpr uint8_t WIDE_NONE = DmaController::WIDE | DmaController::CARD_NONE; ///< CARD $18
    constexpr uint8_t WIDE_SD = DmaController::WIDE | 0x7;                         ///< CARD $17: the test card

    void fill(Ram &ram, uint32_t at, uint32_t n, uint8_t seed)
    {
        for (uint32_t i = 0; i < n; ++i)
            ram.write(at + i, static_cast<uint8_t>(i * 13 + seed));
    }
    /// The bytes at `dest` differing from those at `src`, `n` of each.
    size_t differ(Ram &ram, uint32_t src, uint32_t dest, uint32_t n)
    {
        size_t d = 0;
        for (uint32_t i = 0; i < n; ++i)
            d += ram.peek(src + i) != ram.peek(dest + i);
        return d;
    }
} // namespace

TEST(wide_memory_to_memory_moves_a_word_in_two_cycles)
{
    // Must fail with WIDE ignored (1 + 4,096): the flip-flop not wired to the transfer logic.
    Rig r;
    fill(r.ram, 0x1000, 0x800, 5);
    r.on();
    r.card_of(3, WIDE_NONE);
    r.channel(3, 0x1000, 0x800, DmaController::MEM_TO_MEM, 0x4000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 2048);
    CHECK_EQ(differ(r.ram, 0x1000, 0x4000, 0x800), size_t{0});
    CHECK_EQ(r.bus.peek(STATUS), 0x08);
    CHECK_EQ(r.dma.peek_channel(3, DmaController::CTRL), 0x00); // done: ENABLE and REQ clear
}

TEST(wide_odd_head_and_last_bytes_move_as_bytes)
{
    // A word only at an even address with two bytes left: from an odd ADDR, count 6, a byte, two words, a byte;
    // TC on the last grant whatever its width. Must fail with a word taken at an odd address, or TC compared
    // with 1 (a byte-only TC comparator: a card on a WIDE channel never sees TC, so its job never ends).
    Rig r;
    r.on();
    r.card_of(0, WIDE_SD);
    r.card.fifo = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    r.channel(0, 0x5001, 6, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 4);                     // takeover, poll, four grants
    CHECK(r.card.widths == (std::vector<int>{1, 2, 2, 1}));
    CHECK(r.card.tcs == (std::vector<bool>{false, false, false, true}));
    for (uint32_t i = 0; i < 6; ++i)
        CHECK_EQ(r.ram.peek(0x5001 + i), static_cast<uint8_t>(0x11 * (i + 1)));
    CHECK_EQ(r.ram.peek(0x5000), 0x00);
    CHECK_EQ(r.ram.peek(0x5007), 0x00);
    CHECK_EQ(r.bus.peek(STATUS), 0x01);

    r.card.widths.clear();
    r.card.tcs.clear();
    r.card.fifo = {0xA1, 0xA2, 0xA3, 0xA4};
    r.channel(0, 0x6000, 4, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 2);
    CHECK(r.card.widths == (std::vector<int>{2, 2}));
    CHECK(r.card.tcs == (std::vector<bool>{false, true}));
    for (uint32_t i = 0; i < 4; ++i)
        CHECK_EQ(r.ram.peek(0x6000 + i), static_cast<uint8_t>(0xA1 + i));
}

TEST(a_wide_demand_transfer_ends_when_the_card_lets_go_after_a_word)
{
    // The release rule after a word grant: a card whose FIFO runs dry before TC lets go of /DREQ, and the burst
    // ends there, COUNT left and the channel still armed. Must fail if the release is checked only after a byte
    // grant: a WIDE channel would run on past the card's data and overrun it.
    Rig r;
    r.on();
    r.card_of(0, WIDE_SD);
    r.card.fifo = {0x11, 0x22, 0x33, 0x44};
    r.channel(0, 0x5000, 8, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 2);                     // takeover, poll, two words
    CHECK_EQ(r.cpu_cycle(), 0u);                         // the card has let go
    CHECK(r.card.widths == (std::vector<int>{2, 2}));
    CHECK(r.card.tcs == (std::vector<bool>{false, false}));
    CHECK_EQ(r.at(0, DmaController::COUNT), 4);
    CHECK_EQ(r.at(0, DmaController::CTRL), DmaController::ENABLE); // still armed
    CHECK_EQ(r.bus.peek(STATUS), 0x00);
    CHECK_EQ(r.ram.peek(0x5004), 0x00);                  // and no more

    r.card.fifo = {0x55, 0x66, 0x77, 0x88};              // the card asks again: the rest, to TC
    CHECK_EQ(r.cpu_cycle(), 2u + 2);
    CHECK(r.card.widths == (std::vector<int>{2, 2, 2, 2}));
    CHECK(r.card.tcs == (std::vector<bool>{false, false, false, true}));
    for (uint32_t i = 0; i < 8; ++i)
        CHECK_EQ(r.ram.peek(0x5000 + i), static_cast<uint8_t>(0x11 * (i + 1)));
    CHECK_EQ(r.bus.peek(STATUS), 0x01);
}

TEST(dec_and_hold_move_bytes_under_wide)
{
    // B0 review round 1's Q10: WIDE moves bytes with DEC or HOLD. Must fail if WIDE is honoured under DEC (the
    // pairs reversed) or HOLD (every other byte of a fill taken from the byte after the source).
    auto copy = [](uint8_t card, uint8_t mode, uint32_t src, uint32_t dest, uint32_t n, Ram &out) {
        Rig r;
        fill(r.ram, 0x1000, 0x40, 9);
        r.on();
        r.card_of(3, card);
        r.channel(3, src, n, static_cast<uint8_t>(DmaController::MEM_TO_MEM | mode), dest);
        r.arm(3, DmaController::ENABLE | DmaController::REQ);
        const unsigned cycles = r.cpu_cycle();
        for (uint32_t i = 0; i < 0x10000; ++i)
            out.write(i, r.ram.peek(i));
        return cycles;
    };
    Ram plain{0x10000}, wide{0x10000};
    CHECK_EQ(copy(DmaController::CARD_NONE, DmaController::DEC, 0x101F, 0x201F, 16, plain), 1u + 2 * 16);
    CHECK_EQ(copy(WIDE_NONE, DmaController::DEC, 0x101F, 0x201F, 16, wide), 1u + 2 * 16);
    size_t d = 0;
    for (uint32_t i = 0; i < 0x40; ++i)
        d += plain.peek(0x2000 + i) != wide.peek(0x2000 + i);
    CHECK_EQ(d, size_t{0});
    CHECK_EQ(wide.peek(0x2010), plain.peek(0x1010));     // the bytes where they belong
    CHECK_EQ(wide.peek(0x201F), plain.peek(0x101F));
    CHECK_EQ(wide.peek(0x200F), 0x00);                   // and none past the count

    CHECK_EQ(copy(WIDE_NONE, DmaController::HOLD, 0x1000, 0x3000, 16, wide), 1u + 2 * 16); // a fill
    for (uint32_t i = 0; i < 16; ++i)
        CHECK_EQ(wide.peek(0x3000 + i), wide.peek(0x1000));

    Rig r;                                               // a fly-by with DEC, and one with HOLD
    r.on();
    r.card_of(0, WIDE_SD);
    r.card.fifo = {1, 2, 3, 4};
    r.channel(0, 0x5008, 4, DmaController::DEMAND | DmaController::TO_MEMORY | DmaController::DEC);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 4);
    CHECK(r.card.widths == (std::vector<int>{1, 1, 1, 1}));
    CHECK_EQ(r.ram.peek(0x5008), 1);
    CHECK_EQ(r.ram.peek(0x5005), 4);
    r.card.widths.clear();
    r.card.fifo = {7, 8, 9, 10};
    r.channel(0, 0x5100, 4, DmaController::DEMAND | DmaController::TO_MEMORY | DmaController::HOLD);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 4);
    CHECK(r.card.widths == (std::vector<int>{1, 1, 1, 1}));
    CHECK_EQ(r.ram.peek(0x5100), 10);                    // the last byte held there
    CHECK_EQ(r.ram.peek(0x5101), 0x00);
}

TEST(memory_to_memory_parity_decides_the_width)
{
    // The latch keeps each byte on its lane, so a word moves only between addresses of one parity. Must fail with
    // the parity check dropped: a latch pairing the source's bytes on the wrong destination lanes, a shifted copy.
    auto copy = [](uint32_t src, uint32_t dest, unsigned want) {
        Rig r;
        fill(r.ram, 0x1000, 0x40, 3);
        r.on();
        r.card_of(3, WIDE_NONE);
        r.channel(3, src, 16, DmaController::MEM_TO_MEM, dest);
        r.arm(3, DmaController::ENABLE | DmaController::REQ);
        CHECK_EQ(r.cpu_cycle(), want);
        CHECK_EQ(differ(r.ram, src, dest, 16), size_t{0});
        CHECK_EQ(r.ram.peek(dest - 1), 0x00);
        CHECK_EQ(r.ram.peek(dest + 16), 0x00);
    };
    copy(0x1000, 0x2000, 1 + 2 * 8);         // even to even: 8 words
    copy(0x1001, 0x2001, 1 + 2 * (1 + 7 + 1)); // odd to odd: a byte, 7 words, a byte
    copy(0x1000, 0x2001, 1 + 2 * 16);        // even to odd: bytes
    copy(0x1001, 0x2000, 1 + 2 * 16);        // odd to even: bytes
}

TEST(wide_steps_count_by_2_and_addr_and_dest_by_2)
{
    // BURST 0, one transfer a take: COUNT down 2, ADDR and DEST up 2 a word; $FFFFFE + 2 wraps to 0; AUTO
    // reloads and its IEN bit pulls the line at the terminal count. Must fail with step() by 1 under WIDE (every
    // other byte written twice), or the wrap at $FFFFFF.
    Rig r;
    Ram top{0x10000};
    r.bus.map({0xFF0000, 0xFFFFFF, &top});
    fill(r.ram, 0x1000, 6, 1);
    r.on(0x01);                                          // master on, BURST 0
    r.card_of(3, WIDE_NONE);
    r.channel(3, 0x1000, 6, DmaController::MEM_TO_MEM | DmaController::AUTO, 0x2000);
    r.ien(0x08);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    for (unsigned take = 1; take <= 3; ++take)
    {
        CHECK_EQ(r.cpu_cycle(), 3u);                     // takeover, a word's read and write
        if (take < 3)
        {
            CHECK_EQ(r.dma.peek_channel(3, DmaController::COUNT), 6 - 2 * take);
            CHECK_EQ(r.dma.peek_channel(3, DmaController::ADDR), 2 * take);         // $1000 + 2 x take, low byte
            CHECK_EQ(r.dma.peek_channel(3, DmaController::DEST), 2 * take);
            CHECK_EQ(r.dma.peek_channel(3, DmaController::ADDR + 1), 0x10);
            CHECK(!r.bus.irq());
        }
    }
    CHECK_EQ(differ(r.ram, 0x1000, 0x2000, 6), size_t{0});
    CHECK_EQ(r.bus.peek(STATUS), 0x08);
    CHECK(r.bus.irq());                                  // IEN's bit at the terminal count
    CHECK_EQ(r.dma.peek_channel(3, DmaController::COUNT), 6);                       // AUTO reloaded
    CHECK_EQ(r.dma.peek_channel(3, DmaController::ADDR), 0x00);
    CHECK_EQ(r.dma.peek_channel(3, DmaController::DEST), 0x00);
    CHECK_EQ(r.dma.peek_channel(3, DmaController::CTRL), DmaController::ENABLE);    // still armed

    top.write(0xFFFE, 0xC1);
    top.write(0xFFFF, 0xC2);
    r.ram.write(0x0000, 0xC3);
    r.ram.write(0x0001, 0xC4);
    r.channel(3, 0xFFFFFE, 4, DmaController::MEM_TO_MEM, 0x3000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.dma.peek_channel(3, DmaController::ADDR + 2), 0x00); // wrapped: $000000
    CHECK_EQ(r.dma.peek_channel(3, DmaController::ADDR), 0x00);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.ram.peek(0x3000), 0xC1);
    CHECK_EQ(r.ram.peek(0x3001), 0xC2);
    CHECK_EQ(r.ram.peek(0x3002), 0xC3);
    CHECK_EQ(r.ram.peek(0x3003), 0xC4);
}

TEST(a_byte_only_card_on_a_wide_channel_floats_the_odd_bytes)
{
    // The documented misuse (hw/design.md, "16-bit transfers"): WIDE on a channel whose card has D0-D7 only. Each
    // word grant is one access of its register; D8-D15 float to memory and the odd bytes from memory are lost.
    // Must fail if the default word hooks moved two bytes, hiding the misuse.
    Rig r;
    r.card.words = false;
    r.on();
    r.card_of(0, WIDE_SD);
    r.card.fifo = {0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38};
    r.channel(0, 0x5000, 8, DmaController::DEMAND | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 4);
    for (uint32_t i = 0; i < 4; ++i)
    {
        CHECK_EQ(r.ram.peek(0x5000 + 2 * i), static_cast<uint8_t>(0x31 + i));
        CHECK_EQ(r.ram.peek(0x5001 + 2 * i), 0xFF);
    }
    CHECK_EQ(r.card.fifo.size(), size_t{4});             // half the card's bytes still there
    CHECK(r.card.tcs.back());

    fill(r.ram, 0x6000, 8, 0);
    r.card.want = 1;
    r.channel(0, 0x6000, 8, DmaController::DEMAND | DmaController::TO_CARD);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 2u + 4);
    REQUIRE(r.card.sent.size() == 4u);
    for (uint32_t i = 0; i < 4; ++i)
        CHECK_EQ(r.card.sent[i], r.ram.peek(0x6000 + 2 * i)); // the even bytes only
}

TEST(single_mode_under_wide_is_3_cycles_a_word)
{
    // The takeover, the poll, the word. Must fail if the word is split into two grants (5 or 6 cycles).
    Rig r;
    r.on();
    r.card_of(0, WIDE_SD);
    r.card.fifo = {0x41, 0x42, 0x43, 0x44};
    r.channel(0, 0x5000, 4, DmaController::SINGLE | DmaController::TO_MEMORY);
    r.arm(0);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK_EQ(r.ram.peek(0x5000), 0x41);
    CHECK_EQ(r.ram.peek(0x5001), 0x42);
    CHECK_EQ(r.dma.peek_channel(0, DmaController::COUNT), 2);
    CHECK_EQ(r.cpu_cycle(), 3u);
    CHECK(r.card.widths == (std::vector<int>{2, 2}));
    CHECK_EQ(r.bus.peek(STATUS), 0x01);
}

TEST(burst_counts_transfers_under_wide)
{
    // The owner's Q1: BURST counts transfers, a byte or a word, so the CPU's longest wait is the same number of
    // cycles with or without WIDE. Must fail with the bytes counted (moved += width).
    for (const unsigned burst : {0u, 1u})
    {
        Rig r;
        fill(r.ram, 0x1000, 8, 2);
        r.on(static_cast<uint8_t>(burst << 4 | DmaController::MASTER_ENABLE));
        r.card_of(3, WIDE_NONE);
        r.channel(3, 0x1000, 8, DmaController::MEM_TO_MEM, 0x2000);
        r.arm(3, DmaController::ENABLE | DmaController::REQ);
        const unsigned words = 1u << burst;              // a take: 2^BURST words
        for (unsigned take = 0; take < 4 / words; ++take)
            CHECK_EQ(r.cpu_cycle(), 1u + 2 * words);     // the CPU gets its cycle between
        CHECK_EQ(r.cpu_cycle(), 0u);                     // done
        CHECK_EQ(differ(r.ram, 0x1000, 0x2000, 8), size_t{0});
    }
}

TEST(the_observer_sees_one_cycle_per_word)
{
    // An emulator-model check, as test_decoder's: the Console card on the board sees one bus cycle a word (the
    // owner's Q7), so the observer must too. Must fail if the decoder reports each byte (32).
    struct Watch : CycleObserver
    {
        void on_cycle(const BusCycle &c) override { seen.push_back(c); }
        std::vector<BusCycle> seen;
    };
    Rig r;
    Watch watch;
    r.bus.set_dma_observer(&watch);
    fill(r.ram, 0x1000, 16, 4);
    r.on();
    r.card_of(3, WIDE_NONE);
    r.channel(3, 0x1000, 16, DmaController::MEM_TO_MEM, 0x2000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 16);
    REQUIRE(watch.seen.size() == 16u);
    unsigned reads = 0, writes = 0;
    for (size_t i = 0; i < watch.seen.size(); ++i)
    {
        const BusCycle &c = watch.seen[i];
        CHECK(c.word);
        CHECK_EQ(c.addr & 1, 0);
        CHECK_EQ(c.addr, (c.write ? 0x2000u : 0x1000u) + 2 * (i / 2));
        CHECK_EQ(c.data, r.ram.peek(c.addr));
        CHECK_EQ(c.data_high, r.ram.peek(c.addr + 1u));
        (c.write ? writes : reads) += 1;
    }
    CHECK_EQ(reads, 8u);
    CHECK_EQ(writes, 8u);
}

TEST(wide_with_no_card_floats_ffff_a_word)
{
    // A block started by REQ on a channel serving no card moves the floating bus: $FF on both lanes, a word a
    // cycle. Must fail with the float driven on D0-D7 only.
    Rig r;
    r.on();
    r.card_of(3, WIDE_NONE);
    r.channel(3, 0x6000, 8, DmaController::BLOCK | DmaController::TO_MEMORY);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    CHECK_EQ(r.cpu_cycle(), 1u + 4);
    for (uint32_t i = 0; i < 8; ++i)
        CHECK_EQ(r.ram.peek(0x6000 + i), 0xFF);
    CHECK_EQ(r.ram.peek(0x6008), 0x00);
    CHECK_EQ(r.bus.peek(STATUS), 0x08);
}

/// 6502 code sets up channel 3 to copy 64 KB from physical $20000 to $30000
/// with an interrupt at the end, on the machine's controller (revision 3): it
/// writes `control` to CONTROL, then `card` to CARD if it is given (the default
/// writes nothing), then IEN (channel 3's bit), then channel 3's block at $C430,
/// then waits in WAI until the interrupt wakes it. `woke` = the cycle it woke on
/// (0: never).
static void copy_64k_on_the_backplane(uint8_t control, uint64_t &woke, int card = -1)
{
    std::string error;
    auto m = Machine::build("cpu w65c02s\n"
                            "northbridge backplane bootsel\n"
                            "ram 00000-FFFFF name=ram\n"
                            "dma 400-47F space=io name=dma irq\n",
                            "dma.machine", {}, error);
    if (!m)
        std::printf("  %s\n", error.c_str());
    REQUIRE(m != nullptr);
    Decoder &bus = m->bus();
    Device *ram = m->find("ram");
    REQUIRE(ram != nullptr);
    for (uint32_t i = 0; i < 0x10000; ++i)
        ram->write(0x20000 + i, static_cast<uint8_t>(i * 7));
    std::vector<uint8_t> prog = {
        0xA9, control, 0x8D, 0x7E, 0xC4, // LDA #control; STA CONTROL
    };
    if (card >= 0) // LDA #card; STA CARD
        prog.insert(prog.end(), {0xA9, static_cast<uint8_t>(card), 0x8D, 0x3C, 0xC4});
    prog.insert(prog.end(), {
        0xA9, 0x08, 0x8D, 0x1D, 0xC4, // LDA #$08; STA IEN         channel 3's terminal count interrupts
        0xA9, 0x00, 0x8D, 0x30, 0xC4, // LDA #$00; STA ADDR lo
        0x8D, 0x31, 0xC4,             //           STA ADDR mid
        0xA9, 0x02, 0x8D, 0x32, 0xC4, // LDA #$02; STA ADDR hi     source $20000
        0xA9, 0x00, 0x8D, 0x38, 0xC4, // LDA #$00; STA DEST lo
        0x8D, 0x39, 0xC4,             //           STA DEST mid
        0xA9, 0x03, 0x8D, 0x3A, 0xC4, // LDA #$03; STA DEST hi     dest $30000
        0xA9, 0x00, 0x8D, 0x34, 0xC4, // LDA #$00; STA COUNT lo
        0x8D, 0x35, 0xC4,             //           STA COUNT hi    0 = 65,536
        0xA9, 0x08, 0x8D, 0x36, 0xC4, // LDA #$08; STA MODE        memory to memory
        0xA9, 0x03, 0x8D, 0x37, 0xC4, // LDA #$03; STA CTRL        ENABLE + REQ

        0xCB,                         // WAI
        0xAD, 0x89, 0xC6,             // LDA IRQH: bit 0 low = the DMA (module 8)
        0x85, 0x10,                   // STA $10
        0xDB,                         // STP
    });
    for (size_t i = 0; i < prog.size(); ++i)
        bus.poke(static_cast<uint16_t>(0x0200 + i), prog[i]);
    bus.reset();
    Cpu6502 cpu(bus, Cpu6502::Model::W65C02S);
    Registers regs;
    regs.pc = 0x0200;
    regs.p = 0x24;                    // I set: the IRQ only ends the WAI
    cpu.set_regs(regs);
    woke = 0;
    for (int i = 0; i < 1'000'000 && cpu.state() != Cpu6502::State::Stopped; ++i)
    {
        cpu.step();
        if (bus.irq())
        {
            if (!woke)
                woke = cpu.cycles();
            cpu.irq();
        }
    }
    REQUIRE(cpu.state() == Cpu6502::State::Stopped);
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x10000; ++i)
        differ += ram->peek(0x30000 + i) != static_cast<uint8_t>(i * 7);
    CHECK_EQ(differ, size_t{0});
    CHECK_EQ(bus.peek(0x0010), 0xFE);  // IRQH: only bit 0 low
    CHECK_EQ(bus.now(), cpu.cycles()); // the CPU's clock counted every DMA cycle
}

TEST(a_64k_copy_on_the_backplane_takes_18_ms_and_interrupts)
{
    // No burst limit: it all goes on the WAI's opcode fetch. 1 cycle to take
    // the bus + 2 a byte = 131,073 cycles, 18.3 ms at 7.16 MHz.
    uint64_t woke = 0;
    copy_64k_on_the_backplane(0x71, woke);
    CHECK(woke > 131073 && woke < 131073 + 200);
}

TEST(a_one_byte_burst_copy_runs_while_the_cpu_waits)
{
    // BURST 0: a byte per take, so after the WAI the copy runs on the idle
    // cycles: 3 stolen (take + read + write) + the idle cycle = 4 a byte.
    uint64_t woke = 0;
    copy_64k_on_the_backplane(0x01, woke);
    CHECK(woke > 4 * 65536 - 200 && woke < 4 * 65536 + 200);
}

TEST(a_wide_64k_copy_on_the_backplane_takes_9_ms)
{
    // As the 18 ms copy, with CARD $18 (WIDE, no module) on channel 3: 1 cycle to take the bus + 2 a word =
    // 65,537 cycles, 9.15 ms at 7.16 MHz, the data identical and IRQH $FE (the helper checks both). Must fail with
    // WIDE ignored (131,073).
    uint64_t woke = 0;
    copy_64k_on_the_backplane(0x71, woke, DmaController::WIDE | DmaController::CARD_NONE);
    std::printf("  the WIDE 64 KB copy woke the CPU at cycle %llu\n", static_cast<unsigned long long>(woke));
    CHECK(woke > 65537 && woke < 65537 + 200);
}

// Revision 5, the dual-816 card's (ooe-6502 issue 112): the CPU runs while the controller works, and waits only for
// the backplane while a burst holds it.

namespace
{
    constexpr uint32_t DMA5 = 0xF88000; ///< the controller's block on the OO-2

    /// The dual-816 card (north bridge revision 6 with DMA revision 5), a 65816, its RAM from bank 0 (the boot shadow
    /// off) and the RAM under the top megabyte.
    std::unique_ptr<Machine> dual816(const std::string &extra = "")
    {
        std::string error;
        auto m = Machine::build("cpu w65c816s\nnorthbridge oo2 rev=6 bootsel\nclock master hz=6300000000/22\n"
                                "clock osc ticks=20\nclock cpu ticks=28\nclock apple ticks=280 long=320/65\n"
                                "ram 000000-1FFFFF name=ram0\nram E00000-FFFFFF name=ram7 topram\n"
                                "dma 8000-807F space=io name=dma irq rev=5\n" +
                                    extra,
                                "dual816.machine", {}, error);
        if (!m)
            std::printf("  %s\n", error.c_str());
        return m;
    }

    /// A card whose register reads how many bytes its FIFO still holds.
    struct FifoCard : Card
    {
        uint8_t read(uint32_t) override { return static_cast<uint8_t>(fifo.size()); }
        uint8_t peek(uint32_t) const override { return static_cast<uint8_t>(fifo.size()); }
    };
} // namespace

TEST(dma5_cpu_runs_during_copy)
{
    // A 64 KB copy, RAM to RAM with WIDE, while the 65816 counts in a loop until STATUS shows the copy's terminal
    // count. Guards the CPU being stopped by mistake: revision 4 would hold it for the whole copy, and the count
    // would never move.
    auto m = dual816();
    REQUIRE(m != nullptr);
    Decoder &bus = m->bus();
    Device *ram = m->find("ram0");
    auto *dma = m->find<DmaController>();
    REQUIRE(ram != nullptr);
    REQUIRE(dma != nullptr);
    CHECK_EQ(dma->peek(DmaController::ID_REG), DmaController::ID_V5);
    for (uint32_t i = 0; i < 0x10000; ++i)
        ram->write(0x20000 + i, static_cast<uint8_t>(i * 7 + 3));
    auto sta = [](uint8_t value, uint32_t reg) {
        const uint32_t at = DMA5 + 0x30 + reg; // channel 3's block
        return std::vector<uint8_t>{0xA9, value, 0x8F, static_cast<uint8_t>(at), static_cast<uint8_t>(at >> 8),
                                    static_cast<uint8_t>(at >> 16)}; // LDA #value; STA long
    };
    std::vector<uint8_t> prog;
    auto add = [&](const std::vector<uint8_t> &code) { prog.insert(prog.end(), code.begin(), code.end()); };
    add({0xA9, 0x71, 0x8F, 0x7E, 0x80, 0xF8}); // CONTROL: on, no burst limit
    add(sta(DmaController::WIDE | DmaController::CARD_NONE, DmaController::CARD));
    add(sta(0x00, DmaController::ADDR));
    add(sta(0x00, DmaController::ADDR + 1));
    add(sta(0x02, DmaController::ADDR + 2)); // from $020000
    add(sta(0x00, DmaController::DEST));
    add(sta(0x00, DmaController::DEST + 1));
    add(sta(0x03, DmaController::DEST + 2)); // to $030000
    add(sta(0x00, DmaController::COUNT));
    add(sta(0x00, DmaController::COUNT + 1)); // 65,536
    add(sta(DmaController::MEM_TO_MEM, DmaController::MODE));
    add(sta(DmaController::ENABLE | DmaController::REQ, DmaController::CTRL));
    add({0xA2, 0x00, 0xA0, 0x00}); // LDX #0; LDY #0
    const size_t loop = prog.size();
    add({0xE8, 0xD0, 0x01, 0xC8});             // loop: INX; BNE +1; INY
    add({0xAF, 0x0D, 0x80, 0xF8, 0x29, 0x08}); // LDA STATUS (long); AND #$08
    add({0xF0, static_cast<uint8_t>(loop - (prog.size() + 2))}); // BEQ loop
    add({0x86, 0x10, 0x84, 0x11, 0xDB});       // STX $10; STY $11; STP
    for (size_t i = 0; i < prog.size(); ++i)
        ram->write(static_cast<uint32_t>(0x0200 + i), prog[i]);

    bus.reset();
    Cpu65816 cpu(bus);
    Registers816 regs;
    regs.pc = 0x0200;
    cpu.set_regs(regs);
    const uint64_t stolen = bus.stolen_cycles();
    for (int i = 0; i < 1'000'000 && cpu.state() != Cpu65816::State::Stopped; ++i)
        cpu.step();
    REQUIRE(cpu.state() == Cpu65816::State::Stopped);
    const unsigned count = static_cast<unsigned>(ram->peek(0x10) | ram->peek(0x11) << 8);
    std::printf("  the loop counted %u during the copy; %llu cycles in all\n", count,
                static_cast<unsigned long long>(cpu.cycles()));
    CHECK(count > 1);                          // the CPU ran while the copy did
    CHECK_EQ(bus.stolen_cycles() - stolen, 0u); // and was never held: RAM to RAM uses no backplane
    size_t differ = 0;
    for (uint32_t i = 0; i < 0x10000; ++i)
        differ += ram->peek(0x30000 + i) != static_cast<uint8_t>(i * 7 + 3);
    CHECK_EQ(differ, size_t{0});
    CHECK_EQ(dma->peek(DmaController::STATUS), 0x08);
}

namespace
{
    /// The dual-816 card with a FifoCard on module 7 holding 16 bytes, and channel 0 armed for its demand transfer
    /// to $004000 with BURST 2: four transfers a burst.
    struct BurstRig
    {
        BurstRig()
        {
            m = dual816();
            if (!m)
                return;
            ram = m->find("ram0");
            dma = m->find<DmaController>();
            if (!ram || !dma || !bus().map({bus_address(Space::Io, 0x7000), bus_address(Space::Io, 0x7003), &card,
                                            0x7, false, 0, Dreq::Wired}))
                return;
            bus().reset();
            ok = true;
        }
        Decoder &bus() { return m->bus(); }
        void arm()
        {
            for (uint8_t i = 0; i < 16; ++i)
                card.fifo.push_back(static_cast<uint8_t>(0x40 + i));
            set(DmaController::CONTROL, 0x21, 1); // on, BURST 2
            set(DmaController::ADDR, 0x004000, 3);
            set(DmaController::COUNT, 16, 2);
            set(DmaController::MODE, DmaController::DEMAND | DmaController::TO_MEMORY, 1);
            set(DmaController::CTRL, DmaController::ENABLE, 1); // channel 0 serves module 7 from /RESET
        }
        void set(uint32_t reg, uint32_t value, unsigned bytes)
        {
            for (unsigned i = 0; i < bytes; ++i)
                dma->write(reg + i, static_cast<uint8_t>(value >> (8 * i)));
        }
        /// A 65816 data read at `addr`: @return its cycles, the byte in `v`
        uint64_t cycles(uint32_t addr, uint8_t &v)
        {
            const uint64_t t0 = bus().now();
            v = bus().read_cycle(addr, BusCycle::STATUS_VDA | BusCycle::STATUS_65816);
            return bus().now() - t0;
        }
        /// The CPU's RAM cycles until the transfer's terminal count, each checked to take one cycle; then every byte
        /// in place.
        void finish()
        {
            uint8_t v = 0;
            for (int i = 0; i < 64 && (dma->peek(DmaController::STATUS) & 0x01) == 0; ++i)
                CHECK_EQ(cycles(0x000102, v), 1u);
            CHECK_EQ(dma->peek(DmaController::STATUS), 0x01);
            CHECK(card.fifo.empty());
            for (uint32_t i = 0; i < 16; ++i)
                CHECK_EQ(ram->peek(0x4000 + i), static_cast<uint8_t>(0x40 + i));
        }

        std::unique_ptr<Machine> m;
        Device *ram{nullptr};
        DmaController *dma{nullptr};
        FifoCard card;
        bool ok{false};
    };
} // namespace

// The most a CPU's cycle waits for one burst of the rigs' channel (BURST 2): its four fly-by cycles, and the takeover
// cycle and poll before them. A bound from the design's "BURST limits the wait", not a measured count.
constexpr uint64_t BURST_BOUND = 4 + 2;

TEST(dma5_io_read_during_burst)
{
    // A card's demand transfer of 16 bytes with BURST 2 (four transfers a burst), and the CPU's I/O read of the
    // card's register while the first burst holds the backplane. Guards two users on the backplane: the read waits
    // for the burst's end, then reads the card as the burst left it (12 bytes still to go), and the transfer goes on
    // after it to the end, every byte in place. The CPU's RAM cycles never wait. And BURST bounds the wait: no more
    // than a burst's cycles past the read's own, so a CPU made to wait twice (by the controller and again by the
    // queue) fails.
    BurstRig r;
    REQUIRE(r.ok);
    uint8_t v = 0;
    const uint64_t free = r.cycles(0xF87000, v); // the read on a free backplane, before the transfer is armed
    r.arm();
    CHECK_EQ(r.cycles(0x000100, v), 1u); // the controller asks; the CPU's RAM goes on
    CHECK_EQ(r.cycles(0x000101, v), 1u);
    const uint64_t io = r.cycles(0xF87000, v);
    std::printf("  the I/O read took %llu cycles during the burst, %llu on a free backplane\n",
                static_cast<unsigned long long>(io), static_cast<unsigned long long>(free));
    CHECK(io > free);                      // it waited for the burst
    CHECK(io <= free + BURST_BOUND);       // once, and no longer than a burst
    CHECK_EQ(v, 12);  // and read the card after the burst's four transfers, before the next burst
    r.finish();
}

TEST(dma5_poll_during_burst)
{
    // As dma5_io_read_during_burst, with the CPU reading the live interrupt poll (the bridge's IRQH) while the first
    // burst holds the backplane. The poll's read makes no backplane cycle of its own, but waits for what is queued,
    // the burst included, as a backplane read does (a fly-by can clear a card's request). Guards that wait: it ends
    // at the burst's end, the card still holding 12 bytes after the read, and no later than a burst's cycles past the
    // read's own, so a double wait fails.
    BurstRig r;
    REQUIRE(r.ok);
    constexpr uint32_t IRQH = 0xF8D000 + 0x09;
    uint8_t v = 0;
    const uint64_t free = r.cycles(IRQH, v); // the poll on a free backplane
    r.arm();
    CHECK_EQ(r.cycles(0x000100, v), 1u);
    CHECK_EQ(r.cycles(0x000101, v), 1u);
    const uint64_t poll = r.cycles(IRQH, v);
    std::printf("  the poll took %llu cycles during the burst, %llu on a free backplane\n",
                static_cast<unsigned long long>(poll), static_cast<unsigned long long>(free));
    CHECK(poll > free);                    // it waited for the burst
    CHECK(poll <= free + BURST_BOUND);     // once, and no longer than a burst
    CHECK_EQ(r.card.fifo.size(), size_t{12}); // which ended at its four transfers
    r.finish();
}

int main()
{
    return run_all();
}
