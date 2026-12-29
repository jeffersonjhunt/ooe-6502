/**
 * @file test_ooap_2910.cpp
 * @brief The OO-AP engine's Am2910 sequencer and its bank stack (ooap_engine.h): every instruction, by hand.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Written from ooap's docs/spec.md, section 8 ("SEQ"), and docs/microword.md ("SEQ and the mapping RAM"), and
 * worked by hand, never from a datasheet's tables or from ooap's usim.py: for each of the sixteen instructions, which
 * source it takes on pass and on fail, and what it does to the stack and the register/counter; the stack's full and
 * empty behaviour; and the bank kept beside each address, so a call from bank 1 into bank 0 returns to bank 1. The
 * failure each guards: a branch, a call, a return or a loop count wrong, which sends the microcode to the wrong word
 * (ooe-6502 issue 136).
 */

#include "harness.h"
#include "ooap_engine.h"

using ooe::emu::ooap::Am2910;

namespace
{
    enum Seq : unsigned { JZ, CJS, JMAP, CJP, PUSH, JSRP, CJV, JRP, RFCT, RPCT, CRTN, CJPP, LDCT, LOOP, CONT, TWB };

    // the inputs every case uses: D (NEXT and the word's BANK), the next address, the mapping RAM's two
    constexpr uint16_t D = 0x0123, UPC = 0x0011, MAPPED = 0x1050, VECTOR = 0x0060;

    uint16_t go(Am2910 &s, Seq seq, bool cc, uint16_t d = D, uint16_t upc = UPC)
    {
        return s.next(seq, cc, d, upc, MAPPED, VECTOR);
    }

    /// A sequencer whose stack holds `n` entries, $0200, $0201, ..., and whose counter is `r`.
    Am2910 with(unsigned n, uint16_t r = 0)
    {
        Am2910 s;
        for (unsigned i = 0; i < n; ++i)
            go(s, CJS, true, D, static_cast<uint16_t>(0x0200 + i));
        if (r)
            go(s, LDCT, true, r);
        return s;
    }
} // namespace

TEST(the_jumps_take_d_or_the_next_address)
{
    Am2910 s;
    CHECK_EQ(go(s, CJP, true), D);
    CHECK_EQ(go(s, CJP, false), UPC);
    CHECK_EQ(go(s, CONT, true), UPC);
    CHECK_EQ(go(s, CONT, false), UPC);
    CHECK_EQ(go(s, JMAP, false), MAPPED); // the mapping RAM's entry, whatever the condition
    CHECK_EQ(go(s, CJV, true), VECTOR);
    CHECK_EQ(go(s, CJV, false), UPC);
    CHECK_EQ(s.depth(), 0u);
}

TEST(jz_goes_to_0_and_empties_the_stack)
{
    Am2910 s = with(3, 7);
    CHECK_EQ(go(s, JZ, false, D, 0x1011), 0u); // bank 0's $0000 from anywhere
    CHECK_EQ(s.depth(), 0u);
}

TEST(a_call_pushes_the_next_address_and_crtn_returns_to_it)
{
    Am2910 s;
    CHECK_EQ(go(s, CJS, false), UPC); // not taken: nothing pushed
    CHECK_EQ(s.depth(), 0u);
    CHECK_EQ(go(s, CJS, true), D);
    CHECK_EQ(s.depth(), 1u);
    CHECK_EQ(s.top(), UPC);
    CHECK_EQ(go(s, CRTN, false, D, 0x0124), 0x0124u); // not taken: on, and the stack kept
    CHECK_EQ(s.depth(), 1u);
    CHECK_EQ(go(s, CRTN, true, D, 0x0124), UPC);
    CHECK_EQ(s.depth(), 0u);
}

TEST(push_and_jsrp_push_whatever_the_condition)
{
    Am2910 s;
    CHECK_EQ(go(s, PUSH, false), UPC); // pushed; the counter not loaded
    CHECK_EQ(s.depth(), 1u);
    CHECK_EQ(s.counter(), 0u);
    CHECK_EQ(go(s, PUSH, true), UPC); // pushed, and the counter loaded from D
    CHECK_EQ(s.depth(), 2u);
    CHECK_EQ(s.counter(), D);

    Am2910 t = with(0, 0x0345);
    CHECK_EQ(go(t, JSRP, true), D); // a call to D
    CHECK_EQ(t.depth(), 1u);
    CHECK_EQ(go(t, JSRP, false), 0x0345u); // a call to the register
    CHECK_EQ(t.depth(), 2u);
    CHECK_EQ(t.top(), UPC);
}

TEST(jrp_takes_d_or_the_register)
{
    Am2910 s = with(0, 0x0345);
    CHECK_EQ(go(s, JRP, true), D);
    CHECK_EQ(go(s, JRP, false), 0x0345u);
    CHECK_EQ(s.depth(), 0u);
}

TEST(cjpp_pops_only_when_taken)
{
    Am2910 s = with(2);
    CHECK_EQ(go(s, CJPP, false), UPC);
    CHECK_EQ(s.depth(), 2u);
    CHECK_EQ(go(s, CJPP, true), D);
    CHECK_EQ(s.depth(), 1u);
    CHECK_EQ(s.top(), 0x0200u);
}

TEST(rpct_counts_down_to_d_then_falls_through)
{
    // LDCT 3, then RPCT: D while the counter isn't 0, counting it down; four passes in all with the last's fall
    Am2910 s;
    CHECK_EQ(go(s, LDCT, false, 3), UPC); // loaded whatever the condition
    CHECK_EQ(s.counter(), 3u);
    for (unsigned left : {2u, 1u, 0u})
    {
        CHECK_EQ(go(s, RPCT, false), D);
        CHECK_EQ(s.counter(), left);
    }
    CHECK_EQ(go(s, RPCT, false), UPC);
    CHECK_EQ(s.counter(), 0u);
}

TEST(rfct_repeats_the_stacked_loop_then_pops)
{
    // PUSH with the count: the loop's start on the stack; RFCT goes back to it until the counter is 0, then pops
    Am2910 s;
    go(s, PUSH, true, 2, 0x0040);
    CHECK_EQ(s.top(), 0x0040u);
    CHECK_EQ(go(s, RFCT, false, D, 0x0045), 0x0040u);
    CHECK_EQ(s.counter(), 1u);
    CHECK_EQ(go(s, RFCT, false, D, 0x0045), 0x0040u);
    CHECK_EQ(s.counter(), 0u);
    CHECK_EQ(s.depth(), 1u); // still there while it loops
    CHECK_EQ(go(s, RFCT, false, D, 0x0045), 0x0045u);
    CHECK_EQ(s.depth(), 0u);
}

TEST(loop_goes_back_to_the_top_until_its_condition)
{
    Am2910 s = with(1); // the top: $0200
    CHECK_EQ(go(s, LOOP, false), 0x0200u);
    CHECK_EQ(s.depth(), 1u);
    CHECK_EQ(go(s, LOOP, true), UPC); // the condition ends it, and pops
    CHECK_EQ(s.depth(), 0u);
}

TEST(twb_branches_three_ways)
{
    // the counter not 0: fail goes to the stack's top and counts; pass goes on, pops and counts
    Am2910 s = with(1, 5);
    CHECK_EQ(go(s, TWB, false), 0x0200u);
    CHECK_EQ(s.counter(), 4u);
    CHECK_EQ(s.depth(), 1u);
    CHECK_EQ(go(s, TWB, true), UPC);
    CHECK_EQ(s.counter(), 3u);
    CHECK_EQ(s.depth(), 0u);
    // the counter 0: fail goes to D and pops; pass goes on and pops
    Am2910 t = with(2);
    CHECK_EQ(go(t, TWB, false), D);
    CHECK_EQ(t.depth(), 1u);
    CHECK_EQ(go(t, TWB, true), UPC);
    CHECK_EQ(t.depth(), 0u);
    CHECK_EQ(t.counter(), 0u);
}

TEST(a_full_stack_writes_over_its_top)
{
    Am2910 s = with(5);
    CHECK_EQ(s.depth(), Am2910::DEPTH);
    go(s, CJS, true, D, 0x0777); // a sixth push: the top is written over, and the depth stays
    CHECK_EQ(s.depth(), 5u);
    CHECK_EQ(s.top(), 0x0777u);
    CHECK_EQ(s.entry(3), 0x0203u);
    CHECK_EQ(go(s, CRTN, true), 0x0777u);
    CHECK_EQ(go(s, CRTN, true), 0x0203u); // the fifth push's own entry is gone
}

TEST(an_empty_stack_reads_0_and_a_pop_does_nothing)
{
    Am2910 s;
    CHECK_EQ(s.top(), 0u);
    CHECK_EQ(go(s, CRTN, true), 0u); // returns to bank 0's $0000
    CHECK_EQ(s.depth(), 0u);
    CHECK_EQ(go(s, LOOP, false), 0u);
    go(s, CJS, true);
    CHECK_EQ(s.depth(), 1u); // the first push still lands at the bottom
    CHECK_EQ(s.top(), UPC);
}

TEST(the_stack_keeps_each_entrys_bank)
{
    // an overlay's word at bank 1's $011 calls bank 0's $0080: the return comes back to bank 1
    Am2910 s;
    CHECK_EQ(go(s, CJS, true, 0x0080, 0x1012), 0x0080u);
    CHECK_EQ(go(s, CJS, true, 0x0100, 0x0081), 0x0100u); // and bank 0 calls deeper
    CHECK_EQ(go(s, CRTN, true, D, 0x0101), 0x0081u);
    CHECK_EQ(go(s, CRTN, true, D, 0x0082), 0x1012u);
}

TEST(the_counter_is_12_bits_with_its_bank)
{
    Am2910 s;
    go(s, LDCT, true, 0x1FFF); // bank 1's $FFF
    CHECK_EQ(s.counter(), 0x1FFFu);
    CHECK_EQ(go(s, JRP, false), 0x1FFFu); // a jump to the register keeps its bank
    go(s, RPCT, false);
    CHECK_EQ(s.counter(), 0x1FFEu); // counting down leaves the bank
    go(s, LDCT, true, 0x0001);
    go(s, RPCT, false);
    CHECK_EQ(s.counter(), 0u);
    CHECK_EQ(go(s, RPCT, false), UPC); // at 0 it doesn't count below
    CHECK_EQ(s.counter(), 0u);
}

TEST(reset_empties_the_stack_and_the_counter)
{
    Am2910 s = with(4, 9);
    s.reset();
    CHECK_EQ(s.depth(), 0u);
    CHECK_EQ(s.counter(), 0u);
}

int main() { return ooe::test::run_all(); }
