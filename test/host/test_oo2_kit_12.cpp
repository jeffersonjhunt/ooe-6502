/**
 * @file test_oo2_kit_12.cpp
 * @brief The OO-2's kit oo2/0.12: the monitor's dump stops at FFFFFF under BIOS 0.12; BIOS 0.11's cases.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.12 is oo-2's machine file (oo2/0.11's) and ROM BIOS 0.12, as oo-2's tools/make_kit.py wrote them (its
 * MANIFEST, held by tools/check_kit.py). BIOS 0.12 (oo-2's hw/bios.md, decisions 41-42) fixes the owner's report of
 * 2026-12-07, "FFFFF0.FFFFFF start printing data from 000000": the dump's address wraps to 000000 after FFFFFF, which
 * isn't past an end of FFFFFF, and BIOS 0.11 asked again after the row and started afresh from 000000. These cases
 * boot the kit with no SD card to the monitor and type on COM1, as a user would:
 *   - FFFFF0.FFFFFF prints one row, FFFFF0's 16 bytes and their text, then the prompt; nothing from 000000 (fails
 *     on oo2/0.11: rows from 000000 on until a key);
 *   - FFFFFF.FFFFFF prints one row of one byte, its text under the others', then the prompt; and '.' after it goes
 *     on from 000000, where the address wrapped;
 *   - 1000.101F, the control: two rows, then the prompt.
 *
 * test_oo2_kit_11's cases (and through it 09's to 05's) run here on oo2/0.12 with its banner and version;
 * test_oo2_kit_12_carried runs test_oo2_kit_04's. The diagnostics are test_oo2_diag's.
 */

#ifndef EMU_OO2_BANNER
#define EMU_OO2_BANNER "OO-2 BIOS 0.12"
#endif
#ifndef EMU_OO2_MINOR
#define EMU_OO2_MINOR 12
#endif
#include "test_oo2_kit_11.cpp"

#include <cctype>
#include <cstdio>

namespace
{
    namespace dumps
    {
        const std::string PROMPT = "\r\n*";

        /// The dump's rows in `out`: the lines that start with six hex digits and a colon.
        std::vector<std::string> rows(const std::string &out)
        {
            std::vector<std::string> r;
            size_t at = 0;
            while (at < out.size())
            {
                size_t end = out.find("\r\n", at);
                if (end == std::string::npos)
                    end = out.size();
                const std::string line = out.substr(at, end - at);
                bool row = line.size() > 7 && line[6] == ':';
                for (size_t i = 0; row && i < 6; i++)
                    row = std::isxdigit(static_cast<unsigned char>(line[i])) != 0;
                if (row)
                    r.push_back(line);
                at = end + 2;
            }
            return r;
        }

        /// The row the monitor prints for `n` bytes (1-16) from `addr`, as the CPU reads them: the address, each
        /// byte, a short row's padding, two spaces and the text ('.' for a control character or $7F up).
        std::string row_of(Rig &rig, uint32_t addr, unsigned n)
        {
            char buf[8];
            std::snprintf(buf, sizeof buf, "%06X:", static_cast<unsigned>(addr));
            std::string hex = buf, text;
            for (unsigned i = 0; i < n; i++)
            {
                const uint8_t b = rig.peek_cpu((addr + i) & 0xFFFFFF);
                std::snprintf(buf, sizeof buf, " %02X", b);
                hex += buf;
                text += (b < 0x20 || b >= 0x7F) ? '.' : static_cast<char>(b);
            }
            return hex + std::string(3 * (16 - n), ' ') + "  " + text;
        }

        /// A line typed on COM1, and what the monitor answered up to its next prompt (2 s of the machine's at
        /// most: a dump that runs on doesn't get there). Not printed on a failure: a runaway dump is long.
        struct Answer
        {
            bool prompt;
            std::string out;
        };
        Answer typed(Rig &rig, const std::string &line)
        {
            rig.take_output();
            rig.type(line + "\r");
            const bool got = rig.wait_for(PROMPT, ms(2000)); // the echo's line ends in CR LF, then the rows, then '*'
            Answer a{got, rig.take_output()};
            if (!got)
                std::printf("  no prompt after \"%s\": %zu bytes, %zu rows\n", line.c_str(), a.out.size(),
                            rows(a.out).size());
            return a;
        }
    } // namespace dumps
} // namespace

// ---- BIOS 0.12: the dump stops at FFFFFF --------------------------------------------------------------------

TEST(a_dump_to_ffffff_prints_its_row_and_stops_ffffff0_ffffff)
{
    using namespace dumps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    const Answer a = typed(m.rig, "FFFFF0.FFFFFF");
    CHECK(a.prompt);
    const std::vector<std::string> r = rows(a.out);
    CHECK_EQ(r.size(), size_t{1});
    if (!r.empty())
        CHECK_EQ(r[0], row_of(m.rig, 0xFFFFF0, 16));
    CHECK(a.out.find("000000:") == std::string::npos);
}

TEST(a_dump_of_the_last_byte_alone_ffffff_ffffff_and_dot_goes_on_from_000000)
{
    using namespace dumps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    const Answer a = typed(m.rig, "FFFFFF.FFFFFF");
    CHECK(a.prompt);
    std::vector<std::string> r = rows(a.out);
    CHECK_EQ(r.size(), size_t{1});
    if (!r.empty())
        CHECK_EQ(r[0], row_of(m.rig, 0xFFFFFF, 1)); // its text under a full row's
    CHECK(a.out.find("000000:") == std::string::npos);
    // '.' on from the last address: the dump's address wrapped to 000000 (oo-2's hw/bios.md, decision 41).
    const Answer b = typed(m.rig, ".000F");
    CHECK(b.prompt);
    r = rows(b.out);
    CHECK_EQ(r.size(), size_t{1});
    if (!r.empty())
        CHECK_EQ(r[0], row_of(m.rig, 0x000000, 16));
}

TEST(a_dump_in_the_middle_of_memory_prints_its_rows_1000_101f)
{
    using namespace dumps;
    boot::BootKit m{{}};
    REQUIRE(m.ok);
    REQUIRE(m.until(boot::MONITOR));
    const Answer a = typed(m.rig, "1000.101F");
    CHECK(a.prompt);
    const std::vector<std::string> r = rows(a.out);
    CHECK_EQ(r.size(), size_t{2});
    if (r.size() == 2)
    {
        CHECK_EQ(r[0], row_of(m.rig, 0x001000, 16));
        CHECK_EQ(r[1], row_of(m.rig, 0x001010, 16));
    }
}
