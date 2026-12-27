#pragma once

/**
 * @file oo2_diag.h
 * @brief The OO-2's ROM diagnostics on a kit, as test_oo2_diag (oo2/0.15) and test_oo2_kit_16 (oo2/0.16) run them.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/diag.md: a quick run started by the spec's switch 19 at the reset (so a fault that would stop the BIOS's
 * own boot doesn't stop the run), its report on COM1 read back by stage and by test. A suite defines EMU_OO2_KIT (the
 * kit's folder) and includes this once.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "console_card.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace oo2diag
{
    using namespace ooe::test;
    using namespace ooe::emu;
    using ooe::test_api::Rig;

    const std::string KIT = EMU_OO2_KIT;
    const std::string READY = "? for its commands\r\n*";
    const std::string ASK = "CONT or Y within 5 s";
    const std::string END = "ANY KEY";
    const std::string FATAL_END = "A RESET LEAVES";

    constexpr uint32_t SWITCH19 = 1u << 19;

    /// The suite's scratch folder, for the variants of the kit's machine file.
    inline ScratchDir &scratch()
    {
        static ScratchDir dir("oo2_diag");
        return dir;
    }

    /// The kit's machine file with `from` replaced by `to` (as test_oo2_faults makes it). @return its path
    inline std::string kit_variant(const std::string &name, const std::string &from, const std::string &to)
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
        if (!replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom") || !replace(from, to))
            std::printf("  the kit's machine file isn't as this suite expects\n");
        const std::string path = scratch().file(name);
        std::ofstream(path) << text;
        return path;
    }

    /// A card for the SD slot: a boot sector's signature, the rest zero (stage 12 only reads it).
    inline std::vector<uint8_t> sd_card()
    {
        std::vector<uint8_t> card(256 * 512, 0); // SD4 reads 128 sectors
        card[510] = 0x55;
        card[511] = 0xAA;
        return card;
    }

    /// The kit's machine loaded (or a variant), a card in the SD slot, not yet run.
    struct Diag
    {
        Rig rig;
        bool ok{false};
        std::string out;

        /// `ooap`: the OO-AP switch (Rig::set_ooap()), off by default as the emulator's is; `cpu1` the dual-816 card's
        /// CPU 1 switch (Rig::set_cpu1()), the same.
        explicit Diag(const std::string &machine = "", bool ooap = false, bool cpu1 = false)
        {
            rig.set_ooap(ooap);
            rig.set_cpu1(cpu1);
            ok = (machine.empty() ? rig.load_kit(KIT) : rig.load(machine)) && rig.insert_sd(sd_card(), "diag");
            if (!ok)
                std::printf("  %s\n", rig.error().c_str());
        }

        /// A quick run by switch 19 at the reset: the question, Y, then to `until` (the summary's last line, or a
        /// fatal stage's). @return whether it got there
        bool run_by_switch(const std::string &until = END)
        {
            rig.session().machine().find<ConsoleCard>()->set_switches(SWITCH19);
            if (!rig.wait_for(ASK, ms(3000)))
                return done(false);
            rig.type("Y");
            return done(rig.wait_for(until, ms(240000)));
        }

        bool done(bool got)
        {
            out += rig.take_output();
            if (!got)
                std::printf("  the run didn't end; it printed:\n%s\n", out.c_str());
            return got;
        }

        /// Whether `at` starts a line (each of the report's lines begins with a CR, the test's line redrawn).
        bool line_start(size_t at) const { return at == 0 || out[at - 1] == '\n' || out[at - 1] == '\r'; }

        /// The line that starts with `start` (the first), or "".
        std::string line(const std::string &start) const
        {
            size_t at = 0;
            while ((at = out.find(start, at)) != std::string::npos)
            {
                if (line_start(at))
                    return out.substr(at, out.find('\r', at) - at);
                ++at;
            }
            return "";
        }

        /// Stage `n`'s result: its line's last word.
        std::string stage(int n) const
        {
            char head[8];
            std::snprintf(head, sizeof head, "%2d  ", n);
            const std::string l = line(head);
            return l.size() < 4 ? "" : l.substr(l.rfind(' ') + 1);
        }

        /// The first stage whose line ends FAIL, or -1.
        int first_failed() const
        {
            for (int n = 1; n <= 14; ++n)
                if (stage(n) == "FAIL")
                    return n;
            return -1;
        }

        /// Whether a line of test `name` (four spaces, then its name) ends with `result`.
        bool ends(const std::string &name, const std::string &result) const
        {
            const std::string start = "    " + name;
            size_t at = 0;
            while ((at = out.find(start, at)) != std::string::npos)
            {
                const std::string l = out.substr(at, out.find('\r', at) - at);
                if (line_start(at) && l.size() > result.size() &&
                    l.compare(l.size() - result.size(), result.size(), result) == 0)
                    return true;
                ++at;
            }
            return false;
        }
        bool failed(const std::string &name) const { return ends(name, "FAIL"); }

        /// The fault named: `stage_n` the first stage to fail, `test` failed in it. Prints the run if not.
        bool named(int stage_n, const std::string &test) const
        {
            const bool right = first_failed() == stage_n && failed(test) &&
                               line("RESULT: ").find("FAILED") != std::string::npos;
            if (!right)
                std::printf("  wanted stage %d, %s; the run printed:\n%s\n", stage_n, test.c_str(), out.c_str());
            return right;
        }

        /// A stage of 0-2 that stops the run: its report on COM1.
        bool fatal(int stage_n) const
        {
            const bool right = out.find("DIAGNOSTICS: STAGE " + std::to_string(stage_n) + " FAILED") != std::string::npos;
            if (!right)
                std::printf("  wanted stage %d to stop the run; it printed:\n%s\n", stage_n, out.c_str());
            return right;
        }
    };

    /// The faulted machine's quick run names `test` in `stage_n`.
    inline void expect(Diag &d, int stage_n, const std::string &test)
    {
        REQUIRE(d.run_by_switch());
        CHECK(d.named(stage_n, test));
    }
} // namespace oo2diag
