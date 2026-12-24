/**
 * @file test_oo2_diag.cpp
 * @brief The OO-2's ROM diagnostics (kit oo2/0.15, BIOS 0.15): a clean machine passes, and each fault is named.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/diag.md, its stages 0-15, run from flash pages 6 and 7. A clean machine (with a card in the SD slot)
 * passes every stage but the OO-AP's, which isn't fitted and SKIPs; the kit's machine has the sound card (stage 10)
 * and the Disk II (stage 12, by its ID). Then one case for each fault the test API applies (test_oo2_faults shows
 * each one's effect on the bus): the fault applied to the loaded machine, a quick run started by the spec's switch 19
 * at the reset (so a fault that would stop the BIOS's own boot doesn't stop the run), and the stage that should catch
 * it named: the first stage whose line ends FAIL, and its test.
 *
 * Two of design.md's faults aren't here, as the ROM can't catch them: a DISPLAY bit stuck (DISPLAY is write only,
 * so nothing reads it back), and the bank latch's own bit stuck (fault_bank_latch(): it moves every CPU cycle's
 * A16-A23, the ROM's and the I/O's too, so no code runs; A16-A23 wrong on the RAM card alone is stage 3's case
 * below). Three are caught elsewhere than design.md's table puts them, each case saying so: D8-D15 wrong on word
 * cycles only by stage 8 (the CPU makes no word cycles), channel 3 stalled first by stage 7 (NB3 borrows its
 * terminal count), and an ID byte read twice disagreeing as no card (SKIP: a floating bus is an empty slot).
 *
 * Stage 10, the sound card's (BIOS 0.4's, until BIOS 0.6 test_oo2_diag_04's and test_oo2_diag_05's): the protocol's
 * common checks (P1-P7) on module $A, SELFTEST's four parts named, and S1, a short stream (200 ms of 48 kHz) timed
 * against the timebase; stage 14's I4 plays three tones and asks. With the card taken out, stage 10 is SKIP. Its
 * faults: DP_MAGIC wrong (P1), SELFTEST failing the codec's loop (P5, the part by name), the codec's clock 25% fast
 * (S1, the stream ending early).
 *
 * BIOS 0.6 retired NB4 (EMUCTL, removed from the OO-2 by its owner, 2026-12-04) and its two faults; the kits before
 * it run NB4, which their bridge no longer answers, so this suite moved to oo2/0.6 and the 0.4 and 0.5 suites went
 * (the owner's rule: no tests for what a pre-1.0 build replaced). It runs on the latest kit: oo2/0.7 since BIOS 0.7,
 * whose pages 6-7 are 0.6's but for page 7's table of the flash's sums, and whose BIOS_COLD at the run's end boots
 * through the OS boot (no BOOT.BIN on this card: said, then the monitor); oo2/0.8 since BIOS 0.8, whose pages 6-7
 * are 0.7's but for the sums again, and whose BIOS_COLD shares its set-up with BIOS_MONITOR and BIOS_APPLE (it turns
 * off the interrupt sources a /RESET has already turned off); oo2/0.9 since BIOS 0.9, whose pages 6-7 are 0.8's but for
 * the sums, and whose IRQ handlers keep Y; oo2/0.10 since BIOS 0.10 (the kit since retired), whose U1 looked for
 * the USB card's revision 3, $B3, the kit's card; oo2/0.11 since BIOS 0.11, whose U1 takes $B2 or a later revision
 * (the kit's card is $B2 with firmware 1.1); oo2/0.12 since BIOS 0.12, whose pages 6-7 are 0.11's but for the sums
 * (its fix is the monitor's dump); oo2/0.15 since BIOS 0.15, 0.12's code but for the USB card's firmware 1.2 (no Caps Lock) and the video card's 1.1,
 * whose machine file has the OO-AP's line, fitted only with the OO-AP switch on (off here, so stage 11 finds no card,
 * as before; test_ooap_diag's is on).
 *
 * A whole quick run is about 45 s of the machine's time, about 12 s of the host's, so most fault cases are the slow
 * share (CMakeLists.txt, label oo2diagslow); the clean run, the monitor's T and the faults of stages 1-4
 * stay in the shares every gate runs.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "console_card.h"
#include "dma_controller.h"
#include "dp_card.h"
#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include "oo2_diag.h" // the Diag rig, kit_variant() and expect()

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

using namespace oo2diag;

namespace
{
    constexpr uint8_t VIDEO_MODULE = 0x9;
    constexpr uint8_t SOUND_MODULE = 0xA;

    /// The card address of the video card's first allocation after FREEALL (P4's), found by making one.
    uint32_t video_first_block(Rig &rig)
    {
        rig.session().machine().find<ConsoleCard>()->set_switches(SWITCH19); // the question waits meanwhile
        if (!rig.wait_for(ASK, ms(3000))) // asked once the cards are up (the output kept for run_by_switch())
            return 0;
        if (!rig.dp_command(VIDEO_MODULE, dp::MEM_ALLOC, 0x77, {0x01, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00}) ||
            !rig.dp_reply(VIDEO_MODULE, 0x77, ms(100)))
            return 0;
        const DpCard::Handle *h = rig.dp_card(VIDEO_MODULE)->handle(1);
        const uint32_t addr = h ? h->addr : 0;
        rig.dp_command(VIDEO_MODULE, dp::FREEALL, 0x78, {});
        if (!rig.dp_reply(VIDEO_MODULE, 0x78, ms(100)))
            return 0;
        rig.dp_events(VIDEO_MODULE);
        return addr;
    }
} // namespace

// ---- a clean machine ---------------------------------------------------------------------------------------------

TEST(a_clean_machine_passes_every_stage_the_oo_ap_skipped)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.run_by_switch());
    for (int n = 1; n <= 13; ++n)
        if (n != 11)
            CHECK_EQ(d.stage(n), std::string("PASS"));
    CHECK_EQ(d.stage(11), std::string("SKIP"));
    CHECK_EQ(d.stage(14), std::string("SKIP")); // not asked for
    CHECK(d.ends("P5 SELFTEST", "PASS"));
    CHECK(d.ends("S1 A STREAM: 200 MS AT 48 KHZ, AGAINST THE TIMEBASE", "PASS"));
    CHECK(d.out.find("NB4") == std::string::npos); // retired, its number left unused
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
    if (d.line("RESULT: ").find("ALL PASSED") == std::string::npos)
        std::printf("%s\n", d.out.c_str());
}

TEST(the_monitors_t_asks_then_runs_and_a_key_starts_the_bios_afresh)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.wait_for(READY, ms(3000)));
    d.rig.take_output();
    d.rig.type("T\r");
    REQUIRE(d.rig.wait_for("(Y/N) ", ms(2000)));
    d.rig.type("N");
    REQUIRE(d.rig.wait_for("\r\n*", ms(2000))); // no: the monitor's prompt again
    d.rig.type("T\r");
    REQUIRE(d.rig.wait_for("(Y/N) ", ms(2000)));
    d.rig.type("Y");
    REQUIRE(d.done(d.rig.wait_for(END, ms(240000))));
    CHECK(d.out.find("QUICK") != std::string::npos);
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
    if (d.line("RESULT: ").find("ALL PASSED") == std::string::npos)
        std::printf("%s\n", d.out.c_str());
    // The line's end, then the wait for a key: the ROM first drops a key that came before (dg_key until none), so
    // the key is typed once that loop has found none and the wait's own dg_key is called.
    REQUIRE(d.rig.run_until(
        [&d](const Rig &) {
            d.out += d.rig.take_output();
            return d.out.find("THE BIOS AFRESH\r\n") != std::string::npos;
        },
        ms(1000)));
    REQUIRE(d.rig.break_at_long("dg_key", ms(100))); // the drop's call (or already the wait's)
    d.rig.session().run(1);
    REQUIRE(d.rig.break_at_long("dg_key", ms(100))); // the wait's
    d.rig.take_output();
    d.rig.type(" ");
    const bool back = d.rig.wait_for(READY, ms(5000));
    CHECK(back);
    if (!back)
        std::printf("  after the key:\n%s\n", d.rig.take_output().c_str());
}

TEST(asked_for_the_interactive_tests_take_a_key_the_sound_cards_tones_and_cont_at_the_breakpoint)
{
    Diag d;
    REQUIRE(d.ok);
    d.rig.session().machine().find<ConsoleCard>()->set_switches(SWITCH19 | 1u << 16); // and switch 16: ask
    d.rig.session().set_audio_rate(48'000);
    REQUIRE(d.rig.wait_for(ASK, ms(3000)));
    d.rig.type("Y");
    REQUIRE(d.done(d.rig.wait_for("PRESS A KEY ON THE USB KEYBOARD", ms(240000))));
    REQUIRE(d.rig.type_usb("a"));
    REQUIRE(d.done(d.rig.wait_for("Y OR N? ", ms(5000))));
    d.rig.type("Y");
    REQUIRE(d.done(d.rig.wait_for("LISTEN", ms(5000))));
    std::vector<float> buf(2 * 48'000);
    while (d.rig.session().take_audio(buf.data(), 48'000) == 48'000)
    {
    }
    float loud = 0;
    for (int i = 0; i < 6; ++i) // 0.6 s: the first tones
    {
        d.rig.run_for(ms(100));
        const size_t n = d.rig.session().take_audio(buf.data(), 48'000);
        for (size_t k = 0; k < 2 * n; ++k)
            loud = std::max(loud, std::abs(buf[k]));
    }
    CHECK(loud > 0.05f);
    REQUIRE(d.done(d.rig.wait_for("Y OR N? ", ms(5000))));
    d.rig.type("Y");
    REQUIRE(d.done(d.rig.wait_for("WHEN THE CPU HALTS", ms(5000))));
    REQUIRE(d.rig.run_until([](const Rig &r) { return r.session().halted(); }, ms(1000))); // at the breakpoint's read
    d.rig.session().machine().find<ConsoleCard>()->press(ConsoleCard::CONT);
    REQUIRE(d.done(d.rig.wait_for(END, ms(10000))));
    CHECK(d.ends("I1 A KEY ON THE USB KEYBOARD", "PASS"));
    CHECK(d.out.find("I4 THE SOUND CARD: 500 HZ, 1 KHZ, 2 KHZ, 0.3 S EACH") != std::string::npos);
    CHECK(!d.failed("      Y OR N?")); // both answers Y
    CHECK(d.ends("I3 THE BREAKPOINT: HIT, LADDR, LDATA", "PASS"));
    CHECK_EQ(d.stage(14), std::string("PASS"));
}

// ---- stages 1 and 2 ----------------------------------------------------------------------------------------------

TEST(stage_1_a_flash_byte_wrong_fails_its_pages_sum)
{
    Diag d;
    REQUIRE(d.ok);
    std::ifstream rom(KIT + "/bios.rom", std::ios::binary);
    const std::vector<uint8_t> image((std::istreambuf_iterator<char>(rom)), std::istreambuf_iterator<char>());
    REQUIRE(image.size() > 0x10123);
    REQUIRE(d.rig.fault_bits(0x10123, 1, 0x00, static_cast<uint8_t>(image[0x10123] ^ 0x41), Space::Rom) != 0);
    expect(d, 1, "SUMS");
}

TEST(stage_1_a_rompg_bit_stuck)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_rompg(0, 0xFF, 0x04) != 0);
    expect(d, 1, "ROMPG0");
}

TEST(stage_2_the_shadow_stuck_at_1_stops_the_run)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_shadow_stuck() != 0);
    REQUIRE(d.run_by_switch(FATAL_END));
    CHECK(d.fatal(2));
}

TEST(stage_2_a_bad_cell_in_the_system_area_stops_the_run)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_bits(0x00F9A1, 1, 0xFF, 0x20) != 0);
    REQUIRE(d.run_by_switch(FATAL_END));
    CHECK(d.fatal(2));
    CHECK(d.out.find("$00F9A1") != std::string::npos);
}

TEST(stage_2_a_bad_cell_in_the_stack_moves_it)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_bits(0x0001F0, 1, 0xFE, 0x00) != 0);
    expect(d, 2, "A DIRECT PAGE AND STACK");
}

// ---- stages 3-6: the memory --------------------------------------------------------------------------------------

TEST(stage_3_a20_stuck_on_the_ram_card)
{
    // A16-A23 are the bank latch's: its test (banks 00, the powers of 2, 7F, EF) sees banks fold. (The latch's own
    // bit stuck, fault_bank_latch(), moves the CPU's every cycle, the ROM's and the I/O's too: nothing runs.)
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_address(0x000000, 0xF00000, ~(1u << 20), 0) != 0);
    expect(d, 3, "THE BANK LATCH");
    CHECK_EQ(d.stage(7), std::string("SKIP")); // the addressing wrong: nothing after the memory stages runs
}

TEST(stage_3_a_data_line_stuck_on_one_part)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_bits(0x600000, 0x200000, 0xFF, 0x10) != 0); // part 3's D4 stuck at 1
    expect(d, 3, "D0-D7");
}

TEST(stage_4_an_address_line_stuck)
{
    // In the block stage 4's tags are in ($003000 and it with each line flipped), so stage 2's RAM is spared.
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_address(0x002000, 0x2000, ~(1u << 12), 0) != 0); // A12 stuck at 0
    expect(d, 4, "ADDRESS LINES");
}

TEST(stage_4_two_address_lines_shorted)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_address_short(0x002000, 0x2000, 8, 9) != 0); // each reads as A8 AND A9
    expect(d, 4, "ADDRESS LINES");
}

TEST(stage_4_a_part_not_answering_is_named)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_floating(0x600000, 0x200000) != 0); // part 3
    expect(d, 4, "THE RAM CARD'S EIGHT PARTS");
    CHECK(d.out.find("RAM PART 3, $600000-$7FFFFF: NOT ANSWERING") != std::string::npos);
}

TEST(stage_6_a_stuck_bit_the_march_finds)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_bits(0x1A4123, 1, 0xFF, 0x08) != 0); // address in address writes it with bit 3 set
    expect(d, 6, "BACKGROUND");
    CHECK(d.out.find("$1A4123: READ 08, WROTE 00, BIT 3") != std::string::npos);
}

// ---- stage 7: the north bridge and the clock ---------------------------------------------------------------------

TEST(stage_7_a_poll_line_stuck_low)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_poll_low(5) != 0);
    expect(d, 7, "NB3");
}

TEST(stage_7_irqwho_wrong)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_irqwho(0x7F, 0x00) != 0);
    expect(d, 7, "NB3");
}

TEST(stage_7_the_rtcs_busy_stuck)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_rtc_busy() != 0);
    expect(d, 7, "NB5 THE CLOCK: BUSY");
}

TEST(stage_7_msf_never_set)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_timebase(Oo2Bridge::TimebaseFault::MsfNeverSet) != 0);
    expect(d, 7, "NB6");
}

TEST(stage_7_msf_not_cleared_by_a_1)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_timebase(Oo2Bridge::TimebaseFault::MsfNotClearedBy1) != 0);
    expect(d, 7, "NB6");
}

TEST(stage_7_mss_not_restarted)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_timebase(Oo2Bridge::TimebaseFault::MssNotRestarted) != 0);
    expect(d, 7, "NB6 MSS RESTARTS");
}

TEST(stage_7_the_clock_wrong)
{
    Diag d(kit_variant("oo2-slow.machine", "clock  cpu     ticks=28", "clock  cpu     ticks=30"));
    REQUIRE(d.ok);
    expect(d, 7, "NB7");
}

// ---- stage 8: DMA ------------------------------------------------------------------------------------------------

TEST(stage_8_a_channels_register_bit_stuck)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dma_register(2, DmaController::ADDR + 1, 0xFF, 0x10) != 0);
    expect(d, 8, "D1");
}

TEST(stage_8_topram_never_pulled)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dma_topram_ignored() != 0);
    expect(d, 8, "D5");
}

TEST(stage_8_a_transfer_that_never_reaches_its_count)
{
    // Channel 3's: stage 7's NB3 borrows its terminal count for the interrupt poll, so stage 7 is the first to fail.
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dma_stall(3, 1) != 0);
    expect(d, 7, "NB3 CHANNEL 3'S TERMINAL COUNT");
    CHECK(d.failed("D2"));
}

TEST(stage_8_d8_d15_wrong_on_word_cycles_only)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_word_lane(0x000000, 0xF00000, 0x7F, 0x00) != 0); // D15 stuck at 0
    expect(d, 8, "D3");
}

// ---- stage 9: the video card, by the protocol --------------------------------------------------------------------

TEST(stage_9_ready_never_set)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_never_ready(VIDEO_MODULE) != 0);
    expect(d, 9, "P2 READY");
}

TEST(stage_9_fellback_is_a_warning)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_fellback(VIDEO_MODULE) != 0);
    REQUIRE(d.run_by_switch());
    CHECK(d.ends("P2 FIRMWARE", "WARN"));
    CHECK(d.out.find("FELLBACK") != std::string::npos);
    CHECK_EQ(d.stage(9), std::string("PASS"));
}

TEST(stage_9_dp_magic_wrong)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_register(VIDEO_MODULE, dp::MAGIC, 0xFF, 0x01) != 0);
    expect(d, 9, "P1");
}

TEST(stage_9_dp_class_wrong)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_register(VIDEO_MODULE, dp::CLASS, 0x00, dp::CLASS_SOUND) != 0);
    expect(d, 9, "P1");
}

TEST(stage_9_identify_disagreeing)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_identify(VIDEO_MODULE, 4, 0xFF) != 0); // the class byte
    expect(d, 9, "P3");
}

TEST(stage_9_selftest_failing)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_selftest(VIDEO_MODULE, 0x2) != 0);
    expect(d, 9, "P5");
}

TEST(stage_9_a_bad_card_memory_cell)
{
    Diag d;
    REQUIRE(d.ok);
    const uint32_t block = video_first_block(d.rig);
    REQUIRE(d.rig.fault_dp_memory(VIDEO_MODULE, block + 0x123, 0xFF, 0x08) != 0);
    expect(d, 9, "P4 4 KB");
}

TEST(stage_9_the_cards_line_dead)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_irq_dead(VIDEO_MODULE) != 0);
    expect(d, 9, "P6");
}

// ---- stage 10: the sound card ------------------------------------------------------------------------------------

TEST(with_no_sound_card_stage_10_is_skip)
{
    Diag d(kit_variant("oo2-nosound.machine", "\ndpsound ", "\n# dpsound "));
    REQUIRE(d.ok);
    REQUIRE(d.run_by_switch());
    CHECK_EQ(d.stage(10), std::string("SKIP"));
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
}

TEST(stage_10_selftest_failing_the_codecs_loop)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_selftest(SOUND_MODULE, 0x8) != 0);
    expect(d, 10, "P5");
    CHECK(d.out.find("PART SOUND_T_CODEC (THE CODEC'S LOOP)") != std::string::npos);
}

TEST(stage_10_the_codec_25_percent_fast)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_sound_codec(250'000) != 0);
    expect(d, 10, "S1");
    CHECK(d.out.find("(THE CODEC'S CLOCK)") != std::string::npos);
}

// ---- stages 12 and 13 --------------------------------------------------------------------------------------------

TEST(stage_12_an_sd_read_error)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_sd_read(1) != 0);
    expect(d, 12, "SD");
}

TEST(stage_12_dataw_swapped)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_sd_dataw_swapped() != 0);
    expect(d, 12, "SD");
}

TEST(stage_13_com2s_loopback_broken)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_com2_loopback() != 0);
    expect(d, 13, "SR3");
}

TEST(stage_13_the_vias_timer_wrong)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_register(0x6048, 0xFE, 0x00) != 0); // T2C-L's bit 0 stuck at 0
    expect(d, 13, "SR2");
}

TEST(stage_13_an_id_byte_read_twice_disagreeing_is_no_card)
{
    // The two reads (a long one, an absolute one) see different last-fetched bytes: no card, so SKIP, never a PASS.
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_floating(0xB000, 0x1000, Space::Io) != 0); // the USB card's: a floating bus
    REQUIRE(d.run_by_switch());
    CHECK(d.ends("U1 THE USB CARD", "SKIP"));
    CHECK(!d.ends("U1 ID", "PASS"));
}

int main()
{
    return run_all();
}
