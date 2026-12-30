/**
 * @file test_session.cpp
 * @brief Session (session.h): the WebUI's core, driven as the browser will.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The backplane machine with the BIOS, run in budgets of one 60 Hz frame
 * at 7.16 MHz, talked to only through Session: serial in and out, the
 * panel's switches and keys, the card's SPI registers, the lamps and the
 * trace ring. Without the kit's BIOS (cmake/roms.cmake) the suite skips.
 * And a break on the serial line (send_break(), the apps' Send Break: ooe-6502 issue 64), in order with the keys.
 */

#include "harness.h"
#include "perf_ledger.h"
#include "scratch.h"
#include "test_support.h"

#include "flash.h"
#include "serial_card.h"
#include "session.h"
#include "sound_card.h"
#include "usb_card.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    /// @return the path of `name` in the suite's scratch directory (scratch.h)
    std::string tmp(const std::string &name)
    {
        static const ScratchDir dir("test_session");
        return dir.file(name);
    }

    /// The video card's whole frames in Apple II mode's second of cycles (1,020,484) run at `s`'s clock (7 at 8.18 MHz)
    uint64_t apple_native(const Session &s) { return 1'020'484 / cycles(video_frames(1), s); }
    const std::string GREETING = "\rBACKPLANE BIOS 0.26\r\\\r";
    const std::string MACHINE = EMU_MACHINE_DIR "/backplane.machine";

    std::unique_ptr<Session> open(const std::string &machine = MACHINE)
    {
        std::string error;
        auto s = Session::create({machine, EMU_BIOS_ROM, EMU_BIOS_ROM ".lbl"}, error);
        if (!s)
            std::printf("  %s\n", error.c_str());
        return s;
    }

    /// Frames until the output (accumulated in `out`) contains `want`.
    bool run_until(Session &s, std::string &out, const std::string &want, int limit = 60)
    {
        for (int i = 0; i < limit; ++i)
        {
            run_for(s, frames(1));
            out += s.take_output();
            if (out.find(want) != std::string::npos)
                return true;
        }
        std::printf("  never saw '%s' in '%s'\n", want.c_str(), out.c_str());
        return false;
    }

    /// A monitor store's line answered: the old byte ("\rADDR: xx") and the next line begun (its CR), the store
    /// done. `addr` as the monitor prints it (four hex digits, capitals).
    bool stored(Session &s, std::string &out, const std::string &addr, int limit = 60)
    {
        const std::string answer = "\r" + addr + ": ";
        for (int i = 0; i <= limit; ++i)
        {
            const size_t at = out.find(answer);
            if (at != std::string::npos && out.find('\r', at + answer.size()) != std::string::npos)
                return true;
            run_for(s, frames(1));
            out += s.take_output();
        }
        std::printf("  never saw the store at %s answered in '%s'\n", addr.c_str(), out.c_str());
        return false;
    }

    /// The monitor's key wait round `n` times (GETKEY's poll, from its label), an instruction at a time: a wait for
    /// nothing (no key, no break-in), bounded by the loop's passes, not by a time. @return false if a run stopped
    /// short (halted, stopped) or the loop was never reached
    bool polls(Session &s, unsigned n = 3)
    {
        uint16_t wait = 0;
        if (!s.resolve("GETKEY", wait))
            return false;
        for (unsigned i = 0; i < n; ++i)
        {
            int k = 0;
            do
            {
                if (s.run(1).why != Session::Stop::Budget)
                    return false;
            } while (s.regs().pc != wait && ++k < 100'000);
            if (s.regs().pc != wait)
                return false;
        }
        return true;
    }

    /// Booted to the monitor's prompt, output drained.
    std::unique_ptr<Session> booted()
    {
        auto s = open();
        std::string out;
        if (s && !run_until(*s, out, GREETING))
            return nullptr;
        return s;
    }

    std::string write_machine(const std::string &name, const std::string &text)
    {
        const std::string path = tmp(name);
        std::ofstream(path) << text;
        return path;
    }
} // namespace

TEST(boots_the_bios_in_frame_budgets)
{
    auto s = open();
    REQUIRE(s != nullptr);
    CHECK(s->has_card());
    std::string out;
    int taken = 0;
    for (; taken < 30 && out.find(GREETING) == std::string::npos; ++taken)
    {
        const uint64_t frame = cycles(frames(1), *s);
        const Session::RunResult r = s->run(frame);
        CHECK(r.why == Session::Stop::Budget);
        CHECK(r.cycles >= frame && r.cycles < frame + 16); // at most one instruction over
        out += s->take_output();
    }
    CHECK_EQ(out, GREETING);
    perf_record("session.boot_to_greeting", static_cast<uint64_t>(taken), "frames");
    CHECK(taken < 15);                                      // the budget in time: a quarter second
    CHECK_EQ(s->take_output(), std::string());              // taken means gone
}

TEST(serial_round_trip_through_the_monitor)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    s->send("C680.C684\r");
    std::string out;
    CHECK(run_until(*s, out, "C680: 00 01 02 7F 7F"));
}

// Guards the apps' Send Break (⌘. in the COM1 window, ooe-6502 issue 64) not reaching COM1 as a break, or reaching it
// out of turn with the keys typed around it: OODOS 2.14 ends COM1's program on LSR's break bit (oodos issue 174).
// Halted, so the monitor reads none of it: the UART's FIFO holds what came, in order.
TEST(a_break_reaches_com1_as_a_0_byte_with_lsrs_break_bit_in_order_with_the_keys)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    auto *card = dynamic_cast<SerialCard *>(s->device("serial"));
    REQUIRE(card != nullptr);
    UartChannel &com1 = card->com(0);
    s->set_panel(true, false);
    for (int i = 0; i < 10 && !s->halted(); ++i)
        run_for(*s, frames(1));
    REQUIRE(s->halted());
    s->send("A");
    s->send_break();
    s->send("B");
    for (int i = 0; i < 20 && com1.rx_count() < 3; ++i)
        run_for(*s, frames(1)); // halted: no cycles, but each run offers the next of them
    REQUIRE(com1.rx_count() == 3);
    CHECK_EQ(com1.read(UartChannel::RBR), 'A');
    CHECK(com1.read(UartChannel::LSR) & UartChannel::LSR_BI);
    CHECK_EQ(com1.read(UartChannel::RBR), 0);
    CHECK(!(com1.read(UartChannel::LSR) & UartChannel::LSR_BI));
    CHECK_EQ(com1.read(UartChannel::RBR), 'B');
}

TEST(halt_switch_cont_and_run_through_the_panel)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    s->set_panel(true, false);
    Session::RunResult r = run_for(*s, frames(1));
    CHECK(r.why == Session::Stop::Halted);
    CHECK_EQ(r.cycles, 0u);
    CHECK(s->halted());
    CHECK_EQ(s->card_read(ConsoleCard::STATUS) & ConsoleCard::HALTED, ConsoleCard::HALTED);

    const uint64_t before = s->cycles();
    s->press(ConsoleCard::CONT);                            // S INST: one instruction
    r = run_for(*s, frames(1));
    CHECK(r.why == Session::Stop::Halted);
    CHECK(r.cycles >= 2 && r.cycles <= 7);
    CHECK_EQ(s->cycles(), before + r.cycles);

    s->set_panel(false, false);                             // ENABLE, then CONT: runs on
    s->press(ConsoleCard::CONT);
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Budget);
    CHECK(!s->halted());
}

TEST(a_breakpoint_on_a_label_through_the_spi_registers)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    uint16_t echo = 0;
    REQUIRE(s->resolve("ECHO", echo));
    uint16_t hex = 0;
    CHECK(s->resolve("$ECHO", hex) == false);               // `$` means hex, and ECHO is not
    CHECK(s->resolve("$C8AB", hex) && hex == 0xC8AB);
    CHECK(!s->resolve("NOWHERE", hex));

    const uint32_t phys = s->physical(echo);
    CHECK_EQ(phys >> 12, 0xFCu);                            // W3: RAM block 63
    for (uint8_t i = 0; i < 3; ++i)
        s->card_write(static_cast<uint8_t>(ConsoleCard::BPADDR + i), static_cast<uint8_t>(phys >> (8 * i)));
    s->card_write(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_FETCH);
    CHECK(polls(*s)); // nothing typed: the monitor's key wait goes round, no echo, no halt

    s->send("A");
    Session::RunResult r;
    for (int i = 0; i < 10 && r.why != Session::Stop::Halted; ++i)
        r = run_for(*s, frames(1));
    CHECK(r.why == Session::Stop::Halted);
    CHECK_EQ(s->regs().pc, echo);
    CHECK_EQ(s->card_read(ConsoleCard::STATUS), ConsoleCard::HALTED | ConsoleCard::HIT);
    CHECK_EQ(s->regs().a, 'A');                             // the key it is about to echo
}

TEST(output_reaches_the_screen_while_halted)
{
    // Halt just after ECHO stores to COM1's THR (a breakpoint on ECHOED, the instruction after the store,
    // whatever the wait for THRE before it took): the character must still arrive, though the CPU will not
    // run again until CONT.
    auto s = booted();
    REQUIRE(s != nullptr);
    uint16_t echoed = 0;
    REQUIRE(s->resolve("ECHOED", echoed));
    const uint32_t phys = s->physical(echoed);
    for (uint8_t i = 0; i < 3; ++i)
        s->card_write(static_cast<uint8_t>(ConsoleCard::BPADDR + i), static_cast<uint8_t>(phys >> (8 * i)));
    s->card_write(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_FETCH);
    s->send("Z");
    std::string out;
    for (int i = 0; i < 10 && !s->halted(); ++i)
    {
        run_for(*s, frames(1));
        out += s->take_output();
    }
    REQUIRE(s->halted());
    for (int i = 0; i < 10 && out.empty(); ++i) // halted: no cycles, but the screen catches up
    {
        run_for(*s, frames(1));
        out += s->take_output();
    }
    CHECK_EQ(out, std::string("Z"));
}

TEST(the_card_interrupt_ends_a_wai)
{
    // The BIOS runs with I set, so an IRQ only ends WAI; then STP.
    auto s = booted();
    REQUIRE(s != nullptr);
    s->card_write(ConsoleCard::IEN, 0x01);
    s->send("300: CB DB\r300R\r");                          // WAI; STP
    for (int i = 0; i < 60 && !s->waiting(); ++i)           // the line taken, the program run to its WAI
        CHECK(run_for(*s, frames(1)).why == Session::Stop::Budget);
    REQUIRE(s->waiting());
    CHECK_EQ(s->regs().pc, 0x301);
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Budget); // waiting
    CHECK(!s->irq());
    s->press(ConsoleCard::LOAD_ADRS);                       // a key press: ISR, IRQH bit 6
    CHECK(s->irq());                                        // the IRQ lamp
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Stopped);
    CHECK(s->irq());                                        // nothing acknowledged it
}

TEST(a_step_on_a_wai_waits_for_the_interrupt_and_stops_on_the_next_instruction)
{
    // An idle OODOS 2.x sits in WAI: a step that ran one idle cycle left it there, its timer never due.
    auto s = booted();
    REQUIRE(s != nullptr);
    s->send("300: CB DB\r300R\r");                          // WAI; STP (the BIOS has I set)
    for (int i = 0; i < 60 && !s->waiting(); ++i)           // the line taken, the program run to its WAI
        CHECK(run_for(*s, frames(1)).why == Session::Stop::Budget);
    REQUIRE(s->waiting());
    s->set_panel(true, false);
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Halted);
    s->press(ConsoleCard::CONT);                            // S INST
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Budget); // the step waits, the clock running
    CHECK(s->waiting());                                    // still in WAI, and nothing that could end it
    CHECK(!s->irq());
    s->card_write(ConsoleCard::IEN, 0x01);                  // (on before CONT, CONT's own press would end it)
    s->press(ConsoleCard::LOAD_ADRS);                       // the card's interrupt ends the WAI
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Halted);
    CHECK_EQ(s->regs().pc, 0x301);                          // on the STP, not past it
    CHECK(!s->stopped());
    s->press(ConsoleCard::CONT);                            // the next step is the STP
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Stopped);
}

TEST(lamps_glow_while_running_and_freeze_when_halted)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    CHECK_EQ(s->lights().addr[19], 0.0f);                   // off by default
    s->set_lights(true);
    run_for(*s, frames(1));
    ConsoleCard::Lights l = s->lights();
    // The monitor polls COM1's LSR ($0C305: A16-A19 low) from code at $FC8xx (high).
    CHECK(l.addr[19] > 0.5f && l.addr[19] < 1.0f);
    CHECK_EQ(l.addr[16], l.addr[19]);
    CHECK(l.sync > 0.1f && l.sync < 0.5f);

    s->set_panel(true, false);
    run_for(*s, frames(1));
    l = s->lights();
    for (float a : l.addr)
        CHECK(a == 0.0f || a == 1.0f);                      // one cycle, latched
}

TEST(trace_ring_keeps_the_newest_cycles)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    std::vector<Session::TraceRow> rows(100);
    CHECK_EQ(s->trace(rows.data(), rows.size()), 0u);       // off: nothing
    s->set_trace(true, 64);
    s->run(1000);
    CHECK_EQ(s->trace(rows.data(), rows.size()), 64u);
    CHECK(rows[63].cycle <= s->cycles());
    CHECK(rows[63].cycle > s->cycles() - 16);               // the newest is the last
    unsigned fetches = 0;
    for (size_t i = 0; i < 64; ++i)
    {
        if (i > 0)
            CHECK(rows[i].cycle > rows[i - 1].cycle);       // oldest first
        if (rows[i].flags & Session::TRACE_SYNC)
        {
            ++fetches;
            CHECK_EQ(rows[i].physical, 0xF0000u | rows[i].cpu); // W3 = block 63: $FC000 + (cpu - $C000)
            CHECK_EQ(rows[i].module, 0xD);                       // memory by address: the bridge's ID
        }
    }
    CHECK(fetches > 5);
    CHECK_EQ(s->trace(rows.data(), 3), 3u);                 // fewer than kept: the newest three
    CHECK(rows[2].cycle > s->cycles() - 16);

    std::string error;
    REQUIRE(s->power_cycle(error));                         // a new machine: none of the old one's cycles
    s->run(10);
    const size_t n = s->trace(rows.data(), rows.size());
    CHECK(n > 0 && n < 64);                                 // still on, and only the new machine's
    for (size_t i = 0; i < n; ++i)
        CHECK(rows[i].cycle <= s->cycles());
}

TEST(start_and_power_cycle)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    std::string out;
    s->send("300: 42\r");
    REQUIRE(stored(*s, out, "0300"));                       // the monitor answers with the old byte, and stores
    CHECK_EQ(s->peek(0x0300), 0x42);
    s->set_switches(0x12345);

    s->start();                                             // the hard reset: RAM stays
    out.clear();
    CHECK(run_until(*s, out, GREETING));
    CHECK_EQ(s->peek(0x0300), 0x42);

    std::string error;
    CHECK(s->power_cycle(error));                           // RAM forgets; switches do not
    CHECK_EQ(s->peek(0x0300), 0x00);
    CHECK_EQ(s->card_read(ConsoleCard::SWR + 2), 0x01);
    out.clear();
    CHECK(run_until(*s, out, GREETING));
}

TEST(the_video_card_keeps_the_callers_clock_across_a_power_cycle)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    REQUIRE(s->video() != nullptr);
    s->set_cpu_rate(1'020'484);              // the panel's slowest clock: a second is 1,020,484 cycles
    uint64_t before = s->video()->frames();
    run_for(*s, seconds(1));
    const uint64_t slow = s->video()->frames() - before;
    CHECK(slow == 59 || slow == 60);       // 59.94 Hz
    std::string error;
    REQUIRE(s->power_cycle(error));
    before = s->video()->frames();         // a new card
    run_for(*s, seconds(1));               // still the caller's clock
    const uint64_t after = s->video()->frames() - before;
    CHECK(after == 59 || after == 60);     // at native time it would be 7
    s->set_cpu_rate(0);
    before = s->video()->frames();
    s->run(1'020'484);                     // the slow clock's second of cycles, at native time
    const uint64_t native = s->video()->frames() - before;
    CHECK(native == apple_native(*s) || native == apple_native(*s) + 1); // 0: the card's own native clock, 7.48 frames
}

TEST(the_sound_cards_audio_keeps_real_time_and_outlasts_a_power_cycle)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    REQUIRE(s->sound_device() != nullptr);
    std::vector<float> out(2 * 48'000);
    CHECK_EQ(s->take_audio(out.data(), 48'000), 0u); // not asked for: none
    s->set_audio_rate(48'000);
    s->set_cpu_rate(1'020'484);
    run_for(*s, ms(250)); // a quarter second at the slowest clock
    const size_t quarter = s->take_audio(out.data(), 48'000);
    CHECK(quarter >= 11'999 && quarter <= 12'000); // the card keeps the caller's time
    std::string error;
    REQUIRE(s->power_cycle(error));
    CHECK_EQ(s->audio_rate(), 48'000u);
    run_for(*s, ms(250));
    const size_t again = s->take_audio(out.data(), 48'000); // a new card, still making it
    CHECK(again >= 11'999 && again <= 12'000);
    s->set_audio_rate(0);
    run_for(*s, ms(250));
    CHECK_EQ(s->take_audio(out.data(), 48'000), 0u);
}

namespace
{
    /// A two-song PSID of our own: init stores the song at $C000 and sets volume 15; play INCs $D400.
    std::vector<uint8_t> two_song_sid()
    {
        std::vector<uint8_t> b(0x7C, 0);
        auto put16 = [&](size_t at, unsigned v) {
            b[at] = static_cast<uint8_t>(v >> 8);
            b[at + 1] = static_cast<uint8_t>(v);
        };
        b[0] = 'P', b[1] = 'S', b[2] = 'I', b[3] = 'D';
        put16(0x04, 2), put16(0x06, 0x7C), put16(0x08, 0x1000), put16(0x0A, 0x1000), put16(0x0C, 0x1009);
        put16(0x0E, 2), put16(0x10, 1), put16(0x76, 0x0014);
        const std::string name = "Two Songs";
        std::copy(name.begin(), name.end(), b.begin() + 0x16);
        for (const int x : {0x8D, 0x00, 0xC0, 0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0x60, 0xEE, 0x00, 0xD4, 0x60})
            b.push_back(static_cast<uint8_t>(x));
        return b;
    }
} // namespace

TEST(a_sid_tune_plays_on_the_card_changes_song_stops_and_goes_with_a_power_cycle)
{
    // The file goes to the card's tune player (the firmware's, outside the bus), on its 6510 and SIDs (the card's
    // own chips).
    auto s = booted();
    REQUIRE(s != nullptr);
    SoundCard3 *card = s->sound_device();
    REQUIRE(card != nullptr);
    std::string error;
    REQUIRE(s->play_sid(two_song_sid(), 0, error));
    REQUIRE(s->sid() != nullptr);
    CHECK_EQ(s->sid()->name, std::string("Two Songs"));
    CHECK_EQ(s->sid_song(), 1u);
    run_for(*s, ms(200)); // a fifth of a second: ten frames on the card
    CHECK(s->tune_playing());
    const SoundCard &chips = card->chips();
    CHECK_EQ(chips.sid(0)[0x18], 0x0F);
    const uint8_t frames = chips.sid(0)[0x00];
    CHECK(frames >= 9 && frames <= 10);
    CHECK_EQ(chips.ram()[0xC000], 0);
    CHECK(s->sound_chips() == &chips);

    REQUIRE(s->play_song(2, error));
    CHECK_EQ(s->sid_song(), 2u);
    for (int i = 0; i < 100 && chips.ram()[0xC000] != 1; ++i) // the player's init for song 2
        run_for(*s, ms(1));
    CHECK_EQ(chips.ram()[0xC000], 1); // init again, with song 2 in A
    CHECK(chips.sid(0)[0x00] <= 1);  // from silence again
    CHECK(!s->play_song(3, error));
    CHECK(!error.empty());

    CHECK(!s->play_sid({1, 2, 3}, 0, error)); // not a .sid: the tune playing stays
    CHECK_EQ(s->sid()->name, std::string("Two Songs"));
    CHECK(s->tune_playing());

    s->stop_sid();
    CHECK(s->sid() == nullptr);
    CHECK(!s->tune_playing());
    CHECK_EQ(chips.sid(0)[0x18], 0);

    REQUIRE(s->play_sid(two_song_sid(), 2, error));
    REQUIRE(s->power_cycle(error));
    CHECK(s->sid() == nullptr); // a new card, no tune on it
    REQUIRE(s->sound_device() != nullptr);
    CHECK(!s->tune_playing());
}

TEST(the_speaker_and_the_sound_card_mix_into_the_same_stream)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    std::string out;
    run_for(*s, ms(5'100)); // past the boot splash and the card's boot sound
    s->set_audio_rate(48'000);
    // The card's tone generator, from the monitor: a BEEP record (1,000 Hz for 10 s, the default volume) typed
    // into CMD a byte a line, as a bare-metal program writes it...
    for (const char *line : {"C503: 60\r", "C503: 05\r", "C503: 01\r", "C503: E8\r", "C503: 03\r", "C503: 10\r",
                             "C503: 27\r", "C503: 00\r"})
    {
        s->send(line);
        CHECK(run_until(*s, out, std::string(line).substr(0, 5)));
    }
    std::vector<float> block(2 * 24'000);
    // The RMS of half a second, both sides alike (the beep is mono, and so is the speaker).
    auto rms = [&] {
        double sq = 0;
        size_t n = 0;
        for (int i = 0; i < 30; ++i)
        {
            run_for(*s, frames(1));
            const size_t k = s->take_audio(block.data(), 24'000);
            for (size_t f = 0; f < k; ++f, ++n)
            {
                CHECK_EQ(block[2 * f], block[2 * f + 1]);
                sq += static_cast<double>(block[2 * f]) * block[2 * f];
            }
        }
        CHECK(n > 23'000);
        return std::sqrt(sq / static_cast<double>(std::max<size_t>(n, 1)));
    };
    // ...and the speaker ($C5A6) toggled every 3,866 cycles, 926 Hz: LDA $C5A6, then three rounds of
    // 256 DEXes (LDY #3, LDX #0, DEX, BNE, DEY, BNE), JMP $0300.
    s->send("300: AD A6 C5 A0 03 A2 00 CA D0 FD 88 D0 F8 4C 00 03\r");
    CHECK(run_until(*s, out, "0300:"));
    s->take_audio(block.data(), 24'000); // what went before
    const double beep = rms();
    s->send("300R\r");
    const uint64_t toggled = s->usb()->speaker_toggles();
    for (int i = 0; i < 60 && s->usb()->speaker_toggles() == toggled; ++i) // the program started: the speaker toggling
        run_for(*s, frames(1)), s->take_audio(block.data(), 24'000);
    CHECK(s->usb()->speaker_toggles() > toggled);
    run_for(*s, frames(1)), s->take_audio(block.data(), 24'000); // a frame of it, the speaker's filter settled
    const double both = rms();
    // Two squares a few % apart in pitch add as powers: the speaker's level is reported, not held to a figure (a
    // change of the speaker's level or filter is the USB card's suite's); what is held is that both are heard.
    std::printf("  the beep alone %.4f RMS; with the speaker %.4f (the speaker's own, by their powers: %.4f)\n", beep,
                both, std::sqrt(std::max(0.0, both * both - beep * beep)));
    CHECK(beep > 0.02);
    CHECK(both > beep * 1.2); // the speaker's square in the same stream
    CHECK(s->usb()->speaker_toggles() > 400);
}

TEST(pause_break_on_the_usb_keyboard_breaks_into_the_monitor)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    UsbCard *usb = s->usb();
    REQUIRE(usb != nullptr);
    std::string out;
    CHECK_EQ(usb->peek(UsbCard::KBCFG), 0x80);   // the BIOS let Pause/Break break in
    usb->write(UsbCard::KBCFG, 0);
    usb->key(UsbCard::PAUSE, true);              // KBCFG bit 7 clear: nothing
    usb->key(UsbCard::PAUSE, false);
    CHECK(polls(*s)); // the monitor's key wait goes round: no /NMI taken
    CHECK_EQ(s->take_output(), std::string(""));
    usb->write(UsbCard::KBCFG, UsbCard::NMI_ON_PAUSE);
    usb->key(UsbCard::PAUSE, true);
    CHECK(run_until(*s, out, "\\\r"));          // /NMI: the vector is the Woz Monitor, a fresh prompt
}

TEST(apple_ii_mode_fixes_the_clock_and_the_cards_follow_it)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    CHECK_EQ(s->fixed_hz(), 0u);
    s->send("C685: 1\r");                     // MODE: Apple II mode, straight from the monitor
    for (int i = 0; i < 60 && !s->fixed_hz(); ++i)
        run_for(*s, frames(1));
    CHECK_EQ(s->fixed_hz(), 1'020'484u);
    const uint64_t before = s->video()->frames();
    run_for(*s, seconds(1));                   // a second at the Apple clock
    const uint64_t frames = s->video()->frames() - before;
    CHECK(frames == 59 || frames == 60);       // the video card keeps real time at it
    std::string error;
    REQUIRE(s->power_cycle(error));            // a hard reset: native again
    CHECK_EQ(s->fixed_hz(), 0u);
    const uint64_t native = s->video()->frames();
    s->run(1'020'484);                         // the caller's clock again (native): 7.5 frames,
    const uint64_t after = s->video()->frames() - native;
    CHECK(after == apple_native(*s) || after == apple_native(*s) + 1); // not the Apple clock's 60
}

TEST(in_apple_ii_mode_the_sound_card_keeps_the_apple_clock_s_time)
{
    // The card's time is the CPU's cycles at the clock it is told: in Apple II mode the mode's 1,020,484 Hz, so a
    // second of the Apple's cycles is a second of the card's sound.
    auto s = booted();
    REQUIRE(s != nullptr);
    REQUIRE(s->sound_device() != nullptr);
    s->send("C685: 1\r");
    for (int i = 0; i < 60 && !s->fixed_hz(); ++i)
        run_for(*s, frames(1));
    REQUIRE(s->fixed_hz() == 1'020'484u);
    s->set_audio_rate(48'000);
    std::vector<float> out(2 * 48'000);
    size_t frames = 0;
    for (int i = 0; i < 4; ++i) // a second at the Apple clock, a quarter at a time (a take holds half a second)
        run_for(*s, ms(250)), frames += s->take_audio(out.data(), 48'000);
    std::printf("  a second in Apple II mode: %zu frames of sound\n", frames);
    CHECK(frames >= 47'990 && frames <= 48'000);
}

TEST(start_after_apple_ii_mode_puts_the_cards_back_on_the_callers_clock)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    const uint64_t frame = cycles(frames(1), *s); // the native clock's
    s->send("C685: 1\r");
    for (int i = 0; i < 60 && !s->fixed_hz(); ++i)
        s->run(frame);
    REQUIRE(s->fixed_hz() == 1'020'484u);
    s->start();                                // the hard reset: native again, the machine kept
    for (int i = 0; i < 100 && s->fixed_hz(); ++i) // (the mode reads as Apple II's until a run takes START)
        s->run(16);
    CHECK_EQ(s->fixed_hz(), 0u);
    const uint64_t before = s->video()->frames();
    s->run(1'020'484);                         // native time: 7.5 frames, not the Apple clock's 60
    const uint64_t after = s->video()->frames() - before;
    CHECK(after == apple_native(*s) || after == apple_native(*s) + 1);
}

TEST(a_cartridge_plugged_in_power_cycles_and_c806_enters_apple_ii_mode)
{
    // A stand-in IIe ROM: the ID byte, and a reset that turns on graphics ($C050), stores $A5 at $0300 and stops.
    std::string image(0x4000, '\0');
    image[0xFBB3 - 0xC000] = 0x06;
    image[0xFFFC - 0xC000] = 0x62;
    image[0xFFFD - 0xC000] = static_cast<char>(0xFA);
    const uint8_t reset[] = {0xAD, 0x50, 0xC0, 0xA9, 0xA5, 0x8D, 0x00, 0x03, 0x4C, 0x6A, 0xFA};
    for (size_t i = 0; i < sizeof reset; ++i)
        image[0xFA62 - 0xC000 + i] = static_cast<char>(reset[i]);
    std::ofstream(tmp("test_session_iie.rom"), std::ios::binary) << image;
    std::ofstream(tmp("test_session_short.rom"), std::ios::binary) << std::string(100, '\0');

    auto s = booted();
    REQUIRE(s != nullptr);
    std::string error, out;
    REQUIRE(s->set_cartridge({tmp("test_session_iie.rom")}, "", error));
    CHECK(run_until(*s, out, GREETING));         // plugged in with the power off: a fresh boot
    CHECK(!s->set_cartridge({tmp("test_session_short.rom")}, "", error));
    CHECK(error.find("16 KB") != std::string::npos);
    CHECK_EQ(s->cartridge().size(), 1u);         // the old one stays in, and works:
    CHECK_EQ(s->cartridge()[0], tmp("test_session_iie.rom"));
    REQUIRE(s->apple_switches() != nullptr);
    CHECK(s->apple_switches()->text);
    CHECK(!s->apple_mode());
    CHECK_EQ(s->peek(0xC4FF), 0x92);             // the video card's ID, at $C480 + $7F
    s->send("C806R\r");
    for (int i = 0; i < 120 && s->peek_physical(0x0300) != 0xA5; ++i)
        run_for(*s, frames(1));
    CHECK(s->apple_mode());
    CHECK_EQ(s->peek_physical(0x0300), 0xA5);
    CHECK(!s->apple_switches()->text);           // the ROM's $C050
    CHECK(s->peek(0xC4FF) != 0x92);              // $C4FF is the Apple's now...
    CHECK_EQ(s->peek_io(0x4FF), 0x92);           // ...and I/O space still reaches the card

    REQUIRE(s->set_cartridge({}, "", error));    // taken out
    CHECK(!s->apple_mode());
    out.clear();
    REQUIRE(run_until(*s, out, GREETING));
    s->send("C806R\r");
    CHECK(run_until(*s, out, "NO APPLE IIE ROM"));
    std::remove(tmp("test_session_iie.rom").c_str());
    std::remove(tmp("test_session_short.rom").c_str());
}

TEST(rom_a_blocks_0_to_5_keep_what_they_hold_through_power_cycles_and_the_row_writes_image_0_and_set_0)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    const auto rom_a = [&s] { return dynamic_cast<Flash *>(s->device("rom_a")); };
    const auto at = [&rom_a](uint32_t offset) { return rom_a()->Rom::peek(offset); }; // the array
    // A program's byte into image 2 and one into block 6, through the even chip's command decoder.
    const auto program = [&](uint32_t offset, uint8_t data) {
        Flash *f = rom_a();
        f->write(Flash::COMMAND_1 * 2u, 0xAA);
        f->write(Flash::COMMAND_2 * 2u, 0x55);
        f->write(Flash::COMMAND_1 * 2u, 0xA0);
        f->write(offset, data);
        for (int i = 0; i < 1000 && f->busy(0); ++i) // its 14 us
            s->run(10);
        return !f->busy(0) && at(offset) == data;
    };
    REQUIRE(rom_a() != nullptr);
    const uint8_t block6 = at(0x18100);
    REQUIRE(at(0x8100) == 0xFF);
    REQUIRE(block6 != 0x00);
    REQUIRE(program(0x8100, 0x5A));
    REQUIRE(program(0x18100, 0x00));
    std::string error;
    REQUIRE(s->power_cycle(error));
    CHECK_EQ(at(0x8100), 0x5A);                 // image 2 is flash: it kept the byte
    CHECK_EQ(at(0x18100), block6);              // block 6 and up: the BIOS file's again

    std::string image(0x4000, '\0');
    image[0x3BB3] = 0x06;
    std::ofstream(tmp("test_session_kept.rom"), std::ios::binary) << image;
    std::ofstream(tmp("test_session_kept.chr"), std::ios::binary) << std::string(0x2000, '\x11');
    std::ofstream(tmp("test_session_kept_short.rom"), std::ios::binary) << std::string(100, '\0');
    REQUIRE(s->set_cartridge({tmp("test_session_kept.rom")}, tmp("test_session_kept.chr"), error));
    CHECK_EQ(at(0x3BB3), 0x06);                 // image 0
    CHECK_EQ(at(0x0000), 0x00);
    CHECK_EQ(at(0x10000), 0x11);                // set 0
    CHECK_EQ(at(0x11FFF), 0x11);
    CHECK_EQ(at(0x8100), 0x5A);                 // image 2 kept
    std::remove(tmp("test_session_kept.rom").c_str());       // a power cycle reads neither file again:
    std::remove(tmp("test_session_kept.chr").c_str());
    REQUIRE(s->power_cycle(error));
    CHECK_EQ(at(0x3BB3), 0x06);                 // the flash holds them
    CHECK_EQ(at(0x10000), 0x11);

    CHECK(!s->set_cartridge({tmp("test_session_kept_short.rom")}, "", error)); // refused:
    CHECK(error.find("16 KB") != std::string::npos);
    CHECK_EQ(at(0x3BB3), 0x06);                 // the running machine's flash untouched
    CHECK_EQ(at(0x10000), 0x11);
    REQUIRE(s->power_cycle(error));
    CHECK_EQ(at(0x3BB3), 0x06);                 // and so through the next power cycle
    CHECK_EQ(at(0x0000), 0x00);
    CHECK_EQ(at(0x10000), 0x11);
    CHECK_EQ(at(0x8100), 0x5A);

    REQUIRE(s->set_cartridge({}, "", error));   // taken out: image 0 and set 0 erased
    CHECK_EQ(at(0x3BB3), 0xFF);
    CHECK_EQ(at(0x0000), 0xFF);
    CHECK_EQ(at(0x10000), 0xFF);
    CHECK_EQ(at(0x11FFF), 0xFF);
    CHECK_EQ(at(0x8100), 0x5A);                 // image 2 still kept
    REQUIRE(s->power_cycle(error));
    CHECK_EQ(at(0x3BB3), 0xFF);
    CHECK_EQ(at(0x8100), 0x5A);
    std::remove(tmp("test_session_kept_short.rom").c_str());
}

TEST(the_row_rewrites_image_0_and_set_0_only_when_its_iie_rom_or_characters_change)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    const auto rom_a = [&s] { return dynamic_cast<Flash *>(s->device("rom_a")); };
    const auto at = [&rom_a](uint32_t offset) { return rom_a()->Rom::peek(offset); }; // the array
    const auto program = [&](uint32_t offset, uint8_t data) { // as a program's flash update would
        Flash *f = rom_a();
        f->write(Flash::COMMAND_1 * 2u, 0xAA);
        f->write(Flash::COMMAND_2 * 2u, 0x55);
        f->write(Flash::COMMAND_1 * 2u, 0xA0);
        f->write(offset, data);
        for (int i = 0; i < 1000 && f->busy(0); ++i) // its 14 us
            s->run(10);
        return !f->busy(0) && at(offset) == data;
    };
    REQUIRE(rom_a() != nullptr);
    std::string image(0x4000, '\xFF');
    image[0x3BB3] = 0x06;
    std::ofstream(tmp("test_session_row.rom"), std::ios::binary) << image;
    std::ofstream(tmp("test_session_row2.rom"), std::ios::binary) << image; // the same bytes, another file
    std::ofstream(tmp("test_session_row.chr"), std::ios::binary) << std::string(0x2000, '\x11');
    std::ofstream(tmp("test_session_row2.chr"), std::ios::binary) << std::string(0x2000, '\x22');
    std::ofstream(tmp("test_session_row_p5.rom"), std::ios::binary) << std::string(256, '\x60');
    std::string error;
    REQUIRE(s->set_cartridge({tmp("test_session_row.rom")}, tmp("test_session_row.chr"), error));
    REQUIRE(at(0x0100) == 0xFF);
    REQUIRE(program(0x0100, 0x5A));             // image 0, written since the row's load
    REQUIRE(program(0x10100, 0x00));            // and set 0

    // A Disk II PROM, the row's IIe ROM and characters as they were (another file, the same bytes).
    REQUIRE(s->set_cartridge({tmp("test_session_row2.rom")}, tmp("test_session_row.chr"), tmp("test_session_row_p5.rom"), "",
                             error));
    CHECK(s->disk2()->has_boot());
    CHECK_EQ(at(0x0100), 0x5A);                 // image 0 kept
    CHECK_EQ(at(0x10100), 0x00);                // set 0 kept
    CHECK_EQ(at(0x3BB3), 0x06);
    REQUIRE(s->set_cartridge({tmp("test_session_row2.rom")}, tmp("test_session_row.chr"), error)); // the PROM out
    CHECK(!s->disk2()->has_boot());
    CHECK_EQ(at(0x0100), 0x5A);
    CHECK_EQ(at(0x10100), 0x00);

    // New characters: image 0 and set 0 both from the row's files again.
    REQUIRE(s->set_cartridge({tmp("test_session_row2.rom")}, tmp("test_session_row2.chr"), error));
    CHECK_EQ(at(0x0100), 0xFF);
    CHECK_EQ(at(0x10100), 0x22);
    REQUIRE(program(0x0100, 0x5A));
    image[0x0200] = 0x00;                       // a new IIe ROM: the same
    std::ofstream(tmp("test_session_row.rom"), std::ios::binary | std::ios::trunc) << image;
    REQUIRE(s->set_cartridge({tmp("test_session_row.rom")}, tmp("test_session_row2.chr"), error));
    CHECK_EQ(at(0x0100), 0xFF);
    CHECK_EQ(at(0x0200), 0x00);
    CHECK_EQ(at(0x10100), 0x22);
    for (const std::string &f : {tmp("test_session_row.rom"), tmp("test_session_row2.rom"), tmp("test_session_row.chr"),
                          tmp("test_session_row2.chr"), tmp("test_session_row_p5.rom")})
        std::remove(f.c_str());
}

TEST(a_disk_stays_in_its_drive_through_power_cycles_and_cartridges)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    REQUIRE(s->disk2() != nullptr);
    std::string error;
    CHECK(!s->insert_disk(0, std::vector<uint8_t>(1000), "notes.txt", error));
    CHECK(error.find("notes.txt: 1000 bytes is no disk image") == 0);
    CHECK(s->disk(0) == nullptr);
    REQUIRE(s->insert_disk(0, std::vector<uint8_t>(143'360), "blank.dsk", error));
    DiskImage *d = s->disk(0);
    REQUIRE(d != nullptr);
    CHECK(s->disk2()->disk(0).get() == d);       // in the card's drive 1
    REQUIRE(s->power_cycle(error));
    CHECK(s->disk(0) == d);                       // the machine is new; the disk is the same one
    CHECK(s->disk2()->disk(0).get() == d);
    std::ofstream(tmp("test_session_p5.rom"), std::ios::binary) << std::string(256, '\x60');
    std::ofstream(tmp("test_session_bad.rom"), std::ios::binary) << std::string(255, '\0');
    CHECK(!s->set_cartridge({}, "", tmp("test_session_bad.rom"), "", error));
    CHECK(error.find("want a 256-byte Disk II PROM") != std::string::npos);
    CHECK(!s->disk2()->has_boot());               // refused: the old cartridge (none) stays
    REQUIRE(s->set_cartridge({}, "", tmp("test_session_p5.rom"), "", error));
    CHECK(s->disk2()->has_boot());
    CHECK_EQ(s->disk2()->slot_rom(0), 0x60);
    CHECK(s->disk2()->disk(0).get() == d);        // and through a cartridge change
    s->eject_disk(0);
    CHECK(s->disk(0) == nullptr);
    CHECK(s->disk2()->disk(0) == nullptr);
    CHECK_EQ(s->peek_io(0x67F), Disk2Card::ID);   // native mode: the card's ID at $C67F
    std::remove(tmp("test_session_p5.rom").c_str());
    std::remove(tmp("test_session_bad.rom").c_str());
}

TEST(stp_ends_the_run_and_start_gets_out)
{
    auto s = booted();
    REQUIRE(s != nullptr);
    std::string out;
    s->send("300: DB\r300R\r");                             // STP, and run it
    Session::RunResult r;
    for (int i = 0; i < 20 && r.why != Session::Stop::Stopped; ++i)
        r = run_for(*s, frames(1));
    CHECK(r.why == Session::Stop::Stopped);
    CHECK(s->stopped());
    CHECK_EQ(run_for(*s, frames(1)).cycles, 0u);                     // and stays stopped
    s->start();
    out.clear();
    CHECK(run_until(*s, out, GREETING));
    CHECK(!s->stopped());
}

TEST(a_machine_without_a_panel)
{
    std::string text;
    {
        std::ifstream in(MACHINE);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const size_t at = text.find("\nconsole ");
    REQUIRE(at != std::string::npos);
    text.erase(at + 1, text.find('\n', at + 1) - at);       // drop the console line
    auto s = open(write_machine("no_panel.machine", text));
    std::remove(tmp("no_panel.machine").c_str());                        // read at create: leave nothing behind
    REQUIRE(s != nullptr);
    CHECK(!s->has_card());
    CHECK_EQ(s->card_read(ConsoleCard::ID_REG), 0xFF);
    s->set_panel(true, false);                              // nothing to halt
    CHECK(run_for(*s, frames(1)).why == Session::Stop::Budget);
    std::string out = s->take_output();
    CHECK(run_until(*s, out, GREETING));
    CHECK(s->lights().addr[19] == 0.0f);
}

TEST(a_power_cycle_puts_the_north_bridges_map_and_winh_back)
{
    std::string text;
    {
        std::ifstream in(MACHINE);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const std::string line = "\nnorthbridge  backplane";
    const size_t at = text.find(line);
    REQUIRE(at != std::string::npos);
    text.insert(at + line.size(), " rng_chip=unlocked");
    auto s = open(write_machine("nbu.machine", text));   // kept until the power cycle has read it again
    REQUIRE(s != nullptr);
    REQUIRE(s->bridge() != nullptr);
    constexpr uint8_t CHIP = BackplaneBridge::RNG_CHIP | BackplaneBridge::RNG_LOCKED;
    std::string out;
    REQUIRE(run_until(*s, out, GREETING));
    CHECK_EQ(s->bridge()->rngst() & CHIP, BackplaneBridge::RNG_CHIP); // the file's own option: unlocked
    out.clear();
    s->send("C6A1: 0E\r");                                  // the monitor's stores: WIN1H and MAP
    REQUIRE(stored(*s, out, "C6A1"));
    out.clear();
    s->send("C6A5: 00\r");
    REQUIRE(stored(*s, out, "C6A5"));
    s->take_output();
    CHECK_EQ(s->bridge()->winh(1), 0x0E);
    CHECK_EQ(s->bridge()->map(), 0x00);
    std::string error;
    const bool cycled = s->power_cycle(error);
    std::remove(tmp("nbu.machine").c_str());
    if (!cycled)
        std::printf("  %s\n", error.c_str());
    REQUIRE(cycled);
    CHECK_EQ(s->bridge()->rngst() & CHIP, BackplaneBridge::RNG_CHIP); // the same machine, built again
    CHECK_EQ(s->bridge()->winh(1), 0x00);
    CHECK_EQ(s->bridge()->map(), BackplaneBridge::MAP_AP8);
    CHECK_EQ(s->peek_io(0x6A5), 0x01);
    out.clear();
    CHECK(run_until(*s, out, GREETING));
}

TEST(sync_rtc_keeps_the_clock_with_the_hosts_and_a_time_someone_set)
{
    auto s = open();
    REQUIRE(s != nullptr);
    const Ds3231 &rtc = *s->bridge()->rtc();
    const Ds3231::Time noon{2026, 10, 27, 12, 0, 0, 3};
    s->set_rtc_time(noon);
    const int64_t h = rtc.seconds() * 1000; // the host's clock, the same as the chip's
    s->sync_rtc(h);                         // the first call: no difference to keep
    run_for(*s, frames(1));                          // 16 ms of emulated time

    s->sync_rtc(h + 1999); // behind, but not by RTC_SYNC_MS
    CHECK(rtc.time() == noon);
    s->sync_rtc(h + 5500); // 5.48 s behind: five seconds on, the phase kept
    CHECK(rtc.time() == (Ds3231::Time{2026, 10, 27, 12, 0, 5, 3}));
    CHECK_EQ(rtc.ms(), 16u);
    s->sync_rtc(h + 5600); // within a second now
    CHECK_EQ(rtc.time().second, 5u);
    s->sync_rtc(h + 8900); // 3.88 s: to the nearest second, four
    CHECK_EQ(rtc.time().second, 9u);
    s->sync_rtc(h - 3000); // the host's clock went back (summer time ends): back with it
    CHECK(rtc.time() == (Ds3231::Time{2026, 10, 27, 11, 59, 57, 3}));

    // Someone sets it to another year: that's the time it keeps, not the host's
    s->set_rtc_time(Ds3231::Time{2030, 1, 1, 0, 0, 0, 3});
    s->sync_rtc(h);
    s->sync_rtc(h + 10'000);
    CHECK(rtc.time() == (Ds3231::Time{2030, 1, 1, 0, 0, 10, 3}));
    // A power cycle keeps the chip on its battery, and the difference with it
    std::string error;
    REQUIRE(s->power_cycle(error));
    s->sync_rtc(h + 20'000);
    CHECK(s->bridge()->rtc()->time() == (Ds3231::Time{2030, 1, 1, 0, 0, 20, 3}));
}

TEST(errors_name_what_failed)
{
    std::string error;
    CHECK(Session::create({"no_such.machine", "", ""}, error) == nullptr);
    CHECK(error.find("no_such.machine") != std::string::npos);
    error.clear();
    CHECK(Session::create({MACHINE, EMU_BIOS_ROM, "no_such.lbl"}, error) == nullptr);
    CHECK(error.find("no_such.lbl") != std::string::npos);
    error.clear();
    CHECK(Session::create({MACHINE, "no_such.rom", ""}, error) == nullptr);
    CHECK(error.find("no_such.rom") != std::string::npos);
}

int main()
{
    if (!std::ifstream(EMU_BIOS_ROM))
    {
        std::printf("SKIP: %s not there (the OO-1 kit's, copied at configure: cmake/roms.cmake)\n", EMU_BIOS_ROM);
        return SKIP;
    }
    return run_all();
}
