/**
 * @file test_ooap_lanes.cpp
 * @brief The OO-AP's lane unit (ooap_lanes.h) against ooap's ref.lanes, case by case.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * test/host/ooap_lanes/lanes.txt is ref.lanes' answers at the pin (tools/ooap_lanes.py writes it from an ooap
 * checkout, and --check holds the committed file to it): every L operation at each lane width and FIXED, with SAT
 * and UNSIGNED, over a fixed seed's slots and the lanes' edges, and the reductions. The lane unit here was written
 * from the same page as ref.lanes, separately; each case's slot, flags and first lane (a reduction's value, element
 * and flags) must be ref's.
 */

#include "harness.h"

#include "ooap_lanes.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::emu;

namespace
{
    uint64_t hex64(const std::string &s) { return std::stoull(s, nullptr, 16); }
} // namespace

TEST(lanes_match_ref_vectors)
{
    std::ifstream in(EMU_OOAP_LANES "/lanes.txt");
    REQUIRE(in.good());
    std::string line;
    size_t runs = 0, reduces = 0, wrong = 0;
    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream ss(line);
        std::string kind, op, width, flags, param, fixed, eq;
        ss >> kind >> op >> width >> flags >> param >> fixed;
        const auto u8 = [](const std::string &s) { return static_cast<uint8_t>(std::stoul(s, nullptr, 16)); };
        bool ok = true;
        std::string got;
        if (kind == "run")
        {
            std::string index, a, b, r0, r1, slot, f, first;
            ss >> index >> a >> b >> r0 >> r1 >> eq >> slot >> f >> first;
            const std::vector<int64_t> regs{static_cast<int64_t>(hex64(r0)), static_cast<int64_t>(hex64(r1))};
            ooap::lanes::Result res;
            ok = ooap::lanes::run(u8(op), static_cast<unsigned>(std::stoul(width)), hex64(a), hex64(b), u8(flags),
                                  static_cast<uint16_t>(std::stoul(param, nullptr, 16)), regs, fixed == "1",
                                  static_cast<uint32_t>(std::stoul(index, nullptr, 16)), res);
            const bool vrand = u8(op) == 0x45;
            ok = ok && res.slot == hex64(slot) && (vrand ? res.state == hex64(f) : res.flags == hex64(f)) &&
                 res.first == std::stoi(first);
            char buf[96];
            std::snprintf(buf, sizeof buf, "%016llx %x %d", static_cast<unsigned long long>(res.slot),
                          vrand ? res.state : unsigned{res.flags}, res.first);
            got = buf;
            ++runs;
        }
        else
        {
            std::string n;
            ss >> n;
            std::vector<uint64_t> a, b;
            std::string s;
            for (unsigned i = 0; i < std::stoul(n); ++i)
            {
                ss >> s;
                a.push_back(hex64(s));
            }
            ss >> s;
            if (s != "-")
            {
                b.push_back(hex64(s));
                for (unsigned i = 1; i < std::stoul(n); ++i)
                {
                    ss >> s;
                    b.push_back(hex64(s));
                }
            }
            std::string value, element, f;
            ss >> eq >> value >> element >> f;
            ooap::lanes::Reduced res;
            ok = ooap::lanes::reduce(u8(op), static_cast<unsigned>(std::stoul(width)), a, u8(flags),
                                     static_cast<uint16_t>(std::stoul(param, nullptr, 16)), fixed == "1", b, res);
            ok = ok && static_cast<uint64_t>(res.value) == hex64(value) && res.element == std::stoll(element) &&
                 res.flags == hex64(f);
            char buf[96];
            std::snprintf(buf, sizeof buf, "%llx %lld %x", static_cast<unsigned long long>(res.value),
                          static_cast<long long>(res.element), unsigned{res.flags});
            got = buf;
            ++reduces;
        }
        if (!ok && wrong++ < 10)
            std::printf("  %s\n    got %s\n", line.c_str(), got.c_str());
    }
    std::printf("  %zu slots and %zu reductions, %zu wrong\n", runs, reduces, wrong);
    CHECK(runs > 0 && reduces > 0);
    CHECK_EQ(wrong, 0u);
}

int main() { return ooe::test::run_all(); }
