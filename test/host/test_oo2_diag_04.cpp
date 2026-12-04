/**
 * @file test_oo2_diag_04.cpp
 * @brief The OO-2's ROM diagnostics in BIOS 0.4 (kit oo2/0.4): stage 10, the sound card's, built.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/diag.md, stage 10: the device protocol's common checks (P1-P7) on the sound card (module $A, ID $A3),
 * SELFTEST's four parts named, and S1, a short stream (200 ms of 48 kHz) timed against the timebase; stage 14's I4
 * plays three tones and asks. test_oo2_diag runs the other stages on oo2/0.3 and its helpers (oo2_diag.h) are these
 * cases' too. The kit's machine has the sound card fitted; with it taken out, stage 10 is SKIP. Each fault is named by
 * stage 10 and by its test:
 *
 * - DP_MAGIC wrong: P1;
 * - SELFTEST failing a part (the codec's loop): P5, the part by name;
 * - the codec's clock 25% fast (fault_sound_codec): S1, the stream ending early.
 */

#include "oo2_diag.h"

#include "dp_card.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace oo2diag;

namespace
{
    constexpr uint8_t SOUND_MODULE = 0xA;
} // namespace

TEST(a_clean_machine_passes_stage_10_the_sound_cards)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.run_by_switch());
    for (int n = 1; n <= 13; ++n)
        if (n != 11)
            CHECK_EQ(d.stage(n), std::string("PASS"));
    CHECK_EQ(d.stage(11), std::string("SKIP"));
    CHECK(d.ends("P5 SELFTEST", "PASS"));
    CHECK(d.ends("S1 A STREAM: 200 MS AT 48 KHZ, AGAINST THE TIMEBASE", "PASS"));
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
    if (d.line("RESULT: ").find("ALL PASSED") == std::string::npos)
        std::printf("%s\n", d.out.c_str());
}

TEST(with_no_sound_card_stage_10_is_skip)
{
    Diag d(kit_variant("oo2-nosound.machine", "\ndpsound ", "\n# dpsound "));
    REQUIRE(d.ok);
    REQUIRE(d.run_by_switch());
    CHECK_EQ(d.stage(10), std::string("SKIP"));
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
}

TEST(stage_10_dp_magic_wrong)
{
    Diag d;
    REQUIRE(d.ok);
    REQUIRE(d.rig.fault_dp_register(SOUND_MODULE, dp::MAGIC, 0xFF, 0x01) != 0);
    expect(d, 10, "P1");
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

TEST(asked_stage_14_plays_the_sound_cards_tones_and_asks)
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
    d.rig.run_for(ms(100));
    d.rig.session().machine().find<ConsoleCard>()->press(ConsoleCard::CONT);
    REQUIRE(d.done(d.rig.wait_for(END, ms(10000))));
    CHECK(d.out.find("I4 THE SOUND CARD: 500 HZ, 1 KHZ, 2 KHZ, 0.3 S EACH") != std::string::npos);
    CHECK(!d.failed("      Y OR N?")); // both answers Y
    CHECK_EQ(d.stage(14), std::string("PASS"));
}

int main()
{
    return run_all();
}
