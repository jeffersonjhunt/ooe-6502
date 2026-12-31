#pragma once

/**
 * @file ooap_lanes.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-AP's integer rules and its lane unit: a 64-bit slot of 8, 16 or 32-bit lanes in one step.
 * @version 0.1.0
 * @date 2026-12-30
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's contracts/host.md (host 0.4, "Integer arithmetic") gives the rules a job follows on INT8, INT16, INT32 and
 * FIXED, and docs/spec.md (section 7, "The lane unit") the unit that runs the operations marked L on a slot at a
 * time: every direct-mode instruction (DOP), and a ring job's L operations on the card. ooap's ref.lanes is the
 * reference; its results are, lane by lane, what the same operation gives element by element (ref.jobs), lane 0
 * the slot's low bytes. Here each lane is computed by the integer rules (`ints`), and the slot put together from
 * them; test_ooap_lanes holds it to vectors ref.lanes wrote (test/host/ooap_lanes, tools/ooap_lanes.py).
 *
 * The integers are exact: a product of two 32-bit lanes and a sum of 65,535 of them (the accumulator's 16 guard
 * bits) fit 128 bits.
 */

#include <cstdint>
#include <vector>

namespace ooe::emu::ooap
{
    __extension__ typedef __int128 Int128; ///< exact sums and products (__extension__: -Wpedantic)

    /// The integer rules (contracts/host.md, "Integer arithmetic"; ooap's ref.jobs, "The integer rules").
    namespace ints
    {
        /// A format's bytes: INT8 1, INT16 2, INT32 and FIXED 4.
        unsigned bytes_of(uint8_t fmt);
        /// The format's range: two's complement, or unsigned with UNSIGNED (INT8, INT16, INT32; FIXED is signed).
        void range(uint8_t fmt, bool uns, int64_t &lo, int64_t &hi);
        /// `n` held to the format: wrapped (its low bits), or with `sat` clamped, OVF ORed into `flags`.
        int64_t fit(Int128 n, uint8_t fmt, bool uns, bool sat, uint8_t &flags);
        /// A product's scaling: FIXED's FixedMul shift of 16, else PARAM's low 5 bits right, rounded half up first
        /// with PARAM's bit 5.
        Int128 scale(Int128 p, uint8_t fmt, uint16_t param);
        /// VMUL's element: the product scaled, then held to the format once.
        int64_t mul(int64_t a, int64_t b, uint8_t fmt, bool uns, bool sat, uint16_t param, uint8_t &flags);
        /// VDIV's element: toward 0; by 0 the largest or smallest by a's sign (0 for 0) with DZ; FIXED's FixedDiv.
        int64_t div(int64_t a, int64_t b, uint8_t fmt, bool uns, bool sat, uint8_t &flags);
        /// An element's bytes (little-endian) as its integer: signed, or unsigned with `uns` on INT8-INT32.
        int64_t from_bytes(const uint8_t *p, uint8_t fmt, bool uns);
        /// `n`'s low bytes into the element.
        void to_bytes(int64_t n, uint8_t fmt, uint8_t *p);
        /// One step of Marsaglia's 32-bit xorshift (13, 17, 5): 0 stays 0.
        uint32_t xorshift32(uint32_t s);
    } // namespace ints

    /// The lane unit (ooap's ref.lanes).
    namespace lanes
    {
        /// What a slot through the unit gives: the result slot, the exceptions ORed (OVF), each lane's own (bit i
        /// lane i), and the first lane with one, -1 with none. VRAND gives its state in `state`.
        struct Result
        {
            uint64_t slot{0};
            uint8_t flags{0};
            uint8_t flagged{0};
            int first{-1};
            uint32_t state{0};
        };
        /// One slot of `op` (a job operation, ref.jobs' numbers) on `width`-bit lanes (8, 16 or 32): `a` and `b`
        /// the source slots; `flags` JOB's FLAGS (SAT, UNSIGNED, ACC); `param` PARAM; `regs` the integers R[s] on
        /// (as a job reads them); `fixed` 32-bit FIXED lanes; `index` the slot's first element (VRAMP's i).
        /// @return false if the unit has no such operation (a reduction is reduce()'s)
        bool run(uint8_t op, unsigned width, uint64_t a, uint64_t b, uint8_t flags, uint16_t param,
                 const std::vector<int64_t> &regs, bool fixed, uint32_t index, Result &out);

        /// A reduction (VSUM, VDOT, VMAX, VMIN) over slots: each lane's own sum or best, then across the lanes; the
        /// sums exact, VDOT's shifted, then held to the format once; the best the first element on a tie.
        struct Reduced
        {
            int64_t value{0};
            int64_t element{-1}; ///< VMAX's and VMIN's, -1 for a sum
            uint8_t flags{0};
        };
        bool reduce(uint8_t op, unsigned width, const std::vector<uint64_t> &slots, uint8_t flags, uint16_t param,
                    bool fixed, const std::vector<uint64_t> &b_slots, Reduced &out);
    } // namespace lanes
} // namespace ooe::emu::ooap
