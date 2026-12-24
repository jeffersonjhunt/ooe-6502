/**
 * @file test_sound.cpp
 * @brief The sound card's chips (sound_card.h): the SIDs, the 6510 and its map, the mailbox.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The card alone: the SIDs' registers as the host sees them, the card's RAM
 * through RAMADDR and RAMDATA, the mailbox from both sides, and /RESET. Then
 * its own 6510, with hand-assembled programs: its clock against the host's,
 * its map, CIA 1's timer and interrupt, and the card's frame interrupt.
 * These are revision 3's chips (sound_card3.h uses this class as them);
 * test_sound_device and the other revision 3 suites test the card itself.
 */

#include "harness.h"
#include "test_support.h"

#include "dma_controller.h"
#include "machine.h"
#include "sound_card.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint8_t VOICE1_FREQ_LO = 0x00, VOICE1_CTRL = 0x04, MODE_VOL = 0x18;
    /// A second of the host's time, in master ticks.
    const timebase::Tick HOST_SECOND = ticks(seconds(1));
    /// `n` of the host CPU's cycles in master ticks (a bare bus's: Timeline::DEFAULT_TICKS a cycle).
    constexpr timebase::Tick host_cycles(uint64_t n) { return n * Timeline::DEFAULT_TICKS; }

    /// `code` at `addr` in the card's RAM, the reset vector at it, and the
    /// 6510 started: CTRL = RUN | RESET, plus `ctrl`.
    void start(SoundCard &c, uint16_t addr, std::initializer_list<uint8_t> code, uint8_t ctrl = 0)
    {
        uint16_t a = addr;
        for (const uint8_t b : code)
            c.ram()[a++] = b;
        c.ram()[0xFFFC] = static_cast<uint8_t>(addr);
        c.ram()[0xFFFD] = static_cast<uint8_t>(addr >> 8);
        c.write(SoundCard::CTRL, static_cast<uint8_t>(SoundCard::CTRL_RUN | SoundCard::CTRL_RESET | ctrl));
    }

    /// `t` master ticks of the host's time, in the small steps (7 host cycles) the decoder catches a card up in.
    void host(SoundCard &c, timebase::Tick t)
    {
        const timebase::Tick step = host_cycles(7);
        for (; t >= step; t -= step)
            c.advance_to(c.time() + step);
        c.advance_to(c.time() + t);
    }

    /// The host's time in the decoder's steps (as host()) until `done()` holds. Not by `limit` (a host second):
    /// a failure, said, naming `what`. The waits end on the card's state; `limit` is only how long before that
    /// counts as never.
    template <typename P>
    bool host_until(SoundCard &c, P done, const char *what, timebase::Tick limit = HOST_SECOND)
    {
        const timebase::Tick step = host_cycles(7), end = c.time() + limit;
        while (!done())
        {
            if (c.time() >= end)
            {
                std::printf("  host_until: no %s by the limit (6510 PC $%04X)\n", what, c.cpu().regs().pc);
                return false;
            }
            c.advance_to(c.time() + step);
        }
        return true;
    }
    /// The 6510 at its program's JAM.
    bool until_jam(SoundCard &c)
    {
        return host_until(c, [&] { return c.cpu().state() == Cpu6502::State::Stopped; }, "JAM");
    }

    constexpr std::initializer_list<uint8_t> SPIN = {0xE6, 0x10, 0x4C, 0x00, 0x10}; // INC $10; JMP $1000
} // namespace

TEST(unused_offsets_read_ff)
{
    // The chips have no ID of their own: revision 3's card (sound_card3.h) answers $7F.
    SoundCard c;
    CHECK_EQ(c.read(0x1D), 0xFF); // past SID A's 29 registers
    CHECK_EQ(c.read(0x3F), 0xFF);
    CHECK_EQ(c.read(0x48), 0xFF); // past MBIN
    CHECK_EQ(c.read(0x7F), 0xFF);
    c.write(SoundCard::RAMADDR, 0x12);
    CHECK_EQ(c.read(0x80 + SoundCard::RAMADDR), 0x12); // the block repeats every $80
}

TEST(sid_registers_read_back_as_written_and_the_chip_answers_its_four)
{
    SoundCard c;
    c.write(SoundCard::SID_A + VOICE1_FREQ_LO, 0x25);
    c.write(SoundCard::SID_A + MODE_VOL, 0x0F);
    c.write(SoundCard::SID_B + VOICE1_CTRL, 0x41);
    CHECK_EQ(c.read(SoundCard::SID_A + VOICE1_FREQ_LO), 0x25);
    CHECK_EQ(c.read(SoundCard::SID_A + MODE_VOL), 0x0F);
    CHECK_EQ(c.read(SoundCard::SID_B + VOICE1_CTRL), 0x41);
    CHECK_EQ(c.read(SoundCard::SID_A + VOICE1_CTRL), 0x00); // not SID B's
    CHECK_EQ(c.sid(1)[VOICE1_CTRL], 0x41);
    // POTX and POTY: no paddles. Writes to the read-only four go nowhere.
    c.write(SoundCard::SID_A + SoundCard::POTX, 0x12);
    CHECK_EQ(c.read(SoundCard::SID_A + SoundCard::POTX), 0xFF);
    CHECK_EQ(c.sid(0)[SoundCard::POTX], 0x00);
    CHECK_EQ(c.read(SoundCard::SID_B + SoundCard::POTY), 0xFF);
    CHECK_EQ(c.read(SoundCard::SID_A + SoundCard::OSC3), 0x00);
}

TEST(while_the_card_runs_its_6510_owns_the_sids)
{
    SoundCard c;
    c.write(SoundCard::SID_A + MODE_VOL, 0x0F);
    c.write(SoundCard::CTRL, SoundCard::CTRL_RUN);
    c.write(SoundCard::SID_A + MODE_VOL, 0x03); // dropped
    c.write(SoundCard::SID_B + MODE_VOL, 0x03);
    CHECK_EQ(c.read(SoundCard::SID_A + MODE_VOL), 0x0F);
    CHECK_EQ(c.read(SoundCard::SID_B + MODE_VOL), 0x00);
    c.sid_write(0, MODE_VOL, 0x07); // the card's own write
    CHECK_EQ(c.read(SoundCard::SID_A + MODE_VOL), 0x07); // and reads still work
    c.write(SoundCard::CTRL, 0);
    c.write(SoundCard::SID_A + MODE_VOL, 0x03);
    CHECK_EQ(c.read(SoundCard::SID_A + MODE_VOL), 0x03);
}

TEST(both_sends_sid_a_writes_to_sid_b_too)
{
    SoundCard c;
    c.write(SoundCard::CTRL, SoundCard::CTRL_BOTH);
    c.write(SoundCard::SID_A + VOICE1_FREQ_LO, 0x99);
    CHECK_EQ(c.sid(1)[VOICE1_FREQ_LO], 0x99);
    c.write(SoundCard::SID_B + VOICE1_FREQ_LO, 0x11); // B alone stays B's
    CHECK_EQ(c.sid(0)[VOICE1_FREQ_LO], 0x99);
    CHECK_EQ(c.sid(1)[VOICE1_FREQ_LO], 0x11);
    c.write(SoundCard::CTRL, SoundCard::CTRL_BOTH | SoundCard::CTRL_RUN);
    c.sid_write(0, VOICE1_CTRL, 0x21); // the card's side too
    CHECK_EQ(c.sid(1)[VOICE1_CTRL], 0x21);
}

TEST(ctrl_keeps_its_bits_and_reset_is_a_strobe)
{
    SoundCard c;
    c.write(SoundCard::CTRL, 0x1F);
    CHECK_EQ(c.read(SoundCard::CTRL), 0x1B); // RESET reads 0
    CHECK_EQ(c.cpu_resets(), 1u);
    c.write(SoundCard::CTRL, SoundCard::CTRL_NTSC);
    CHECK_EQ(c.read(SoundCard::CTRL), SoundCard::CTRL_NTSC);
    CHECK_EQ(c.cpu_resets(), 1u);
}

TEST(ramdata_walks_the_cards_64k_from_ramaddr)
{
    SoundCard c;
    c.write(SoundCard::RAMADDR, 0xFE);
    c.write(SoundCard::RAMADDR + 1, 0x10);
    CHECK_EQ(c.read(SoundCard::RAMADDR), 0xFE);
    CHECK_EQ(c.read(SoundCard::RAMADDR + 1), 0x10);
    for (const unsigned b : {0xA9u, 0x00u, 0x60u})
        c.write(SoundCard::RAMDATA, static_cast<uint8_t>(b));
    CHECK_EQ(c.ram()[0x10FE], 0xA9);
    CHECK_EQ(c.ram()[0x10FF], 0x00);
    CHECK_EQ(c.ram()[0x1100], 0x60);
    CHECK_EQ(c.read(SoundCard::RAMADDR), 0x01);
    CHECK_EQ(c.read(SoundCard::RAMADDR + 1), 0x11);
    c.write(SoundCard::RAMADDR + 1, 0x10); // the low byte stays: $1001
    c.write(SoundCard::RAMADDR, 0xFF);
    CHECK_EQ(c.peek(SoundCard::RAMDATA), 0x00); // peek does not move on
    CHECK_EQ(c.read(SoundCard::RAMDATA), 0x00);
    CHECK_EQ(c.read(SoundCard::RAMDATA), 0x60);
    c.write(SoundCard::RAMADDR, 0xFF);
    c.write(SoundCard::RAMADDR + 1, 0xFF);
    c.write(SoundCard::RAMDATA, 0x42);
    CHECK_EQ(c.ram()[0xFFFF], 0x42);
    CHECK_EQ(c.read(SoundCard::RAMADDR + 1), 0x00); // wrapped
}

TEST(mailbox_both_ways)
{
    SoundCard c;
    CHECK_EQ(c.read(SoundCard::STATUS), 0x00);
    CHECK_EQ(c.card_receive(), -1);
    c.write(SoundCard::MBOUT, 3); // "play song 3"
    CHECK_EQ(c.read(SoundCard::STATUS), SoundCard::STATUS_TO_CARD);
    CHECK_EQ(c.card_status(), SoundCard::CARD_FROM_HOST);
    c.write(SoundCard::MBOUT, 4); // a second byte replaces the first
    CHECK_EQ(c.card_receive(), 4);
    CHECK_EQ(c.card_receive(), -1);
    CHECK_EQ(c.read(SoundCard::STATUS), 0x00);

    c.card_send(0x80); // "tune finished"
    CHECK_EQ(c.read(SoundCard::STATUS), SoundCard::STATUS_TO_HOST);
    CHECK_EQ(c.card_status(), SoundCard::CARD_UNTAKEN);
    CHECK_EQ(c.peek(SoundCard::MBIN), 0x80);
    CHECK_EQ(c.read(SoundCard::STATUS), SoundCard::STATUS_TO_HOST); // a peek takes nothing
    CHECK_EQ(c.read(SoundCard::MBIN), 0x80);
    CHECK_EQ(c.read(SoundCard::STATUS), 0x00);
    CHECK_EQ(c.card_status(), 0x00);
    c.write(SoundCard::MBIN, 0x55); // MBIN is read-only, MBOUT write-only
    CHECK_EQ(c.read(SoundCard::STATUS), 0x00);
}

TEST(a_byte_for_the_host_interrupts_when_ien_says_so)
{
    SoundCard c;
    c.card_send(1);
    CHECK(!c.irq());
    c.write(SoundCard::IEN, 0xFF);
    CHECK_EQ(c.read(SoundCard::IEN), SoundCard::IEN_MAILBOX);
    CHECK(c.irq());
    CHECK_EQ(c.read(SoundCard::STATUS), SoundCard::STATUS_TO_HOST | SoundCard::STATUS_IRQ);
    c.read(SoundCard::MBIN);
    CHECK(!c.irq());
    c.write(SoundCard::MBOUT, 9); // the host's own byte never interrupts the host
    CHECK(!c.irq());
}

TEST(reset_stops_and_silences_and_keeps_the_ram)
{
    SoundCard c;
    c.write(SoundCard::SID_A + MODE_VOL, 0x0F);
    c.write(SoundCard::RAMADDR, 0x34);
    c.write(SoundCard::RAMDATA, 0xEA);
    c.write(SoundCard::IEN, SoundCard::IEN_MAILBOX);
    c.write(SoundCard::MBOUT, 1);
    c.card_send(2);
    c.write(SoundCard::CTRL, SoundCard::CTRL_RUN | SoundCard::CTRL_NTSC);
    c.bus_reset();
    CHECK_EQ(c.read(SoundCard::CTRL), 0x00);
    CHECK_EQ(c.read(SoundCard::SID_A + MODE_VOL), 0x00);
    CHECK_EQ(c.read(SoundCard::STATUS), 0x00);
    CHECK_EQ(c.read(SoundCard::IEN), 0x00);
    CHECK_EQ(c.read(SoundCard::RAMADDR), 0x00);
    CHECK_EQ(c.ram()[0x34], 0xEA);
}

TEST(the_6510_runs_at_the_sid_clock_against_the_hosts)
{
    SoundCard pal, ntsc, slow;
    start(pal, 0x1000, SPIN);
    start(ntsc, 0x1000, SPIN, SoundCard::CTRL_NTSC);
    const uint64_t pal0 = pal.cpu().cycles(), ntsc0 = ntsc.cpu().cycles(); // the reset sequence
    host(pal, HOST_SECOND);
    host(ntsc, HOST_SECOND);
    // one host second is one SID second, to within the instruction it ends in
    CHECK(pal.cpu().cycles() - pal0 >= SoundCard::PAL_HZ && pal.cpu().cycles() - pal0 < SoundCard::PAL_HZ + 5);
    CHECK(ntsc.cpu().cycles() - ntsc0 >= SoundCard::NTSC_HZ && ntsc.cpu().cycles() - ntsc0 < SoundCard::NTSC_HZ + 5);
    CHECK(pal.ram()[0x10] != 0); // and it was the program running

    // Run by its own clock (a .sid player's): clock for clock.
    start(slow, 0x1000, SPIN, SoundCard::CTRL_NTSC);
    const uint64_t slow0 = slow.cpu().cycles();
    for (unsigned n = 0; n < 100'000; n += 7)
        slow.advance_clocks(std::min(7u, 100'000 - n));
    CHECK(slow.cpu().cycles() - slow0 >= 100'000 && slow.cpu().cycles() - slow0 < 100'005);
}

TEST(run_off_holds_the_6510_where_it_is)
{
    SoundCard c;
    start(c, 0x1000, SPIN);
    REQUIRE(host_until(c, [&] { return c.ram()[0x10] != 0; }, "the program running"));
    c.write(SoundCard::CTRL, 0);
    const uint64_t at = c.cpu().cycles();
    host(c, HOST_SECOND); // a span with nothing to wait for: RUN off, a host second, and no 6510 cycle in it
    CHECK_EQ(c.cpu().cycles(), at);
    c.write(SoundCard::CTRL, SoundCard::CTRL_RUN); // on again, without a reset: it carries on
    CHECK(host_until(c, [&] { return c.cpu().cycles() > at; }, "a 6510 cycle"));
    CHECK(c.cpu().cycles() > at);
    CHECK(c.cpu().regs().pc >= 0x1000 && c.cpu().regs().pc < 0x1005);
    CHECK_EQ(c.cpu_resets(), 1u);
}

TEST(the_6510s_map_port_sids_mailbox_and_the_rest_of_io)
{
    SoundCard c;
    c.write(SoundCard::MBOUT, 0x42);
    start(c, 0x1000,
          {
              0xA9, 0x2F,       // LDA #$2F
              0x85, 0x00,       // STA $00       DDR
              0xA9, 0x34,       // LDA #$34
              0x85, 0x01,       // STA $01       I/O out
              0xA9, 0x5A,       // LDA #$5A
              0x8D, 0x00, 0xD4, // STA $D400     the RAM under SID A
              0xA9, 0x37,       // LDA #$37
              0x85, 0x01,       // STA $01       I/O in
              0xA9, 0x0F,       // LDA #$0F
              0x8D, 0x18, 0xD4, // STA $D418     SID A's volume
              0x8D, 0x38, 0xD4, // STA $D438     SID B's, at $D420
              0xA9, 0x07,       // LDA #$07
              0x8D, 0x58, 0xD7, // STA $D758     SID A again: it repeats to $D7FF
              0xAD, 0x01, 0xDE, // LDA $DE01
              0x85, 0x31,       // STA $31       the mailbox's status: a byte waiting
              0xAD, 0x00, 0xDE, // LDA $DE00     the host's byte
              0x8D, 0x00, 0xDE, // STA $DE00     back to the host
              0xAD, 0x00, 0xD0, // LDA $D000     no VIC-II
              0x85, 0x30,       // STA $30
              0xA5, 0x01,       // LDA $01
              0x85, 0x32,       // STA $32
              0x02,             // JAM
          });
    CHECK(until_jam(c));
    CHECK(c.cpu().state() == Cpu6502::State::Stopped);
    CHECK_EQ(c.ram()[0xD400], 0x5A);
    CHECK_EQ(c.sid(0)[0x00], 0x00); // not the SID
    CHECK_EQ(c.sid(0)[MODE_VOL], 0x07);
    CHECK_EQ(c.sid(1)[MODE_VOL], 0x0F);
    CHECK_EQ(c.ram()[0xD418], 0x00); // the I/O writes went to I/O only
    CHECK_EQ(c.ram()[0x31], SoundCard::CARD_FROM_HOST);
    CHECK_EQ(c.read(SoundCard::MBIN), 0x42);
    CHECK_EQ(c.ram()[0x30], 0xFF);
    CHECK_EQ(c.ram()[0x32], 0x37); // the port reads back
    CHECK_EQ(c.ram()[0x00], 0x2F); // and $00/$01 reach the RAM under them
    CHECK_EQ(c.ram()[0x01], 0x37);
    CHECK_EQ(c.port_ddr(), 0x2F);

    // CTRL bit 3: SID B at $D500, and $D420 is SID A's again.
    SoundCard d;
    start(d, 0x1000,
          {
              0xA9, 0x0C,       // LDA #$0C
              0x8D, 0x18, 0xD5, // STA $D518
              0xA9, 0x03,       // LDA #$03
              0x8D, 0x38, 0xD4, // STA $D438
              0x02,             // JAM
          },
          SoundCard::CTRL_SID_B_D500);
    CHECK(until_jam(d));
    CHECK_EQ(d.sid(1)[MODE_VOL], 0x0C);
    CHECK_EQ(d.sid(0)[MODE_VOL], 0x03);
}

TEST(cia_timer_a_interrupts_the_6510_every_latch_plus_one_clocks)
{
    SoundCard c;
    c.ram()[0xFFFE] = 0x00; // IRQ: $1100
    c.ram()[0xFFFF] = 0x11;
    uint16_t a = 0x1100;
    for (const unsigned b : {0xADu, 0x0Du, 0xDCu, // LDA $DC0D
                             0xE6u, 0x20u,        // INC $20
                             0xD0u, 0x02u,        // BNE +2
                             0xE6u, 0x21u,        // INC $21
                             0x40u})              // RTI
        c.ram()[a++] = static_cast<uint8_t>(b);
    start(c, 0x1000,
          {
              0xA9, 0x63,       // LDA #99
              0x8D, 0x04, 0xDC, // STA $DC04     latch 99: a period of 100
              0xA9, 0x00,       // LDA #0
              0x8D, 0x05, 0xDC, // STA $DC05     stopped, so it loads the counter too
              0xA9, 0x81,       // LDA #$81
              0x8D, 0x0D, 0xDC, // STA $DC0D     timer A's interrupt on
              0xA9, 0x01,       // LDA #$01
              0x8D, 0x0E, 0xDC, // STA $DC0E     start
              0x58,             // CLI
              0x4C, 0x15, 0x10, // JMP *
          });
    CHECK_EQ(c.timer_latch(), 0xFFFF);
    // 100,000 SID clocks: 1,000 periods, less the setup's 30 cycles
    host(c, ticks_of(100'000, SoundCard::PAL_HZ));
    CHECK_EQ(c.timer_latch(), 99);
    CHECK(c.timer_running());
    const unsigned irqs = c.ram()[0x20] | static_cast<unsigned>(c.ram()[0x21]) << 8;
    CHECK(irqs >= 998 && irqs <= 1000); // a period of 99 would make it 1,010
}

TEST(the_6510s_interrupt_entry_takes_sid_clocks_too)
{
    // The same timer and handler: every cycle the 6510 spends, its 7-cycle
    // interrupt entries included, is a SID clock and a CIA clock.
    SoundCard c;
    c.ram()[0xFFFE] = 0x00;
    c.ram()[0xFFFF] = 0x11;
    uint16_t a = 0x1100;
    for (const unsigned b : {0xADu, 0x0Du, 0xDCu, 0xE6u, 0x20u, 0x40u}) // LDA $DC0D; INC $20; RTI
        c.ram()[a++] = static_cast<uint8_t>(b);
    start(c, 0x1000, {0xA9, 0x63, 0x8D, 0x04, 0xDC, 0xA9, 0x00, 0x8D, 0x05, 0xDC, 0xA9, 0x81, 0x8D, 0x0D, 0xDC, 0xA9,
                      0x01, 0x8D, 0x0E, 0xDC, 0x58, 0x4C, 0x15, 0x10});
    const uint64_t cpu0 = c.cpu().cycles(), sid0 = c.sid_clocks();
    host(c, ticks_of(10'000, SoundCard::PAL_HZ));
    CHECK(c.ram()[0x20] >= 90); // about 100 interrupts
    CHECK_EQ(c.cpu().cycles() - cpu0, c.sid_clocks() - sid0);
}

TEST(cia_timer_a_reloads_from_the_latch_a_new_latch_waits_and_load_strobes)
{
    // Continuous, latch 99: five underflows; the latch to 199 while it runs
    // (taking effect at the next underflow); five more; then CRA = $11, LOAD
    // and start, which reloads at once. The host watches the counter jump up.
    SoundCard c;
    start(c, 0x1000,
          {
              0xA9, 0x63, 0x8D, 0x04, 0xDC, // LDA #99 STA $DC04
              0xA9, 0x00, 0x8D, 0x05, 0xDC, // LDA #0 STA $DC05     stopped: loads the counter
              0xA9, 0x01, 0x8D, 0x0E, 0xDC, // LDA #1 STA $DC0E     start, continuous
              0xA2, 0x05,                   // LDX #5
              0xAD, 0x0D, 0xDC,             // LDA $DC0D           wait for an underflow
              0x29, 0x01,                   // AND #1
              0xF0, 0xF9,                   // BEQ the LDA
              0xCA, 0xD0, 0xF6,             // DEX BNE the LDA
              0xA9, 0xC7, 0x8D, 0x04, 0xDC, // LDA #199 STA $DC04  running: the latch only
              0xA2, 0x05,                   // LDX #5
              0xAD, 0x0D, 0xDC, 0x29, 0x01, 0xF0, 0xF9, 0xCA, 0xD0, 0xF6,
              0xA2, 0x20, 0xCA, 0xD0, 0xFD, // LDX #32 DEX BNE: into the period
              0xA9, 0x11, 0x8D, 0x0E, 0xDC, // LDA #$11 STA $DC0E  LOAD and start
              0x4C, 0x40, 0x10,             // JMP *
          },
          0);
    struct Jump
    {
        uint64_t at;
        unsigned from, to;
    };
    std::vector<Jump> jumps;
    unsigned last = c.timer();
    for (unsigned i = 0; i < 4000; ++i)
    {
        c.advance_clocks(1); // a SID clock at a time
        if (c.timer() > last)
            jumps.push_back({c.sid_clocks(), last, c.timer()});
        last = c.timer();
    }
    // When each reload happened, to the clock (the counter has counted on
    // by however far the instruction ran past it), and the periods between:
    // -1 marks the strobe, which reloads mid-period.
    std::vector<long> seq;
    uint64_t prev = 0;
    for (size_t k = 0; k < jumps.size(); ++k)
    {
        const Jump &j = jumps[k];
        const unsigned latch = j.to <= 99 ? 99 : 199;
        const uint64_t when = j.at - (latch - j.to);
        if (j.from > 8)
            seq.push_back(-1);
        else if (k)
            seq.push_back(static_cast<long>(when - prev));
        prev = when;
    }
    // Five periods of 100 (the fifth runs out after the latch became 199:
    // a new latch waits for the underflow), four of 200, the strobe, 200s.
    CHECK(seq.size() >= 12);
    for (size_t k = 0; k < seq.size(); ++k)
        CHECK_EQ(seq[k], k < 5 ? 100L : k < 9 ? 200L : k == 9 ? -1L : 200L);
}

TEST(cia_one_shot_stops_and_reading_icr_acknowledges)
{
    SoundCard c;
    start(c, 0x1000,
          {
              0xA9, 0x63,       // LDA #99
              0x8D, 0x04, 0xDC, // STA $DC04
              0xA9, 0x00,       // LDA #0
              0x8D, 0x05, 0xDC, // STA $DC05
              0xA9, 0x09,       // LDA #$09
              0x8D, 0x0E, 0xDC, // STA $DC0E     start, one-shot
              0xA2, 0x40,       // LDX #$40      wait: 64 x 5 clocks
              0xCA,             // DEX
              0xD0, 0xFD,       // BNE *-1
              0xAD, 0x0D, 0xDC, // LDA $DC0D     the flag, no interrupt (the mask is clear)
              0x85, 0x40,       // STA $40
              0xAD, 0x0D, 0xDC, // LDA $DC0D     gone
              0x85, 0x41,       // STA $41
              0x02,             // JAM
          });
    CHECK(until_jam(c));
    CHECK(c.cpu().state() == Cpu6502::State::Stopped);
    CHECK_EQ(c.ram()[0x40], 0x01);
    CHECK_EQ(c.ram()[0x41], 0x00);
    CHECK(!c.timer_running());
    CHECK_EQ(c.timer(), 99); // reloaded, then stopped
    CHECK_EQ(c.timer_flags(), 0x00);
}

TEST(the_frame_interrupt_comes_once_a_frame_until_de03_is_cleared)
{
    // $1100: LDA #1 STA $DE03 (clear), INC $20, RTI. Main: $DE04 = 1, CLI, JMP *.
    for (const bool ntsc : {false, true})
    {
        SoundCard c;
        c.ram()[0xFFFE] = 0x00;
        c.ram()[0xFFFF] = 0x11;
        uint16_t a = 0x1100;
        for (const unsigned b : {0xA9u, 0x01u, 0x8Du, 0x03u, 0xDEu, 0xE6u, 0x20u, 0x40u})
            c.ram()[a++] = static_cast<uint8_t>(b);
        start(c, 0x1000, {0xA9, 0x01, 0x8D, 0x04, 0xDE, 0x58, 0x4C, 0x06, 0x10},
              ntsc ? SoundCard::CTRL_NTSC : 0);
        const uint32_t hz = ntsc ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ;
        const uint32_t frame = ntsc ? SoundCard::FRAME_NTSC : SoundCard::FRAME_PAL;
        host(c, ticks_of(100ull * frame + frame / 2, hz));
        CHECK_EQ(c.ram()[0x20], 100);
        CHECK(c.frame_enabled());
        CHECK_EQ(c.timer_flags(), 0x00); // CIA 1 not involved
    }
}

TEST(the_frame_latch_is_de03_bit_0_and_neither_cias_icr_nor_the_vic_reach_it)
{
    SoundCard c;
    c.ram()[0xFFFE] = 0x00; // an interrupt would land on the JAM at $1100
    c.ram()[0xFFFF] = 0x11;
    c.ram()[0x1100] = 0x02;
    start(c, 0x1000,
          {
              0xAD, 0x03, 0xDE, // LDA $DE03     no frame yet: $00
              0x85, 0x40,       // STA $40
              0xA9, 0xFF,       // LDA #$FF
              0x8D, 0x1A, 0xD0, // STA $D01A     the VIC-II's enable: nothing here
              0x58,             // CLI
              0xA2, 0x10,       // LDX #$10      wait over a frame: 16 x 256 x 5 clocks
              0xA0, 0x00,       // LDY #0
              0x88,             // DEY
              0xD0, 0xFD,       // BNE *-1
              0xCA,             // DEX
              0xD0, 0xF8,       // BNE *-6
              0x78,             // SEI
              0xAD, 0x0D, 0xDC, // LDA $DC0D     CIA 1's ICR: not the frame's
              0xAD, 0x19, 0xD0, // LDA $D019     the VIC-II's: $FF, as on main
              0x85, 0x44,       // STA $44
              0xAD, 0x03, 0xDE, // LDA $DE03     latched, its interrupt off: $01
              0x85, 0x41,       // STA $41
              0xA9, 0x01,       // LDA #1
              0x8D, 0x03, 0xDE, // STA $DE03     cleared
              0xAD, 0x03, 0xDE, // LDA $DE03
              0x85, 0x42,       // STA $42
              0xAD, 0x04, 0xDE, // LDA $DE04     off: $00
              0x85, 0x43,       // STA $43
              0x02,             // JAM
          });
    CHECK(until_jam(c));
    CHECK(c.cpu().state() == Cpu6502::State::Stopped);
    CHECK(c.cpu().regs().pc != 0x1101); // not by an interrupt
    CHECK_EQ(c.ram()[0x40], 0x00);
    CHECK_EQ(c.ram()[0x41], 0x01);
    CHECK_EQ(c.ram()[0x42], 0x00);
    CHECK_EQ(c.ram()[0x43], 0x00);
    CHECK_EQ(c.ram()[0x44], 0xFF);
}

TEST(d012_and_d011_bit_7_read_the_raster_line_with_frameen_bit_1)
{
    // FRAMEEN = 2; wait for line 256+ ($D011 bit 7), note $D012; wait for it to clear, note $D012 again.
    for (const bool ntsc : {false, true})
    {
        SoundCard c;
        start(c, 0x1000,
              {
                  0xA9, 0x02,       // LDA #2
                  0x8D, 0x04, 0xDE, // STA $DE04    the raster line shown, no interrupt
                  0x2C, 0x11, 0xD0, // BIT $D011
                  0x10, 0xFB,       // BPL *-3      to line 256
                  0xAD, 0x12, 0xD0, // LDA $D012
                  0x85, 0x40,       // STA $40
                  0x2C, 0x11, 0xD0, // BIT $D011
                  0x30, 0xFB,       // BMI *-3      to line 0
                  0xAD, 0x12, 0xD0, // LDA $D012
                  0x85, 0x41,       // STA $41
                  0xAD, 0x12, 0xD0, // LDA $D012    wait for line 100
                  0xC9, 0x64,       // CMP #100
                  0xD0, 0xF9,       // BNE *-5
                  0xAD, 0x11, 0xD0, // LDA $D011
                  0x85, 0x42,       // STA $42
                  0x02,             // JAM
              },
              ntsc ? SoundCard::CTRL_NTSC : 0);
        CHECK(until_jam(c));
        CHECK(c.cpu().state() == Cpu6502::State::Stopped);
        CHECK(c.ram()[0x40] <= 1);  // line 256 or 257, as the 4-cycle BIT lands
        CHECK(c.ram()[0x41] <= 1);  // line 0 or 1
        CHECK_EQ(c.ram()[0x42], 0x7F);
        CHECK(c.raster_shown());
        CHECK(!c.frame_enabled());
    }
}

TEST(without_frameen_bit_1_d011_and_d012_read_ff)
{
    SoundCard c;
    start(c, 0x1000,
          {
              0xA2, 0x00,       // LDX #0       over a frame: note $D012 and $D011 at 256 points
              0xAD, 0x12, 0xD0, // LDA $D012
              0x2D, 0x11, 0xD0, // AND $D011
              0x9D, 0x00, 0x20, // STA $2000,X
              0xA0, 0x10,       // LDY #16
              0x88,             // DEY
              0xD0, 0xFD,       // BNE *-1
              0xE8,             // INX
              0xD0, 0xEF,       // BNE to the LDA
              0x02,             // JAM
          });
    CHECK(until_jam(c));
    CHECK(c.cpu().state() == Cpu6502::State::Stopped);
    unsigned ff = 0;
    for (unsigned i = 0; i < 256; ++i)
        ff += c.ram()[0x2000 + i] == 0xFF ? 1 : 0;
    CHECK_EQ(ff, 256u);
    CHECK(!c.raster_shown());
}

TEST(the_raster_line_stays_in_the_frame_when_ctrl_changes_the_clock)
{
    // Early in a PAL frame (19,656 clocks), switch to NTSC (17,095) without RESET.
    SoundCard c;
    start(c, 0x1000, {0xA9, 0x02, 0x8D, 0x04, 0xDE, 0x4C, 0x05, 0x10}); // FRAMEEN = 2; JMP *
    host(c, ticks_of(2'000, SoundCard::PAL_HZ));
    c.write(SoundCard::CTRL, SoundCard::CTRL_RUN | SoundCard::CTRL_NTSC);
    for (unsigned i = 0; i < 400; ++i)
    {
        const unsigned line = c.raster_line();
        const unsigned seen = c.cpu_bus().peek(0xD012) | (c.cpu_bus().peek(0xD011) & 0x80u) << 1;
        CHECK(line < SoundCard::LINES_NTSC);
        CHECK_EQ(seen, line);
        if (line >= SoundCard::LINES_NTSC)
            break;
        host(c, host_cycles(50 * 7));
    }
}

TEST(ctrl_reset_restarts_the_6510_and_the_cia)
{
    SoundCard c;
    start(c, 0x1000, {0xA9, 0x01, 0x8D, 0x0E, 0xDC, 0x4C, 0x05, 0x10}); // start timer A; JMP *
    CHECK(host_until(c, [&] { return c.timer_running(); }, "timer A started"));
    CHECK(c.timer_running());
    c.write(SoundCard::CTRL, SoundCard::CTRL_RESET); // stopped, and reset
    CHECK(!c.timer_running());
    CHECK_EQ(c.cpu().regs().pc, 0x1000);
    CHECK_EQ(c.cpu_resets(), 2u);
}

TEST(ctrl_reset_clears_frameen_and_the_frame_latch)
{
    SoundCard c;
    start(c, 0x1000, {0xA9, 0x03, 0x8D, 0x04, 0xDE, 0x4C, 0x05, 0x10}); // FRAMEEN = 3 (I set: no interrupt); JMP *
    CHECK(host_until(c, [&] { return (c.frame_flags() & 0x01) != 0; }, "the frame latch")); // past a frame
    CHECK(c.frame_enabled());
    CHECK(c.raster_shown());
    CHECK_EQ(c.frame_flags(), 0x01);
    c.write(SoundCard::CTRL, SoundCard::CTRL_RESET);
    CHECK(!c.frame_enabled());
    CHECK(!c.raster_shown());
    CHECK_EQ(c.frame_flags(), 0x00);
    CHECK_EQ(c.raster_line(), 0u); // the frame starts over
    c.write(SoundCard::CTRL, SoundCard::CTRL_RUN); // I/O in by the port's pull-ups
    CHECK_EQ(c.cpu_bus().peek(0xD012), 0xFF);
    CHECK_EQ(c.cpu_bus().peek(0xD011), 0xFF);
}

TEST(only_one_per_machine)
{
    std::string error;
    auto m = Machine::build("cpu w65c02s\nnorthbridge backplane\nram 00000-FFFFF module=0\n"
                            "sound 500-57F space=io\nsound 480-4FF space=io\n",
                            "two.machine", {}, error);
    CHECK(m == nullptr);
    CHECK(error.find("sound: only one per machine") != std::string::npos);
}

TEST(a_single_tick_of_a_year_keeps_the_sid_clock_exact)
{
    // The crystal is a clock domain on the master tick (128-bit arithmetic, nothing carried): a year in one step
    // comes to exactly a year of SID clocks, at both clocks, and a second more in two steps to the same as one.
    for (const bool ntsc : {false, true})
    {
        SoundCard c;
        if (ntsc)
            c.write(SoundCard::CTRL, SoundCard::CTRL_NTSC);
        const uint64_t year = 365ull * 86'400;
        c.advance_to(ticks(seconds(year)));
        CHECK_EQ(c.sid_clocks(), uint64_t{ntsc ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ} * year);
        c.advance_to(ticks(seconds(year)) + ticks(ms(500)) + 1); // and a second more, in two steps, the same as one
        c.advance_to(ticks(seconds(year + 1)));
        CHECK_EQ(c.sid_clocks(), uint64_t{ntsc ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ} * (year + 1));
    }
}

#ifdef EMU_FAULT_HOOKS
TEST(a_test_fault_in_the_cards_ram_reads_wrong_for_every_reader)
{
    // hw/diag.md's answer 8 (D2): set_ram_fault(), a test-only hook, makes one byte read with a bit forced, for the
    // host's RAMDATA and the 6510's alike; writes store as ever, and clear_ram_fault() takes it off.
    SoundCard c;
    c.ram()[0x5678] = 0x00;
    c.set_ram_fault(0x5678, 0xFF, 0x04); // bit 2 stuck at 1
    c.write(SoundCard::RAMADDR, 0x78);
    c.write(SoundCard::RAMADDR + 1, 0x56);
    CHECK_EQ(c.peek(SoundCard::RAMDATA), 0x04);
    CHECK_EQ(c.read(SoundCard::RAMDATA), 0x04);
    CHECK_EQ(c.ram()[0x5678], 0x00); // what is stored is as written
    // The 6510: LDA $5678; STA $DE00 (to the host); JMP *.
    start(c, 0x1000, {0xAD, 0x78, 0x56, 0x8D, 0x00, 0xDE, 0x4C, 0x06, 0x10});
    CHECK(host_until(c, [&] { return (c.peek(SoundCard::STATUS) & SoundCard::STATUS_TO_HOST) != 0; }, "the 6510's byte in MBIN"));
    CHECK_EQ(c.read(SoundCard::MBIN), 0x04);
    c.set_ram_fault(0x5678, 0xFE, 0x00); // bit 0 stuck at 0
    c.ram()[0x5678] = 0xFF;
    c.write(SoundCard::RAMADDR, 0x78);
    c.write(SoundCard::RAMADDR + 1, 0x56);
    CHECK_EQ(c.read(SoundCard::RAMDATA), 0xFE);
    c.write(SoundCard::RAMADDR, 0x79); // the next byte is as it is
    c.ram()[0x5679] = 0xFF;
    CHECK_EQ(c.read(SoundCard::RAMDATA), 0xFF);
    c.clear_ram_fault();
    c.write(SoundCard::RAMADDR, 0x78);
    CHECK_EQ(c.read(SoundCard::RAMDATA), 0xFF);
}
#endif

int main()
{
    return run_all();
}

TEST(a_write_to_de02_stops_the_6510_itself)
{
    // A one-shot ends this way: the SIDs are the host's again, as after a reset.
    SoundCard c;
    start(c, 0x1000, {0xE6, 0x10, 0xA5, 0x10, 0xC9, 0x05, 0xD0, 0xF8, // INC $10; LDA $10; CMP #5; BNE
                      0x8D, 0x02, 0xDE,                                  // STA $DE02
                      0xE6, 0x11, 0x4C, 0x0B, 0x10});                    // INC $11; JMP (back to INC)
    CHECK(host_until(c, [&] { return !(c.ctrl() & SoundCard::CTRL_RUN); }, "RUN off by $DE02"));
    CHECK_EQ(c.ctrl() & SoundCard::CTRL_RUN, 0);
    CHECK_EQ(c.ram()[0x10], 5);
    CHECK_EQ(c.ram()[0x11], 0); // nothing after the write ran
    c.write(VOICE1_FREQ_LO, 0x34); // and the host has the SIDs
    CHECK_EQ(c.sid(0)[VOICE1_FREQ_LO], 0x34);
}
