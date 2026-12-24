/**
 * @file test_tl16c552a.cpp
 * @brief The TL16C552A's rules (tl16c552a.h): a UART channel's registers, FIFOs, interrupts, timing and
 * loopback, the host's two senders, and the parallel port with its printer.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "harness.h"

#include "timeline.h"
#include "tl16c552a.h"

#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    using U = UartChannel;
    /// A bare chip's CPU cycle in master ticks: a bus's own (8.18 MHz).
    constexpr uint64_t CYCLE = Timeline::DEFAULT_TICKS;
    /// The chip's units (UartChannel::UNITS_PER_TICK a tick) in a bare chip's cycle.
    constexpr uint64_t UNITS_PER_CYCLE = UartChannel::UNITS_PER_TICK * CYCLE;
    /// A character of `halves` half bits at divisor `div` in those cycles, to the nearest: 16 crystal clocks a bit.
    constexpr uint32_t cycles(uint64_t halves, uint64_t div)
    {
        return static_cast<uint32_t>((halves * 8 * div * UartChannel::UNITS_PER_CLOCK + UNITS_PER_CYCLE / 2) / UNITS_PER_CYCLE);
    }
    /// The same in master ticks, to the nearest (UartChannel::period()'s).
    constexpr uint64_t char_ticks(uint64_t halves, uint64_t div)
    {
        return (halves * 8 * div * UartChannel::UNITS_PER_CLOCK + UartChannel::UNITS_PER_TICK / 2) / UartChannel::UNITS_PER_TICK;
    }
    /// 19,200 baud 8-N-1 (4,261 at 8.18 MHz)
    constexpr uint32_t BYTE = cycles(20, 6);

    /// `n` of a bare chip's cycles on.
    template <typename Chip>
    void tick(Chip &c, uint64_t n)
    {
        c.advance_to(c.now() + n * CYCLE);
    }

    /// A cycle at a time until `done()` holds, at most `limit` cycles: past that a failure, said.
    /// @return whether it held
    template <typename Chip, typename P>
    bool tick_until(Chip &c, P done, uint64_t limit, const char *what)
    {
        for (uint64_t n = 0; !done(); ++n)
        {
            if (n == limit)
            {
                std::printf("  tick_until: no %s in %llu cycles\n", what, static_cast<unsigned long long>(limit));
                return false;
            }
            tick(c, 1);
        }
        return true;
    }

    /// 19,200 baud 8-N-1 (divisor 6), the FIFOs on at `fcr`, `mcr` (DTR, RTS, OUT2 by default).
    void setup(U &u, uint8_t fcr = U::FCR_ENABLE, uint8_t mcr = U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2)
    {
        u.write(U::LCR, U::LCR_DLAB);
        u.write(U::DLL, 6);
        u.write(U::DLM, 0);
        u.write(U::LCR, 0x03);
        u.write(U::FCR, fcr);
        u.write(U::MCR, mcr);
    }

    /// Cycles until LSR's TEMT, one at a time (at most `limit`).
    uint64_t until_temt(U &u, uint64_t limit)
    {
        uint64_t n = 0;
        while (!(u.peek(U::LSR) & U::LSR_TEMT) && n < limit)
        {
            tick(u, 1);
            ++n;
        }
        return n;
    }

    /// `count` bytes through the transmitter, the FIFO kept topped up: the cycles from the first write to TEMT.
    uint64_t stream_cycles(U &u, unsigned count)
    {
        unsigned written = 0;
        uint64_t n = 0;
        while (written < count || !(u.peek(U::LSR) & U::LSR_TEMT))
        {
            while (written < count && u.tx_count() < U::FIFO)
            {
                u.write(U::THR, static_cast<uint8_t>(written));
                ++written;
            }
            tick(u, 1);
            ++n;
        }
        return n;
    }
} // namespace

TEST(dlab_selects_the_divisor_latches_at_offsets_0_and_1)
{
    U u;
    u.write(U::IER, 0x05);
    u.write(U::LCR, U::LCR_DLAB);
    u.write(U::DLL, 0x34);
    u.write(U::DLM, 0x12);
    CHECK_EQ(u.read(U::DLL), 0x34);
    CHECK_EQ(u.read(U::DLM), 0x12);
    CHECK_EQ(u.divisor(), 0x1234);
    CHECK_EQ(u.ier(), 0x05); // DLM's write left IER alone
    u.write(U::LCR, 0x03);
    CHECK_EQ(u.read(U::IER), 0x05);
    std::vector<uint8_t> sent;
    u.on_transmit([&](uint8_t b) { sent.push_back(b); });
    u.write(U::THR, 'Z'); // DLAB clear: offset 0 is THR again
    CHECK(sent == std::vector<uint8_t>{'Z'});
    CHECK_EQ(u.divisor(), 0x1234);
}

TEST(the_character_period_follows_the_divisor_and_the_format)
{
    // 19,200 8-N-1: 10 bits of 16 x 6 crystal clocks, 3,728.7 CPU cycles; over 100 bytes the first is written
    // at once and the transmitter is busy until the 100th's stop bit.
    U u;
    setup(u);
    CHECK_EQ(u.period(), char_ticks(20, 6));
    const uint64_t n = stream_cycles(u, 100);
    std::printf("  100 bytes at 19,200 8-N-1: %llu cycles\n", static_cast<unsigned long long>(n));
    const uint64_t hundred = 100ull * 20 * 8 * 6 * U::UNITS_PER_CLOCK / UNITS_PER_CYCLE; // 426,136 at 8.18 MHz
    CHECK(n >= hundred - 100 && n <= hundred + 100); // a byte's period +/- 1 a byte
    // 300 baud 7-E-1 (divisor 384): start, 7 data, parity, stop: 10 bits, 238,636 cycles a byte at 7.16 MHz.
    u.write(U::LCR, U::LCR_DLAB);
    u.write(U::DLL, 384 & 0xFF);
    u.write(U::DLM, 384 >> 8);
    u.write(U::LCR, 0x1A); // 7 bits, parity on, even
    CHECK_EQ(u.period(), char_ticks(20, 384));
    const uint64_t m = stream_cycles(u, 3);
    CHECK(m >= 3 * cycles(20, 384) - 3 && m <= 3 * cycles(20, 384) + 3);
    u.write(U::LCR, 0x07); // 8-N-2: 11 bits
    CHECK_EQ(u.period(), char_ticks(22, 384));
    u.write(U::LCR, 0x04); // 5 data bits and 1.5 stop bits: 7.5 bits
    CHECK_EQ(u.period(), char_ticks(15, 384));
}

TEST(the_data_interrupt_comes_at_each_trigger_level)
{
    const unsigned levels[4] = {1, 4, 8, 14};
    for (unsigned t = 0; t < 4; ++t)
    {
        U u;
        setup(u, static_cast<uint8_t>(U::FCR_ENABLE | t << 6));
        u.write(U::IER, U::IER_DATA);
        CHECK_EQ(u.trigger(), levels[t]);
        for (unsigned i = 1; i <= levels[t]; ++i)
        {
            CHECK(!u.irq());
            CHECK(u.receive(static_cast<uint8_t>(i)));
        }
        CHECK(u.irq());
        CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_DATA);
        u.read(U::RBR); // below the trigger again: cleared
        CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_NONE);
        CHECK(!u.irq());
    }
}

TEST(the_timeout_comes_after_4_character_times_and_an_rbr_read_clears_it)
{
    U u;
    setup(u, U::FCR_ENABLE | 0x80); // trigger 8
    u.write(U::IER, U::IER_DATA);
    CHECK(u.receive('k')); // one byte, below the trigger
    const uint64_t four = 4 * (160ull * 6 * U::UNITS_PER_CLOCK) / UNITS_PER_CYCLE; // 17,045 cycles at 8.18 MHz, rounded down
    tick(u, four - 2);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_NONE);
    tick(u, 4);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_TIMEOUT);
    CHECK(u.irq());
    CHECK(u.receive('l')); // a byte arriving doesn't clear a timeout that has come
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_TIMEOUT);
    CHECK_EQ(u.read(U::RBR), 'k');
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_NONE); // the read cleared it, and restarted the timer
    tick(u, four + 2);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_TIMEOUT);
    CHECK_EQ(u.read(U::RBR), 'l');
    tick(u, 4 * four); // a wait for nothing: four timeout periods
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_NONE); // empty: no timeout
}

TEST(iir_reports_line_status_then_data_then_thr_empty_then_modem_status)
{
    U u;
    setup(u); // trigger 1
    u.write(U::IER, 0x0F);
    u.set_cts(false); // a modem delta
    u.send_paced(std::string(17, 'x'), 100 * CYCLE); // 16 into the FIFO, the 17th an overrun
    REQUIRE(tick_until(u, [&] { return u.paced_waiting() == 0; }, 17'000, "the 17 bytes sent"));
    CHECK_EQ(u.overruns(), 1u);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_LINE);
    CHECK(u.read(U::LSR) & U::LSR_OE);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_DATA);
    while (u.peek(U::LSR) & U::LSR_DR)
        u.read(U::RBR);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_THRE); // reported: cleared by that read
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_MODEM);
    CHECK(u.read(U::MSR) & U::MSR_DCTS);
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_NONE);
}

TEST(thr_empty_is_cleared_by_an_iir_read_and_by_a_thr_write)
{
    U u;
    setup(u);
    u.write(U::IER, U::IER_THRE); // enabled with THRE set: at once (bench assumption 3)
    CHECK(u.irq());
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_THRE);
    CHECK(!u.irq());
    CHECK_EQ(u.read(U::IIR), U::IIR_FIFOS | U::IIR_NONE);
    u.write(U::THR, 'a'); // into the shift register at once: the FIFO empty again
    u.write(U::THR, 'b');
    CHECK(!u.irq()); // b waits in the FIFO
    u.advance_to(u.now() + u.period() + CYCLE); // a out, b into the shift register: the FIFO empty
    CHECK(u.irq());
    u.write(U::THR, 'c'); // a write clears it
    CHECK(!u.irq());
    // OUT2 gates the output (bench assumption 1); IIR still shows the source.
    u.advance_to(u.now() + u.period() + CYCLE);
    u.write(U::MCR, U::MCR_DTR | U::MCR_RTS);
    CHECK(!u.irq());
    CHECK(u.pending());
    CHECK_EQ(u.peek(U::IIR), U::IIR_FIFOS | U::IIR_THRE);
}

TEST(an_overrun_keeps_the_fifo_sets_oe_and_an_lsr_read_clears_it)
{
    U u;
    setup(u);
    std::string sent;
    for (unsigned i = 0; i < 17; ++i)
        sent += static_cast<char>('A' + i);
    u.send_paced(sent, 50 * CYCLE);
    REQUIRE(tick_until(u, [&] { return u.paced_waiting() == 0; }, 50 * 17 * 10, "the 17 bytes sent"));
    CHECK_EQ(u.rx_count(), 16u);
    CHECK_EQ(u.overruns(), 1u);
    const uint8_t lsr = u.read(U::LSR);
    CHECK(lsr & U::LSR_OE);
    CHECK(!(u.read(U::LSR) & U::LSR_OE)); // cleared by the read
    std::string got;
    while (u.peek(U::LSR) & U::LSR_DR)
        got += static_cast<char>(u.read(U::RBR));
    CHECK_EQ(got, sent.substr(0, 16)); // the 17th lost, the 16th not written over
}

TEST(a_byte_s_errors_show_when_it_reaches_the_fifo_s_top)
{
    U u;
    setup(u);
    CHECK(u.receive('a'));
    CHECK(u.receive('b', U::LSR_PE));
    CHECK(u.receive('c', U::LSR_FE));
    uint8_t lsr = u.read(U::LSR);
    CHECK(!(lsr & (U::LSR_PE | U::LSR_FE)));
    CHECK(lsr & U::LSR_FIFOERR); // somewhere in the FIFO
    CHECK_EQ(u.read(U::RBR), 'a');
    lsr = u.read(U::LSR);
    CHECK_EQ(lsr & (U::LSR_PE | U::LSR_FE), U::LSR_PE); // b's, now at the top
    CHECK_EQ(u.read(U::RBR), 'b');
    CHECK_EQ(u.read(U::LSR) & (U::LSR_PE | U::LSR_FE), U::LSR_FE);
    CHECK_EQ(u.read(U::RBR), 'c');
    lsr = u.read(U::LSR);
    CHECK(!(lsr & (U::LSR_PE | U::LSR_FE | U::LSR_FIFOERR)));
    CHECK(u.receive('z', U::LSR_BI)); // a break reads as 0
    CHECK(u.read(U::LSR) & U::LSR_BI);
    CHECK_EQ(u.read(U::RBR), 0);
}

TEST(temt_waits_for_the_shift_register_where_thre_doesn_t)
{
    U u;
    setup(u);
    u.write(U::THR, 'x');
    uint8_t lsr = u.peek(U::LSR);
    CHECK(lsr & U::LSR_THRE);
    CHECK(!(lsr & U::LSR_TEMT));
    const uint64_t n = until_temt(u, 10'000);
    CHECK(n >= BYTE - 1 && n <= BYTE + 1);
    CHECK(u.peek(U::LSR) & U::LSR_TEMT);
    // Without the FIFOs (a 16450): one byte each way, the second write while the first waits is dropped.
    U v;
    setup(v, 0);
    std::vector<uint8_t> sent;
    v.on_transmit([&](uint8_t b) { sent.push_back(b); });
    v.write(U::THR, '1'); // to the shift register
    v.write(U::THR, '2'); // THR
    v.write(U::THR, '3'); // no room
    CHECK(sent == (std::vector<uint8_t>{'1', '2'}));
    CHECK(!(v.peek(U::LSR) & U::LSR_THRE));
}

TEST(loopback_turns_the_transmitter_back_and_the_modem_lines_with_it_and_the_host_sees_nothing)
{
    U u;
    setup(u);
    std::vector<uint8_t> sent;
    u.on_transmit([&](uint8_t b) { sent.push_back(b); });
    u.write(U::MCR, U::MCR_LOOP | U::MCR_RTS | U::MCR_OUT1);
    CHECK(!u.rts()); // the host sees the outputs inactive
    CHECK(!u.dtr());
    CHECK_EQ(u.read(U::MSR) & 0xF0, U::MSR_CTS | U::MSR_RI);
    u.write(U::MCR, U::MCR_LOOP | U::MCR_DTR | U::MCR_OUT2);
    CHECK_EQ(u.read(U::MSR), U::MSR_DSR | U::MSR_DCD | U::MSR_DCTS | U::MSR_DDSR | U::MSR_TERI | U::MSR_DDCD);
    for (const char c : std::string("LOOP"))
        u.write(U::THR, static_cast<uint8_t>(c));
    CHECK(!u.receive('h')); // nothing from the host gets in
    u.send_paced("H", 10 * CYCLE);
    // The four looped back (the transmitter empty) and the host's H offered.
    REQUIRE(tick_until(u, [&] { return (u.peek(U::LSR) & U::LSR_TEMT) && u.paced_waiting() == 0; }, 40 * BYTE,
                       "LOOP sent and the H offered"));
    CHECK(sent.empty());
    std::string got;
    while (u.peek(U::LSR) & U::LSR_DR)
        got += static_cast<char>(u.read(U::RBR));
    CHECK_EQ(got, std::string("LOOP"));
}

TEST(reset_values_a_record)
{
    U u;
    setup(u, 0xC7, 0x1F);
    u.write(U::IER, 0x0F);
    u.write(U::SCR, 0x5A);
    u.receive('q');
    u.reset();
    CHECK_EQ(u.peek(U::IER), 0);
    CHECK_EQ(u.peek(U::IIR), U::IIR_NONE);
    CHECK_EQ(u.peek(U::LCR), 0);
    CHECK_EQ(u.peek(U::MCR), 0);
    CHECK_EQ(u.peek(U::LSR), U::LSR_THRE | U::LSR_TEMT); // $60
    CHECK_EQ(u.fcr(), 0);
    CHECK_EQ(u.rx_count(), 0u);
    CHECK_EQ(u.peek(U::SCR), 0x5A); // kept
    CHECK_EQ(u.divisor(), 6);       // kept
    u.write(U::MCR, 0x3F);
    CHECK_EQ(u.peek(U::MCR), 0x1F); // no automatic flow control: bit 5 reads 0 (bench assumption 4)
}

TEST(the_waiting_sender_honours_rts_and_so_can_the_paced_one)
{
    U u;
    setup(u, U::FCR_ENABLE, U::MCR_DTR | U::MCR_OUT2); // RTS low
    CHECK(!u.receive('a'));
    u.write(U::MCR, U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2);
    CHECK(u.receive('a'));
    for (unsigned i = 1; i < U::FIFO; ++i)
        CHECK(u.receive('b'));
    CHECK(!u.receive('c')); // full: refused, never an overrun
    CHECK_EQ(u.overruns(), 0u);
    // The paced sender told to honour RTS waits before each byte while it is low.
    U v;
    setup(v, U::FCR_ENABLE, U::MCR_DTR | U::MCR_OUT2);
    v.send_paced("XY", 1000 * CYCLE, true);
    tick(v, 5000); // a wait for nothing: five of its paces with RTS low, nothing sent
    CHECK_EQ(v.rx_count(), 0u);
    CHECK_EQ(v.paced_waiting(), 2u);
    v.write(U::MCR, U::MCR_DTR | U::MCR_RTS | U::MCR_OUT2);
    tick(v, 500);
    CHECK_EQ(v.rx_count(), 0u);
    v.write(U::MCR, U::MCR_DTR | U::MCR_OUT2); // X begun, so it comes; Y waits
    REQUIRE(tick_until(v, [&] { return v.rx_count() >= 1; }, 50'000, "X"));
    tick(v, 2000); // a wait for nothing: twice Y's pace, and it still waits
    CHECK_EQ(v.rx_count(), 1u);
    CHECK_EQ(v.paced_waiting(), 1u);
    // One that doesn't honour it sends anyway.
    U w;
    setup(w, U::FCR_ENABLE, U::MCR_DTR | U::MCR_OUT2);
    w.send_paced("XY", 1000 * CYCLE);
    REQUIRE(tick_until(w, [&] { return w.rx_count() >= 2; }, 20'000, "X and Y"));
    CHECK_EQ(w.rx_count(), 2u);
}

TEST(the_lpt_latches_on_strobe_holds_busy_then_pulses_ack_and_interrupts)
{
    ParallelPort p;
    using P = ParallelPort;
    CHECK_EQ(p.peek(P::STATUS) & (P::STATUS_SLCT | P::STATUS_NERROR), 0); // no printer
    std::vector<uint8_t> printed;
    p.attach([&](uint8_t b) { printed.push_back(b); }, 100 * CYCLE, 20 * CYCLE);
    CHECK_EQ(p.peek(P::STATUS), P::STATUS_NBUSY | P::STATUS_ACK | P::STATUS_SLCT | P::STATUS_NERROR | P::STATUS_IRQ);
    p.write(P::DATA, 'H');
    p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_IRQEN | P::CTRL_STROBE);
    p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_IRQEN);
    CHECK(printed == std::vector<uint8_t>{'H'});
    CHECK(!(p.peek(P::STATUS) & P::STATUS_NBUSY)); // BUSY
    p.write(P::DATA, 'X');
    p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_IRQEN | P::CTRL_STROBE); // while BUSY: ignored
    p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_IRQEN);
    CHECK_EQ(p.ignored(), 1u);
    tick(p, 100);
    uint8_t st = p.peek(P::STATUS);
    CHECK(!(st & P::STATUS_ACK)); // ACK's pulse, BUSY to its end
    CHECK(!(st & P::STATUS_NBUSY));
    CHECK(!p.irq());
    tick(p, 20);
    st = p.read(P::STATUS);
    CHECK(st & P::STATUS_NBUSY);
    CHECK(st & P::STATUS_ACK);
    CHECK(!(st & P::STATUS_IRQ)); // latched at ACK's end
    CHECK(!p.irq());              // and that read cleared it
    CHECK(printed == std::vector<uint8_t>{'H'});
    p.write(P::CONTROL, P::CTRL_DIR);
    p.set_input(0x42);
    CHECK_EQ(p.read(P::DATA), 0x42);
}

TEST(with_no_cable_the_modem_lines_read_deasserted_and_nothing_listens)
{
    // Review round 1's F1 (the model's side): a port with no cable reads CTS, DSR, DCD and RI deasserted (an open
    // RS-232 receiver reads as mark), the change shown in MSR's deltas, and its terminal doesn't send; the cable
    // put back asserts CTS, DSR and DCD again.
    UartChannel u;
    using U = UartChannel;
    CHECK(u.listening());
    u.set_cable(false);
    CHECK(!u.cable());
    CHECK(!u.listening());
    CHECK_EQ(u.read(U::MSR), U::MSR_DCTS | U::MSR_DDSR | U::MSR_DDCD);
    CHECK_EQ(u.read(U::MSR), 0);
    u.set_cable(true);
    CHECK(u.listening());
    CHECK_EQ(u.read(U::MSR) & 0xF0, U::MSR_CTS | U::MSR_DSR | U::MSR_DCD);
}

TEST(the_lpt_with_a_bare_cable_or_no_paper_reads_busy_and_prints_nothing)
{
    // Review round 1's F2 (the model's side): a cable with nothing at its end reads its status inputs pulled up
    // (BUSY, so not-BUSY 0; ACK, PE, SLCT and not-ERROR 1: $78 with the IRQ bit); a printer out of paper reads BUSY,
    // PE and SLCT with ERROR asserted ($70). Neither prints a strobed byte.
    using P = ParallelPort;
    std::vector<uint8_t> printed;
    for (const P::Line line : {P::Line::NoCable, P::Line::PaperOut})
    {
        P p;
        p.attach([&](uint8_t b) { printed.push_back(b); }, 100 * CYCLE, 20 * CYCLE);
        p.set_line(line);
        CHECK_EQ(p.peek(P::STATUS) & ~P::STATUS_IRQ, line == P::Line::NoCable ? 0x78 : 0x70);
        p.write(P::DATA, 'H');
        p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_SLIN | P::CTRL_STROBE);
        p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_SLIN);
        tick(p, 200); // a wait for nothing: past BUSY and ACK, and nothing printed
        CHECK(!p.online());
    }
    CHECK(printed.empty());
}

TEST(a_printer_honouring_select_in_is_deselected_without_slin)
{
    // Review round 1's F4 (the model's side): a printer told to honour SELECT IN reads SLCT low and prints nothing
    // while control's SLIN is clear; with SLIN set it is on line and prints. One that doesn't honour it prints either
    // way (the default).
    using P = ParallelPort;
    std::vector<uint8_t> printed;
    P p;
    p.attach([&](uint8_t b) { printed.push_back(b); }, 10 * CYCLE, 2 * CYCLE);
    p.honour_select_in(true);
    auto strobe = [&](uint8_t ctrl, uint8_t b) {
        p.write(P::DATA, b);
        p.write(P::CONTROL, static_cast<uint8_t>(ctrl | P::CTRL_STROBE));
        p.write(P::CONTROL, ctrl);
        CHECK(tick_until(p, [&] { return (p.peek(P::STATUS) & P::STATUS_NBUSY) != 0; }, 1000, "the printer ready"));
    };
    p.write(P::CONTROL, P::CTRL_INIT);
    CHECK_EQ(p.peek(P::STATUS) & P::STATUS_SLCT, 0);
    strobe(P::CTRL_INIT, 'A');
    CHECK(printed.empty());
    p.write(P::CONTROL, P::CTRL_INIT | P::CTRL_SLIN);
    CHECK(p.peek(P::STATUS) & P::STATUS_SLCT);
    strobe(P::CTRL_INIT | P::CTRL_SLIN, 'B');
    CHECK(printed == std::vector<uint8_t>{'B'});
    p.honour_select_in(false);
    strobe(P::CTRL_INIT, 'C');
    CHECK(printed == (std::vector<uint8_t>{'B', 'C'}));
}

int main()
{
    return run_all();
}
