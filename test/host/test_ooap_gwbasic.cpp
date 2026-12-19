/**
 * @file test_ooap_gwbasic.cpp
 * @brief The OO-AP's model against GW-BASIC's own answers: ooap's contract (d).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's gwbasic/ data (contracts/gwbasic.md, 0.1), made by oodos's GW-BASIC: MBF mode with SINGLE. Every value
 * matches, and every flag, but for what the owner ruled (that contract's "Ruled at AP4", 1-3, and "Underflow is an
 * allowed difference"): UNF, and INEXACT on an MBF64 load, set by the card where GW-BASIC says nothing; and two CSNGs.
 */

#include "ooap_vectors.h"

using namespace ooapvec;

namespace
{
    unsigned minus_max = 0, dirty_zero = 0; ///< the two ruled records, met

    /// The card's value as the rulings have it.
    bool value_agrees(const std::string &where, const uint8_t *r, const uint8_t (&got)[8])
    {
        constexpr uint8_t MAX64[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
        constexpr uint8_t ZERO64[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        if (where == "edge/fld-mbf64.gwb #14" && !std::memcmp(r + 4, MAX64, 8))
        {
            ++minus_max; // 1: CSNG of the double -max, whose sign GW-BASIC leaves to chance
            return got[0] == r[20] && got[1] == r[21] && ((got[2] ^ r[22]) & 0x7F) == 0 && got[3] == r[23];
        }
        if (where == "edge/fld-mbf64.gwb #17" && !std::memcmp(r + 4, ZERO64, 8))
        {
            ++dirty_zero; // 2: CSNG of a 0 with mantissa bits: GW-BASIC's 00008001, the card's 0
            constexpr uint8_t THEIRS[4] = {0x00, 0x00, 0x80, 0x01}, OURS[4] = {};
            return !std::memcmp(r + 20, THEIRS, 4) && !std::memcmp(got, OURS, 4);
        }
        return !std::memcmp(got, r + 20, size_of(r[38]));
    }
} // namespace

TEST(every_answer_is_gw_basics_but_where_the_owner_ruled)
{
    Card c;
    size_t ran = 0, wrong = 0, flags_only = 0;
    for (const char *set : {"edge", "basic"})
        for (const auto &e : std::filesystem::directory_iterator(std::string(EMU_OOAP_DIR "/gwbasic/") + set))
        {
            const std::vector<uint8_t> f = read_records(e.path(), "OOAPGWB");
            const std::string name = std::string(set) + "/" + e.path().filename().string();
            for (size_t i = 0; i < f.size() / RECORD; ++i, ++ran)
            {
                const uint8_t *r = &f[i * RECORD];
                const std::string where = name + " #" + std::to_string(i);
                const Answer a = answer(c, r);
                const uint8_t(&got)[8] = a.result;
                const uint8_t err = a.err;
                // 3, and underflow's: the flags the card may set where GW-BASIC has none.
                const unsigned may = ooap::UNF | (r[0] == FLD && r[3] == ooap::MBF64 ? ooap::INEXACT : 0u);
                const bool flags = (err & ~may) == (r[36] & ~may) && (r[36] & ~unsigned{err}) == 0;
                flags_only += flags && err != r[36];
                if (!size_of(r[38]) || !value_agrees(where, r, got) || !flags)
                {
                    show(where, r, hex(got, std::min(size_of(r[38]), 8u)), err);
                    ++wrong;
                }
            }
        }
    std::printf("  %zu records, %zu wrong, %zu with UNF or INEXACT besides\n", ran, wrong, flags_only);
    CHECK(ran > 0);
    CHECK_EQ(wrong, 0u);
    CHECK_EQ(minus_max, 1u);
    CHECK_EQ(dirty_zero, 1u);
}

int main() { return ooe::test::run_all(); }
