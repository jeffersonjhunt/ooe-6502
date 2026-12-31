/**
 * @file test_nb_muldiv.cpp
 * @brief The OO-2's north bridge revision 7: the multiplier and divider, and its switch (ooe-6502 issue 165).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md at main 88d8830, "Revision 7: the multiplier and divider", is the spec. Kit oo2/0.17, which
 * will carry `northbridge oo2 rev=7`, isn't made yet: the machine here is kit oo2/0.16's file (frozen, read only)
 * with `rev=7` in place of its `rev=6`, written to the suite's scratch directory. The unit is driven by hand with a
 * 65816's native-mode cycles (Decoder::read_cycle(), write_cycle()), CPU 1's by Decoder::select_cpu(1), as the
 * CPU pair makes them; CPU 1's socket stays empty, which changes nothing in the bridge.
 *
 * - nb_muldiv_exact: products, quotients and remainders equal to the exact integers at the edges (0, 1, all ones,
 *   the top bit) at 16, 32 and 64 bits, with junk in the operands' bytes past the width and the result's bytes past
 *   it reading 0. Guards a result that differs from the exact integer.
 * - nb_muldiv_flags: a divide by zero sets DZ (the quotient all ones, the remainder A's low N bits) and a quotient
 *   that doesn't fit sets OVF (all ones, 0), at the boundary (the dividend's high half equal to B) too, and the next
 *   start clears both. Guards divide by zero or overflow not flagged.
 * - nb_muldiv_per_cpu: each CPU's operands and results are its own at the same address, and one CPU's operation
 *   never holds the other's cycles. Guards one CPU's operands or result seen by the other.
 * - nb_muldiv_early_read_waits: a read straight after a 64-bit divide's start is held by RDY until the divide's
 *   end (65 of the master's ticks, 7 to a CPU cycle) and reads the whole quotient; a write is held too, and lands
 *   after; once the operation is over nothing waits. Guards a result read early giving a partial value instead of
 *   waiting.
 * - nb_muldiv_off_is_rev6: with the switch off the same file is revision 6: ID $D6, STATUS's revision 6, the
 *   unit's block reading $FF and dropping writes, every register of $00-$17F read as a `rev=6` file's are. Guards
 *   the switch off leaving ID $D7 or the block readable.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    ScratchDir scratch("test_nb_muldiv");

    __extension__ typedef unsigned __int128 U128; // the operands' and the product's width (-Wpedantic)

    constexpr uint32_t NB = 0xF8D000;
    using B = Oo2Bridge;

    /// Kit oo2/0.16's machine file, its flash image by its full path, its bridge `rev`. @return the file's path
    std::string machine(const std::string &rev)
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
        if (!replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom") ||
            !replace("northbridge  oo2  rev=6", "northbridge  oo2  " + rev))
            std::printf("  the kit's machine file isn't as this suite expects\n");
        const std::string path = scratch.file("oo-2-" + rev + ".machine");
        std::ofstream(path) << text;
        return path;
    }

    /// The machine, loaded and reset, its bridge driven by hand with native mode's cycles.
    struct Oo2
    {
        Rig rig;
        bool ok{false};

        explicit Oo2(const std::string &rev, bool muldiv = true)
        {
            rig.set_muldiv(muldiv);
            ok = rig.load(machine(rev));
            if (!ok)
                std::printf("  %s\n", rig.error().c_str());
        }
        Decoder &bus() { return rig.session().machine().bus(); }
        /// The CPU making the cycles from here, 0 or 1, at the machine's time.
        void cpu(unsigned n) { bus().select_cpu(n, bus().now()); }
        uint8_t rd(uint32_t offset) { return bus().read_cycle(NB + offset, BusCycle::STATUS_VDA); }
        void wr(uint32_t offset, uint8_t data) { bus().write_cycle(NB + offset, data, BusCycle::STATUS_VDA); }
        /// `n` bytes from `offset`, little-endian.
        U128 rd_n(uint32_t offset, unsigned n)
        {
            U128 v = 0;
            for (unsigned i = 0; i < n; ++i)
                v |= U128{rd(offset + i)} << (8 * i);
            return v;
        }
        void wr_n(uint32_t offset, U128 v, unsigned n)
        {
            for (unsigned i = 0; i < n; ++i)
                wr(offset + i, static_cast<uint8_t>(v >> (8 * i)));
        }
        /// An operation at width `bits` as the spec's example makes one: MDCTL, then A's 16 bytes, then B's bytes to
        /// its high byte at the width, last. B's bytes past the width are written first, with `junk`.
        void op(bool div, unsigned bits, U128 a, uint64_t b, uint8_t junk = 0xA5)
        {
            const uint8_t width = bits == 16 ? B::MD_W16 : bits == 32 ? B::MD_W32 : B::MD_W64;
            wr(B::MDCTL, static_cast<uint8_t>((div ? B::MD_DIV : B::MD_MUL) | width));
            wr_n(B::MDA, a, B::MDA_BYTES);
            for (unsigned i = bits / 8; i < B::MDB_BYTES; ++i)
                wr(B::MDB + i, junk); // past the width: they start nothing and count for nothing
            wr_n(B::MDB, b, bits / 8);
        }
        /// The result's 16 bytes.
        U128 result() { return rd_n(B::MDP, B::MDP_BYTES); }
    };

    U128 ones(unsigned bits) { return bits == 128 ? ~U128{0} : (U128{1} << bits) - 1; }

    /// A value's hex, for a failure's message.
    std::string hex(U128 v)
    {
        char buf[40];
        std::snprintf(buf, sizeof buf, "%016llx%016llx", static_cast<unsigned long long>(v >> 64),
                      static_cast<unsigned long long>(v));
        return buf;
    }
} // namespace

TEST(nb_muldiv_exact)
{
    Oo2 m("rev=7");
    REQUIRE(m.ok);
    CHECK_EQ(m.rd(B::ID), B::ID_V7);
    CHECK_EQ(m.rd(B::STATUS) >> 4, 7);
    CHECK_EQ(m.result(), U128{0}); // the reset's
    CHECK_EQ(m.rd(B::MDCTL), 0);
    CHECK_EQ(m.rd(B::MDST), 0);
    int wrong = 0;
    for (const unsigned n : {64u, 16u, 32u, 64u}) // a wide result first, so a narrower one must clear its bytes
    {
        const uint64_t all = static_cast<uint64_t>(ones(n));
        const uint64_t top = uint64_t{1} << (n - 1);
        const std::vector<uint64_t> edge = {0, 1, 2, top - 1, top, top + 1, all - 1, all, all / 3};
        for (const uint64_t x : edge)
            for (const uint64_t y : edge)
            {
                // A's bytes past N hold junk: a multiply uses its low N bits alone.
                m.op(false, n, (~ones(n) & ~U128{0} / 0xFF * 0x5A) | x, y);
                const U128 want = U128{x} * y;
                if (m.result() != want || m.rd(B::MDST) != 0)
                {
                    if (++wrong <= 5)
                        std::printf("  %u-bit %s x %s: %s, want %s\n", n, hex(x).c_str(), hex(y).c_str(),
                                    hex(m.result()).c_str(), hex(want).c_str());
                }
            }
        // Divides that fit: the dividend's high N bits below B, its low N bits each edge.
        for (const uint64_t d : edge)
        {
            if (d == 0)
                continue;
            for (const uint64_t high : {uint64_t{0}, uint64_t{1}, d - 1, d / 2})
                for (const uint64_t low : edge)
                {
                    if (high >= d)
                        continue;
                    const U128 dividend = n == 64 ? (U128{high} << 64 | low)
                                                  : ((U128{high} << n) | (low & all));
                    // A's bytes past 2N hold junk (at 64 bits there are none).
                    const U128 a = n == 64 ? dividend : (~ones(2 * n) & ~U128{0} / 0xFF * 0x3C) | dividend;
                    m.op(true, n, a, d);
                    const U128 q = dividend / d, r = dividend % d;
                    const U128 got = m.result();
                    const U128 want = q | r << 64;
                    if (got != want || m.rd(B::MDST) != 0)
                    {
                        if (++wrong <= 5)
                            std::printf("  %u-bit %s / %s: %s, want %s\n", n, hex(dividend).c_str(), hex(d).c_str(),
                                        hex(got).c_str(), hex(want).c_str());
                    }
                }
        }
    }
    CHECK_EQ(wrong, 0);
    // The operands stay: a start changes none of them, and one B rewritten repeats the operation on the same A.
    m.op(false, 32, 0x12345678, 0x9ABCDEF0);
    CHECK_EQ(m.rd_n(B::MDA, 4), U128{0x12345678});
    CHECK_EQ(m.rd_n(B::MDB, 4), U128{0x9ABCDEF0});
    m.wr_n(B::MDB, 3, 4);
    CHECK_EQ(m.result(), U128{0x12345678} * 3);
    // No read side effects: the result read twice, the same.
    CHECK_EQ(m.result(), U128{0x12345678} * 3);
    // A write of B's high byte at another width starts nothing: $113 at 16 bits.
    m.wr(B::MDCTL, B::MD_W16);
    m.wr(B::MDB + 3, 0x77);
    CHECK_EQ(m.result(), U128{0x12345678} * 3);
    // WIDTH 3 is reserved: a write of it keeps the width (16 here), DIV as written.
    m.wr(B::MDCTL, B::MD_DIV | 0x03);
    CHECK_EQ(m.rd(B::MDCTL), B::MD_DIV | B::MD_W16);
}

TEST(nb_muldiv_flags)
{
    Oo2 m("rev=7");
    REQUIRE(m.ok);
    for (const unsigned n : {16u, 32u, 64u})
    {
        const U128 all = ones(n);
        // Divide by zero: DZ, the quotient all ones, the remainder A's low N bits. B's bytes past N are junk, not 0.
        const U128 a = (U128{0x0123456789ABCDEF} << 64) | 0xFEDCBA9876543210u;
        m.op(true, n, a, 0);
        CHECK_EQ(m.rd(B::MDST), B::MD_DZ);
        CHECK_EQ(m.result(), all | (a & all) << 64);
        // The next start clears it.
        m.op(true, n, 10, 3);
        CHECK_EQ(m.rd(B::MDST), 0);
        CHECK_EQ(m.result(), U128{3} | U128{1} << 64);
        // Overflow at its boundary: the dividend's high N bits equal to B.
        const uint64_t d = static_cast<uint64_t>(all / 5);
        m.op(true, n, U128{d} << n | 7, d);
        CHECK_EQ(m.rd(B::MDST), B::MD_OVF);
        CHECK_EQ(m.result(), all);
        // And above it: the high N bits all ones, B 1.
        m.op(true, n, ones(2 * n), 1);
        CHECK_EQ(m.rd(B::MDST), B::MD_OVF);
        CHECK_EQ(m.result(), all);
        // A multiply clears it, and never sets either.
        m.op(false, n, all, static_cast<uint64_t>(all));
        CHECK_EQ(m.rd(B::MDST), 0);
        CHECK_EQ(m.result(), all * all);
        // Divide by zero is flagged before overflow: B 0 with any dividend.
        m.op(true, n, ones(2 * n), 0);
        CHECK_EQ(m.rd(B::MDST), B::MD_DZ);
        // MDST is read only: a write leaves it.
        m.wr(B::MDST, 0);
        CHECK_EQ(m.rd(B::MDST), B::MD_DZ);
        CHECK_EQ(m.rd(B::MDST + 1), 0xFF); // $132: reserved, so a 16-bit load of MDST reads $FF above it
    }
}

TEST(nb_muldiv_per_cpu)
{
    Oo2 m("rev=7");
    REQUIRE(m.ok);
    m.cpu(0);
    m.op(false, 32, 0x11111111, 0x22222222);
    m.cpu(1);
    // CPU 1's copy at reset, whatever CPU 0 wrote.
    CHECK_EQ(m.rd_n(B::MDA, 16), U128{0});
    CHECK_EQ(m.rd_n(B::MDB, 8), U128{0});
    CHECK_EQ(m.result(), U128{0});
    CHECK_EQ(m.rd(B::MDCTL), 0);
    m.op(true, 16, 1000, 7);
    CHECK_EQ(m.result(), U128{142} | U128{6} << 64);
    m.cpu(0);
    CHECK_EQ(m.rd(B::MDCTL), B::MD_W32);
    CHECK_EQ(m.rd_n(B::MDA, 16), U128{0x11111111});
    CHECK_EQ(m.result(), U128{0x11111111} * 0x22222222);
    // CPU 0's divide by zero is its own flag.
    m.op(true, 16, 5, 0);
    CHECK_EQ(m.rd(B::MDST), B::MD_DZ);
    m.cpu(1);
    CHECK_EQ(m.rd(B::MDST), 0);
    CHECK_EQ(m.rd(B::MDCTL), B::MD_DIV | B::MD_W16);
    // CPU 0's 64-bit divide running holds none of CPU 1's cycles: it runs its own beside it.
    m.cpu(0);
    const U128 big = U128{5} << 64 | 123;
    m.op(true, 64, big, 0x1234567890ABCDEFu);
    m.cpu(1);
    (void)m.rd(B::MDQ);
    CHECK_EQ(m.bus().wait_states(), 0u);
    m.op(true, 16, 9, 2);
    CHECK_EQ(m.result(), U128{4} | U128{1} << 64);
    m.cpu(0);
    CHECK_EQ(m.rd(B::MDST), 0);
    CHECK_EQ(m.result(), big / 0x1234567890ABCDEFu | (big % 0x1234567890ABCDEFu) << 64);
}

TEST(nb_muldiv_early_read_waits)
{
    Oo2 m("rev=7");
    REQUIRE(m.ok);
    // The spec's figures: a 64-bit divide is done 1 + 64 of the master's ticks after the end of the cycle that
    // writes B's high byte, at 7 ticks a CPU cycle; so a cycle to the block ends no earlier than 10 cycles on.
    constexpr unsigned TICKS = 1 + 64, PER_CYCLE = 7;
    constexpr uint64_t DONE = (TICKS + PER_CYCLE - 1) / PER_CYCLE;
    const U128 dividend = (U128{0x0FEDCBA987654321} << 64) | 0x0123456789ABCDEFu;
    const uint64_t d = 0x1234567890ABCDEFu;
    m.op(true, 64, dividend, d);
    const uint64_t started = m.bus().now(); // the end of the start's cycle
    const uint8_t q0 = m.rd(B::MDQ);         // straight after it
    CHECK(m.bus().wait_states() > 0);
    CHECK(m.bus().now() >= started + DONE); // held to the divide's end
    CHECK_EQ(q0, static_cast<uint8_t>(dividend / d));
    CHECK_EQ(m.result(), dividend / d | (dividend % d) << 64); // the whole of it, once it has ended
    CHECK_EQ(m.bus().wait_states(), 0u);                       // and over: nothing waits
    // A write straight after a start is held too, and lands after the operation has read the old A.
    m.op(true, 64, dividend, d);
    const uint64_t again = m.bus().now();
    m.wr(B::MDA, 0x00);
    CHECK(m.bus().now() >= again + DONE);
    CHECK_EQ(m.rd(B::MDA), 0x00);
    CHECK_EQ(m.result(), dividend / d | (dividend % d) << 64);
    // The other cases the spec counts: a multiply is done before the next cycle ends, so that never waits.
    m.op(false, 64, ones(64), ~uint64_t{0});
    (void)m.rd(B::MDP);
    CHECK_EQ(m.bus().wait_states(), 0u);
}

TEST(nb_muldiv_off_is_rev6)
{
    Oo2 off("rev=7", false);
    Oo2 rev6("rev=6");
    REQUIRE(off.ok && rev6.ok);
    CHECK_EQ(off.rd(B::ID), B::ID_V6);
    CHECK_EQ(off.rd(B::STATUS) >> 4, 6);
    // The block reads $FF and drops writes: operands written and a start made, nothing reads back.
    off.op(false, 16, 0x1234, 0x5678);
    rev6.op(false, 16, 0x1234, 0x5678); // the same cycles on both
    // Every register, $00-$17F, as the `rev=6` file's bridge reads them, in the same order from the same reset; but
    // the carried clock's (RTCCTL, SEC-MSSH, TBCTL-TBDIVH: revision 4's model on both, the RTC the host's time here).
    int differ = 0, readable = 0;
    for (uint32_t o = 0; o < B::MD_END; ++o)
    {
        if (o == B::RTCCTL || (o >= B::SEC && o <= B::MSSH) || (o >= B::TBCTL && o <= B::TBDIVH))
            continue;
        const uint8_t a = off.rd(o), b = rev6.rd(o);
        if (a != b && ++differ <= 5)
            std::printf("  $%03X: $%02X, revision 6's $%02X\n", static_cast<unsigned>(o), a, b);
        if (o >= B::MD_BLOCK && a != 0xFF && ++readable <= 5)
            std::printf("  $%03X reads $%02X\n", static_cast<unsigned>(o), a);
    }
    CHECK_EQ(differ, 0);
    CHECK_EQ(readable, 0);
    // On, the default, the same file is revision 7.
    Oo2 on("rev=7");
    REQUIRE(on.ok);
    CHECK_EQ(on.rd(B::ID), B::ID_V7);
    CHECK_EQ(on.rd(B::STATUS) >> 4, 7);
}

int main()
{
    return run_all();
}
