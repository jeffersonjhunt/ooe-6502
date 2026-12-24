/**
 * @file test_serial_card.cpp
 * @brief The serial card (serial_card.h): its block, ID, INTSTAT, DMA streams, AUTOSTROBE and /WAIT.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * On a machine of its own: the north bridge, 1 MB of RAM, the DMA controller, the card and its VIA on module 6,
 * as backplane.machine has them. Time passes by CPU read cycles at $0000 (RAM), which the DMA controller takes
 * the bus before, as a running CPU's would.
 */

#include "harness.h"

#include "dma_controller.h"
#include "machine.h"
#include "serial_card.h"
#include "via6522.h"

#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    using U = UartChannel;
    constexpr uint16_t CARD = 0xC300, DMA = 0xC400, VIA = 0xC340;

    struct Rig
    {
        Rig()
        {
            std::string error;
            m = Machine::build("northbridge backplane\n"
                               "ram 00000-FFFFF\n"
                               "dma 400-47F space=io name=dma irq\n"
                               "serial 300-37F space=io name=serial irq drq\n"
                               "via6522 340-34F space=io name=via irq\n",
                               "serial.machine", {}, error);
            if (!m)
                std::printf("  %s\n", error.c_str());
            else
                m->bus().reset();
        }
        Decoder &bus() { return m->bus(); }
        SerialCard &card() { return *m->find<SerialCard>(); }
        void w(uint16_t a, uint8_t v) { bus().write(a, v); }
        uint8_t r(uint16_t a) { return bus().read(a); }
        /// The CPU's cycles in `units` of the UART's time (U::UNITS_PER_TICK a master tick), to the nearest: the
        /// machine's `clock cpu` ticks a cycle (35 at 8.18 MHz).
        unsigned cycles_of_units(uint64_t units) const
        {
            const timebase::Rational t = m->clock("cpu")->ticks_per_cycle();
            const uint64_t per = U::UNITS_PER_TICK * t.num; // units a cycle, times t.den
            return static_cast<unsigned>((units * t.den + per / 2) / per);
        }
        /// `n` CPU cycles.
        void run(unsigned n)
        {
            for (unsigned i = 0; i < n; ++i)
                bus().read(0x0000);
        }
        /// CPU cycles until `done()` holds, at most `limit`: past that a failure, said. Each check sees the devices
        /// caught up to the cycle. @return whether it held
        template <typename P>
        bool run_until(P done, unsigned limit, const char *what)
        {
            for (unsigned n = 0; bus().sync(), !done(); ++n)
            {
                if (n == limit)
                {
                    std::printf("  run_until: no %s in %u cycles\n", what, limit);
                    return false;
                }
                bus().read(0x0000);
            }
            return true;
        }
        /// COM `port` (0, 1) at 19,200 8-N-1, the FIFOs on at `fcr`, MCR `mcr`.
        void line(unsigned port, uint8_t fcr, uint8_t mcr)
        {
            const uint16_t b = static_cast<uint16_t>(CARD + 8 * port);
            w(b + U::LCR, U::LCR_DLAB);
            w(b + U::DLL, 6);
            w(b + U::DLM, 0);
            w(b + U::LCR, 0x03);
            w(b + U::FCR, fcr);
            w(b + U::MCR, mcr);
        }
        /// DMA channel 3: `addr`, `count`, `mode`, serving module 6; the controller on.
        void channel3(uint32_t addr, uint16_t count, uint8_t mode)
        {
            const uint16_t b = DMA + 3 * DmaController::BLOCK_SIZE;
            for (unsigned i = 0; i < 3; ++i)
                w(static_cast<uint16_t>(b + DmaController::ADDR + i), static_cast<uint8_t>(addr >> (8 * i)));
            w(b + DmaController::COUNT, static_cast<uint8_t>(count));
            w(b + DmaController::COUNT + 1, static_cast<uint8_t>(count >> 8));
            w(b + DmaController::MODE, mode);
            w(b + DmaController::CARD, SerialCard::MODULE);
            w(b + DmaController::CTRL, DmaController::ENABLE);
            w(DMA + DmaController::CONTROL, DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE);
        }
        std::unique_ptr<Machine> m;
    };
} // namespace

TEST(the_card_answers_its_id_at_c37f)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    CHECK_EQ(r.r(0xC37F), 0x61);
    CHECK_EQ(r.bus().peek(0xC37F), SerialCard::ID);
}

TEST(offsets_the_card_doesn_t_decode_read_ff)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    r.line(0, U::FCR_ENABLE, U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2);
    r.w(CARD + U::SCR, 0x00);
    bool all = true;
    for (unsigned o = 0x13; o < 0x20; ++o)
        all = all && r.r(static_cast<uint16_t>(CARD + o)) == 0xFF;
    for (unsigned o = 0x25; o < 0x40; ++o)
        all = all && r.r(static_cast<uint16_t>(CARD + o)) == 0xFF;
    for (unsigned o = 0x50; o < 0x7F; ++o)
        all = all && r.r(static_cast<uint16_t>(CARD + o)) == 0xFF;
    CHECK(all);
    r.w(CARD + 0x17, 0x12); // ignored: COM1's SCR untouched
    CHECK_EQ(r.r(CARD + U::SCR), 0x00);
    // The VIA's line answers its 16 bytes.
    r.w(VIA + 2, 0x5A);
    CHECK_EQ(r.m->find_as<Via6522>("via")->ddr(Via6522::Port::B), 0x5A);
}

TEST(intstat_says_which_part_is_interrupting_the_via_included)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    const uint16_t intstat = CARD + SerialCard::INTSTAT;
    CHECK_EQ(r.r(intstat), 0x00);
    r.line(0, U::FCR_ENABLE, U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2);
    r.line(1, U::FCR_ENABLE, U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2);
    r.w(CARD + U::IER, U::IER_DATA);
    r.w(CARD + 8 + U::IER, U::IER_DATA);
    r.card().com(0).receive('a');
    CHECK_EQ(r.r(intstat), SerialCard::INT_COM1);
    CHECK(r.card().irq());
    r.card().com(1).receive('b');
    CHECK_EQ(r.r(intstat), SerialCard::INT_COM1 | SerialCard::INT_COM2);
    r.r(CARD + U::RBR);
    CHECK_EQ(r.r(intstat), SerialCard::INT_COM2);
    r.r(CARD + 8 + U::RBR);
    std::vector<uint8_t> printed;
    r.card().lpt().attach([&](uint8_t b) { printed.push_back(b); }, 50 * Timeline::DEFAULT_TICKS, 10 * Timeline::DEFAULT_TICKS); // master ticks: 50 and 10 cycles
    r.w(CARD + 0x10, 'P');
    r.w(CARD + 0x12, ParallelPort::CTRL_INIT | ParallelPort::CTRL_IRQEN | ParallelPort::CTRL_STROBE);
    r.w(CARD + 0x12, ParallelPort::CTRL_INIT | ParallelPort::CTRL_IRQEN);
    REQUIRE(r.run_until([&] { return r.bus().peek(intstat) & SerialCard::INT_LPT; }, 10'000, "printer's ACK"));
    CHECK_EQ(r.r(intstat), SerialCard::INT_LPT);
    r.r(CARD + 0x11); // the status read clears the ACK interrupt
    CHECK_EQ(r.r(intstat), 0x00);
    CHECK(!r.card().irq());
    // The VIA's timer 2, 20 cycles, its interrupt on: INTSTAT's bit 3, through the link Machine::build makes.
    r.w(VIA + 0xE, 0x80 | Via6522::IRQ_T2);
    r.w(VIA + 8, 20);
    r.w(VIA + 9, 0);
    // a running CPU's check each instruction, which brings the VIA up to now
    REQUIRE(r.run_until([&] { return r.bus().irq(); }, 10'000, "VIA's timer 2"));
    CHECK_EQ(r.r(intstat), SerialCard::INT_VIA);
    CHECK(!r.card().irq()); // the VIA pulls IRQL bit 6 on its own line
}

TEST(dma_moves_the_stream_dmastream_picks_from_com1_s_receive_into_an_auto_ring)
{
    // Channel 3, CARD 6, demand, AUTO over 16 bytes at $5000: stream 0 (DMASEL1) is COM1's receive, stream 1
    // (DMASEL3) COM2's. DMA mode 1, trigger 1. With DMASTREAM 0 only COM1's bytes move; set to 1, COM2's do.
    Rig r;
    REQUIRE(r.m != nullptr);
    r.line(0, U::FCR_ENABLE | U::FCR_DMA, U::MCR_DTR | U::MCR_RTS);
    r.line(1, U::FCR_ENABLE | U::FCR_DMA, U::MCR_DTR | U::MCR_RTS);
    r.w(CARD + SerialCard::DMASEL1, SerialCard::SRC_COM1_RX);
    r.w(CARD + SerialCard::DMASEL3, SerialCard::SRC_COM2_RX);
    r.w(CARD + SerialCard::DMASTREAM, 0);
    r.channel3(0x5000, 16, DmaController::DEMAND | DmaController::TO_MEMORY | DmaController::AUTO);
    for (unsigned i = 0; i < 20; ++i)
    {
        CHECK(r.card().com(0).receive(static_cast<uint8_t>('A' + i)));
        REQUIRE(r.run_until([&] { return r.card().com(0).rx_count() == 0; }, 10'000, "COM1's byte moved"));
    }
    for (unsigned i = 0; i < 3; ++i)
        CHECK(r.card().com(1).receive(static_cast<uint8_t>('a' + i)));
    r.run(200); // a wait for nothing: stream 1's bytes not moved, with DMASTREAM 0
    std::string ring;
    for (unsigned i = 0; i < 16; ++i)
        ring += static_cast<char>(r.bus().peek_physical(0x5000 + i));
    CHECK_EQ(ring, std::string("QRSTEFGHIJKLMNOP")); // 20 round a ring of 16: the last four over the first
    CHECK_EQ(r.card().com(0).rx_count(), 0u);
    CHECK_EQ(r.card().com(1).rx_count(), 3u); // stream 1's: not moved
    r.w(CARD + SerialCard::DMASTREAM, 1);
    REQUIRE(r.run_until([&] { return r.card().com(1).rx_count() == 0; }, 10'000, "COM2's bytes moved"));
    CHECK_EQ(r.bus().peek_physical(0x5004), 'a');
    CHECK_EQ(r.bus().peek_physical(0x5006), 'c');
}

TEST(dma_from_memory_feeds_com2_s_transmitter_in_loopback)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    r.line(1, U::FCR_ENABLE | U::FCR_DMA, U::MCR_LOOP);
    const std::string text = "HELLO, COM2";
    for (size_t i = 0; i < text.size(); ++i)
        r.bus().write_physical(static_cast<uint32_t>(0x6000 + i), static_cast<uint8_t>(text[i]));
    r.w(CARD + SerialCard::DMASEL3, SerialCard::SRC_COM2_TX);
    r.w(CARD + SerialCard::DMASTREAM, 1);
    r.channel3(0x6000, static_cast<uint16_t>(text.size()), DmaController::DEMAND | DmaController::TO_CARD);
    // The whole text sent and looped back: COM2's receive holds it, and its transmitter is empty.
    REQUIRE(r.run_until([&] { return r.card().com(1).rx_count() == text.size() &&
                                     (r.bus().peek(CARD + 8 + U::LSR) & U::LSR_TEMT); },
                        static_cast<unsigned>(text.size() + 2) * 10 * r.cycles_of_units(160ull * 6 * U::UNITS_PER_CLOCK),
                        "the text looped back"));
    std::string got;
    while (r.r(CARD + 8 + U::LSR) & U::LSR_DR)
        got += static_cast<char>(r.r(CARD + 8 + U::RBR));
    CHECK_EQ(got, text);
}

TEST(autostrobe_prints_a_buffer_by_dma_waiting_out_busy)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    std::string printed;
    r.card().lpt().attach([&](uint8_t b) { printed += static_cast<char>(b); }, 300 * Timeline::DEFAULT_TICKS, 40 * Timeline::DEFAULT_TICKS);
    const std::string text = "PRINTED BY DMA\r\n";
    for (size_t i = 0; i < text.size(); ++i)
        r.bus().write_physical(static_cast<uint32_t>(0x7000 + i), static_cast<uint8_t>(text[i]));
    r.w(CARD + SerialCard::LPTCTL, SerialCard::LPTCTL_AUTOSTROBE);
    r.w(CARD + SerialCard::DMASEL1, SerialCard::SRC_LPT);
    r.channel3(0x7000, static_cast<uint16_t>(text.size()), DmaController::DEMAND | DmaController::TO_CARD);
    REQUIRE(r.run_until([&] { return printed.size() == text.size(); }, static_cast<unsigned>(text.size()) * 4000,
                        "the buffer printed"));
    CHECK_EQ(printed, text);
    CHECK_EQ(r.card().lpt().ignored(), 0u);
}

TEST(a_card_access_takes_one_wait_cycle_and_the_via_none)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    r.r(CARD + U::LSR);
    CHECK_EQ(r.bus().wait_states(), 1u);
    r.r(CARD + SerialCard::INTSTAT);
    CHECK_EQ(r.bus().wait_states(), 1u); // the CPLD's own registers too (the mapping's: a slight over-count)
    r.w(CARD + U::SCR, 1);
    CHECK_EQ(r.bus().wait_states(), 1u);
    r.r(VIA + 0x4);
    CHECK_EQ(r.bus().wait_states(), 0u);
    r.r(0x0000);
    CHECK_EQ(r.bus().wait_states(), 0u);
}

TEST(reset_clears_the_card_and_its_chip)
{
    Rig r;
    REQUIRE(r.m != nullptr);
    r.line(0, U::FCR_ENABLE, U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2);
    r.w(CARD + U::IER, 0x0F);
    r.w(CARD + SerialCard::DMASEL1, 2);
    r.w(CARD + SerialCard::DMASTREAM, 1);
    r.w(CARD + SerialCard::LPTCTL, 1);
    r.bus().pulse_reset();
    CHECK_EQ(r.r(CARD + U::IER), 0);
    CHECK_EQ(r.r(CARD + U::MCR), 0);
    CHECK_EQ(r.r(CARD + U::LSR), U::LSR_THRE | U::LSR_TEMT);
    CHECK_EQ(r.r(CARD + SerialCard::DMASEL1), 0);
    CHECK_EQ(r.r(CARD + SerialCard::DMASTREAM), 0);
    CHECK_EQ(r.r(CARD + SerialCard::LPTCTL), 0);
}

TEST(the_machine_file_s_cable_and_printer_options_reach_the_chip)
{
    // Review round 1's F1, F2 and F4: the serial card's line takes com1=nocable and com2=nocable (that port's modem
    // lines deasserted, nothing listening), lpt=nocable or lpt=paperout (what the LPT's status reads) and
    // lpt=selectin (the printer honours SELECT IN); with none of them, today's defaults. A bad value is refused.
    auto build = [](const std::string &opts, std::string &error) {
        return Machine::build("northbridge backplane\nram 00000-FFFFF\nserial 300-37F space=io name=serial irq " + opts + "\n",
                              "serial.machine", {}, error);
    };
    std::string error;
    auto plain = build("", error);
    REQUIRE(plain != nullptr);
    CHECK(plain->find<SerialCard>()->com(0).cable());
    CHECK(plain->find<SerialCard>()->com(1).cable());
    CHECK(plain->find<SerialCard>()->lpt().line() == ParallelPort::Line::Printer);
    auto bare = build("com2=nocable lpt=paperout lpt=selectin", error);
    REQUIRE(bare != nullptr);
    CHECK(bare->find<SerialCard>()->com(0).cable());
    CHECK(!bare->find<SerialCard>()->com(1).cable());
    CHECK(bare->find<SerialCard>()->lpt().line() == ParallelPort::Line::PaperOut);
    bare->find<SerialCard>()->lpt().attach([](uint8_t) {});
    bare->find<SerialCard>()->lpt().set_line(ParallelPort::Line::Printer);
    CHECK(!bare->find<SerialCard>()->lpt().online()); // selectin: deselected, SLIN clear after /RESET
    auto one = build("com1=nocable lpt=nocable", error);
    REQUIRE(one != nullptr);
    CHECK(!one->find<SerialCard>()->com(0).cable());
    CHECK(one->find<SerialCard>()->lpt().line() == ParallelPort::Line::NoCable);
    CHECK(build("com1=modem", error) == nullptr);
    CHECK(build("lpt=jammed", error) == nullptr);
}

int main()
{
    return run_all();
}
