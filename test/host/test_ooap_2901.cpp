/**
 * @file test_ooap_2901.cpp
 * @brief The OO-AP engine's Am2901 slice group (ooap_engine.h): every source, function and destination, by hand.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Written from ooap's docs/spec.md, section 8 ("Slices"), and docs/microword.md ("The slices", "CARRY"), and worked
 * by hand, never from a datasheet's tables or from ooap's usim.py. Most cases are on the exponent group's 12 bits,
 * where a value reads at a glance; the widths' own cases are on the mantissa's 40. The failure each guards: a
 * slice's case wrong, which every microword that uses it would carry into both groups (ooe-6502 issue 136).
 */

#include "harness.h"
#include "ooap_engine.h"

using ooe::emu::ooap::Am2901;
using Fill = Am2901::Fill;

namespace
{
    // I8-I0: the destination, the function, the source (spec, section 8)
    enum Src : unsigned { AQ, AB, ZQ, ZB, ZA, DA, DQ, DZ };
    enum Func : unsigned { ADD, SUBR, SUBS, OR, AND, NOTRS, EXOR, EXNOR };
    enum Dest : unsigned { QREG, NOP, RAMA, RAMF, RAMQD, RAMD, RAMQU, RAMU };

    constexpr unsigned I(Dest d, Func f, Src s) { return d << 6 | f << 3 | s; }

    /// A 12-bit group with R1 = a, R2 = b and Q = q.
    Am2901 group(uint64_t a, uint64_t b, uint64_t q, unsigned bits = 12)
    {
        Am2901 g(bits);
        g.set_reg(1, a);
        g.set_reg(2, b);
        g.set_q(q);
        return g;
    }
} // namespace

TEST(each_source_feeds_r_and_s)
{
    // A, B, Q and D each one bit of their own, ORed: R OR S shows which two the source took
    Am2901 g = group(0x001, 0x010, 0x100);
    const uint64_t d = 0x400;
    const uint64_t want[] = {0x101, 0x011, 0x100, 0x010, 0x001, 0x401, 0x500, 0x400};
    for (unsigned s = AQ; s <= DZ; ++s)
    {
        const auto r = g.compute(I(NOP, OR, Src(s)), 1, 2, d, 0, Fill::ZERO);
        CHECK_EQ(r.f, want[s]);
        CHECK_EQ(r.y, want[s]);
    }
    // S - R (S + not R + 1) on each, its operands distinct: R and S swapped gives another value (R142-4)
    const uint64_t sub[] = {0x0FF, 0x00F, 0x100, 0x010, 0x001, 0xC01, 0xD00, 0xC00};
    for (unsigned s = AQ; s <= DZ; ++s)
        CHECK_EQ(g.compute(I(NOP, SUBR, Src(s)), 1, 2, d, 1, Fill::ZERO).f, sub[s]);
}

TEST(the_arithmetic_functions_their_carry_and_overflow)
{
    Am2901 g = group(5, 3, 0);
    auto r = g.compute(I(NOP, ADD, AB), 1, 2, 0, 0, Fill::ZERO); // R + S: 5 + 3
    CHECK_EQ(r.f, 8u);
    CHECK(!r.cout && !r.ovr);
    r = g.compute(I(NOP, ADD, AB), 1, 2, 0, 1, Fill::ZERO); // and the carry-in
    CHECK_EQ(r.f, 9u);
    r = g.compute(I(NOP, SUBS, AB), 1, 2, 0, 1, Fill::ZERO); // R - S: 5 - 3, no borrow, so C
    CHECK_EQ(r.f, 2u);
    CHECK(r.cout && !r.ovr);
    r = g.compute(I(NOP, SUBR, AB), 1, 2, 0, 1, Fill::ZERO); // S - R: 3 - 5 = -2, a borrow, so no C
    CHECK_EQ(r.f, 0xFFEu);
    CHECK(!r.cout && !r.ovr);
    r = g.compute(I(NOP, SUBR, AB), 1, 2, 0, 0, Fill::ZERO); // S + not R, no carry-in: 3 - 5 - 1
    CHECK_EQ(r.f, 0xFFDu);

    g = group(0xFFF, 0x001, 0);
    r = g.compute(I(NOP, ADD, AB), 1, 2, 0, 0, Fill::ZERO); // -1 + 1: C out of the top, into it as well: no V
    CHECK_EQ(r.f, 0u);
    CHECK(r.cout && !r.ovr);
    g = group(0x7FF, 0x001, 0);
    r = g.compute(I(NOP, ADD, AB), 1, 2, 0, 0, Fill::ZERO); // the largest positive + 1: V, no C
    CHECK_EQ(r.f, 0x800u);
    CHECK(!r.cout && r.ovr);
    g = group(0x800, 0x001, 0);
    r = g.compute(I(NOP, SUBS, AB), 1, 2, 0, 1, Fill::ZERO); // the most negative - 1: V, and C (no borrow)
    CHECK_EQ(r.f, 0x7FFu);
    CHECK(r.cout && r.ovr);
}

TEST(the_logic_functions_give_c_and_v_0)
{
    Am2901 g = group(0x0F5, 0xF33, 0);
    const uint64_t r = 0x0F5, s = 0xF33;
    const uint64_t want[] = {r | s, r & s, ~r & s & 0xFFF, r ^ s, ~(r ^ s) & 0xFFF};
    for (unsigned f = OR; f <= EXNOR; ++f)
    {
        const auto x = g.compute(I(NOP, Func(f), AB), 1, 2, 0, 1, Fill::ZERO); // a carry-in, which they ignore
        CHECK_EQ(x.f, want[f - OR]);
        CHECK(!x.cout && !x.ovr);
    }
    g = group(0xFFF, 0xFFF, 0); // all ones: an add would carry out, AND doesn't
    const auto x = g.compute(I(NOP, AND, AB), 1, 2, 0, 1, Fill::ZERO);
    CHECK(!x.cout && !x.ovr);
}

TEST(the_plain_destinations_and_the_y_bus)
{
    Am2901 g = group(0x123, 0x456, 0x789);
    const uint64_t d = 0xABC; // F = D (DZ, OR)
    auto r = g.compute(I(QREG, OR, DZ), 1, 2, d, 0, Fill::ZERO);
    CHECK(r.q_write && !r.ram_write);
    CHECK_EQ(r.q, d);
    CHECK_EQ(r.y, d);
    r = g.compute(I(NOP, OR, DZ), 1, 2, d, 0, Fill::ZERO);
    CHECK(!r.q_write && !r.ram_write);
    CHECK_EQ(r.y, d);
    r = g.compute(I(RAMA, OR, DZ), 1, 2, d, 0, Fill::ZERO); // RAM[B] <- F, and Y is A
    CHECK(r.ram_write && !r.q_write);
    CHECK_EQ(r.ram, d);
    CHECK_EQ(r.b, uint8_t{2});
    CHECK_EQ(r.y, 0x123u);
    CHECK_EQ(r.f, d);
    r = g.compute(I(RAMF, OR, DZ), 1, 2, d, 0, Fill::ZERO);
    CHECK(r.ram_write && !r.q_write);
    CHECK_EQ(r.y, d);

    // nothing changes until the cycle's end, and then only what the destination names
    CHECK_EQ(g.reg(2), 0x456u);
    g.commit(g.compute(I(RAMF, OR, DZ), 1, 2, d, 0, Fill::ZERO));
    CHECK_EQ(g.reg(2), d);
    CHECK_EQ(g.reg(1), 0x123u);
    CHECK_EQ(g.q(), 0x789u);
    g.commit(g.compute(I(QREG, OR, ZA), 1, 2, 0, 0, Fill::ZERO));
    CHECK_EQ(g.q(), 0x123u);
}

TEST(the_shifters_move_ram_and_q_as_one_register)
{
    // F = $805: 1000 0000 0101. Q = $80A: 1000 0000 1010.
    Am2901 g = group(0, 0, 0x80A);
    const uint64_t f = 0x805;
    auto r = g.compute(I(RAMQD, OR, DZ), 1, 2, f, 0, Fill::ZERO); // down: F's bit 0 into Q's top
    CHECK_EQ(r.ram, 0x402u);
    CHECK_EQ(r.q, 0xC05u);
    CHECK_EQ(r.y, f); // Y is F, before the shifter
    CHECK_EQ(r.written, 0x402u);
    r = g.compute(I(RAMQD, OR, DZ), 1, 2, f, 0, Fill::ONE);
    CHECK_EQ(r.ram, 0xC02u);
    CHECK_EQ(r.out_bit, -1); // RAMQD keeps its bit in Q
    r = g.compute(I(RAMD, OR, DZ), 1, 2, f, 0, Fill::ZERO); // RAM alone: the bit out is RAMD's
    CHECK_EQ(r.ram, 0x402u);
    CHECK(!r.q_write);
    CHECK_EQ(r.out_bit, 1);
    r = g.compute(I(RAMD, OR, DZ), 1, 2, 0x804, 0, Fill::ZERO);
    CHECK_EQ(r.out_bit, 0);
    r = g.compute(I(RAMQU, OR, DZ), 1, 2, f, 0, Fill::ZERO); // up: Q's top into RAM's bottom
    CHECK_EQ(r.ram, 0x00Bu);
    CHECK_EQ(r.q, 0x014u);
    r = g.compute(I(RAMQU, OR, DZ), 1, 2, f, 0, Fill::ONE);
    CHECK_EQ(r.q, 0x015u);
    r = g.compute(I(RAMU, OR, DZ), 1, 2, f, 0, Fill::ONE);
    CHECK_EQ(r.ram, 0x00Bu);
    CHECK(!r.q_write);
    r = g.compute(I(RAMU, OR, DZ), 1, 2, f, 0, Fill::ZERO);
    CHECK_EQ(r.ram, 0x00Au);
}

TEST(the_fills_that_name_this_cycle)
{
    // an add's carry out into a down shift: $FFF + $002 = $001 and C, halved with C on top
    Am2901 g = group(0xFFF, 0x002, 0);
    auto r = g.compute(I(RAMD, ADD, AB), 1, 2, 0, 0, Fill::COUT);
    CHECK_EQ(r.f, 1u);
    CHECK_EQ(r.ram, 0x800u);
    // an arithmetic shift: F's top bit again
    r = g.compute(I(RAMD, OR, DZ), 1, 2, 0x805, 0, Fill::SIGN);
    CHECK_EQ(r.ram, 0xC02u);
    r = g.compute(I(RAMD, OR, DZ), 1, 2, 0x405, 0, Fill::SIGN);
    CHECK_EQ(r.ram, 0x202u);
}

TEST(the_mantissa_group_is_40_bits)
{
    Am2901 g = group(0xFFFFFFFFFF, 1, 0, 40);
    auto r = g.compute(I(NOP, ADD, AB), 1, 2, 0, 0, Fill::ZERO); // the carry out of bit 39
    CHECK_EQ(r.f, 0u);
    CHECK(r.cout && !r.ovr);
    g = group(0x7FFFFFFFFF, 1, 0, 40);
    r = g.compute(I(NOP, ADD, AB), 1, 2, 0, 0, Fill::ZERO);
    CHECK_EQ(r.f, 0x8000000000u);
    CHECK(!r.cout && r.ovr);
    // up across all 40: F's top bit falls off, Q's top comes in
    g = group(0, 0, 0x8000000001, 40);
    r = g.compute(I(RAMQU, OR, DZ), 1, 2, 0x8000000001, 0, Fill::ONE);
    CHECK_EQ(r.ram, 0x0000000003u);
    CHECK_EQ(r.q, 0x0000000003u);
    r = g.compute(I(RAMQD, OR, DZ), 1, 2, 0x0000000003, 0, Fill::ZERO);
    CHECK_EQ(r.ram, 0x0000000001u);
    CHECK_EQ(r.q, 0xC000000000u);
    // D and the registers are held to the width
    r = g.compute(I(RAMF, OR, DZ), 1, 2, 0xFFFFFFFFFFFF, 0, Fill::ZERO);
    CHECK_EQ(r.f, 0xFFFFFFFFFFu);
}

TEST(a_and_b_may_name_one_register)
{
    // the two ports read the same word: R1 + R1, written back to R1
    Am2901 g = group(0x123, 0, 0);
    g.commit(g.compute(I(RAMF, ADD, AB), 1, 1, 0, 0, Fill::ZERO));
    CHECK_EQ(g.reg(1), 0x246u);
}

int main() { return ooe::test::run_all(); }
