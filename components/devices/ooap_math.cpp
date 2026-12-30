// Derived from Microsoft GW-BASIC (1983): the MBF mode's arithmetic.
// Copyright (c) Microsoft Corporation. MIT licence, see licenses/gwbasic_LICENSE.

/**
 * @file ooap_math.cpp
 * @brief The OO-AP's scalar arithmetic, in integers (ooap_math.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The MBF mode's FADD, FSUB, FMUL and FDIV follow the single-precision routines of Microsoft's GW-BASIC (MATH1.ASM and
 * MATH2.ASM), by way of ooap's docs/ref.md and oodos's 6502 translation; the rest is the project's own.
 */

#include "ooap_math.h"

#include "timebase.h" // Wide, the 128-bit products' type

namespace ooe::emu::ooap
{
    namespace
    {
        using timebase::Wide;

        enum class Tie : uint8_t
        {
            Even,
            Away,
        };
        Tie conversion(Mode m) { return m.nearest ? Tie::Even : Tie::Away; }

        Value largest(bool neg, unsigned bits) { return Value{neg, 0xFF, ~uint32_t{0} << (32 - bits)}; }

        /// A magnitude on its way to a register: frac / 2^64 x 2^(exp - 128), and `more` if something below it
        /// isn't 0. `frac` needn't be normalized.
        struct Wideval
        {
            bool neg{false};
            int exp{0};
            uint64_t frac{0};
            bool more{false};
        };

        /// Normalized and rounded once, to `bits`: the mantissa left justified in 32, the exponent in `exp`
        /// whatever its range. @return 0 for a 0
        uint32_t round_once(Wideval &w, unsigned bits, Tie tie)
        {
            if (!w.frac)
                return 0;
            while (!(w.frac >> 63))
            {
                w.frac <<= 1;
                --w.exp;
            }
            const unsigned drop = 64 - bits;
            const uint64_t rest = w.frac & ((uint64_t{1} << drop) - 1), half = uint64_t{1} << (drop - 1);
            uint64_t kept = w.frac >> drop;
            const bool up = rest > half || (rest == half && (w.more || tie == Tie::Away || (kept & 1)));
            if (up && ++kept >> bits)
            {
                kept >>= 1;
                ++w.exp;
            }
            return static_cast<uint32_t>(kept << (32 - bits));
        }

        /// Rounded once into a register, saturated or flushed at MBF's range.
        Value settle(Wideval w, unsigned bits, Tie tie, uint8_t &err)
        {
            const uint32_t mant = round_once(w, bits, tie);
            if (!mant)
                return {};
            if (w.exp > 0xFF)
            {
                err |= OVF;
                return largest(w.neg, bits);
            }
            if (w.exp < 1)
            {
                err |= UNF;
                return {};
            }
            return Value{w.neg, static_cast<uint8_t>(w.exp), mant};
        }

        Wideval widen(Value v) { return Wideval{v.neg, v.exp, uint64_t{v.mant} << 32, false}; }

        /// The MBF mode's operations work on mantissas of the mode's width: a register wider than that (loaded
        /// without SINGLE) is rounded to it first.
        Value fit(Value v, Mode m, uint8_t &err) { return m.single ? settle(widen(v), 24, conversion(m), err) : v; }

        // ---- nearest-even: the true value -----------------------------------------------------------------

        Value add_exact(Value a, Value b, Mode m, uint8_t &err)
        {
            if (b.exp > a.exp)
            {
                const Value t = a;
                a = b;
                b = t;
            }
            // A bit of headroom for the carry: the mantissas at bits 62-31, 31 bits for what is shifted below.
            const unsigned apart = static_cast<unsigned>(a.exp - b.exp);
            const uint64_t big = uint64_t{a.mant} << 31, whole = uint64_t{b.mant} << 31;
            const uint64_t small = apart < 64 ? whole >> apart : 0;
            const bool more = apart < 64 ? (small << apart) != whole : true;
            Wideval w{a.neg, a.exp + 1, 0, more};
            if (a.neg == b.neg)
                w.frac = big + small;
            else if (small > big)
            {
                w.neg = b.neg; // the exponents agree then, so nothing was shifted out
                w.frac = small - big;
            }
            else
                w.frac = big - small - (more ? 1 : 0); // what lies between is above the bits taken
            return settle(w, m.bits(), Tie::Even, err);
        }

        // ---- MBF: GW-BASIC's arithmetic ---------------------------------------------------------------------
        //
        // A mantissa of `bits` with the extension byte below it, in the low bits + 8 of a word. What decides the
        // answers (ooap's docs/ref.md): which bits reach the byte, and how much of it the rounding looks at.

        constexpr unsigned EXT = 8;
        constexpr uint64_t STICKY = 0x20;

        uint64_t extended(Value v, unsigned bits) { return uint64_t{v.mant >> (32 - bits)} << EXT; }

        /// Rounded by the extension byte's bits in `looked_at`, a half to even, and put in a register of exponent
        /// `exp`; past the range, the largest, its sign `overflow_neg`.
        Value round_ext(bool neg, int exp, uint64_t x, unsigned bits, unsigned looked_at, bool overflow_neg,
                        uint8_t &err)
        {
            const unsigned ext = static_cast<unsigned>(x) & looked_at;
            uint64_t mant = x >> EXT;
            if (ext > 0x80 || (ext == 0x80 && (mant & 1)))
                ++mant;
            if (mant >> bits)
            {
                mant >>= 1;
                ++exp;
            }
            if (exp > 0xFF)
            {
                err |= OVF;
                return largest(overflow_neg, bits);
            }
            if (exp < 1)
            {
                err |= UNF;
                return {};
            }
            return Value{neg, static_cast<uint8_t>(exp), static_cast<uint32_t>(mant << (32 - bits))};
        }
        constexpr unsigned TOP3 = 0xE0; ///< the bits a sum's or a product's rounding looks at
        constexpr unsigned ALL8 = 0xFF; ///< and a quotient's

        Value add_mbf(Value a, Value b, Mode m, uint8_t &err)
        {
            const unsigned bits = m.bits();
            if (b.exp > a.exp)
            {
                const Value t = a;
                a = b;
                b = t;
            }
            unsigned apart = static_cast<unsigned>(a.exp - b.exp);
            if (apart > bits)
                return a; // too far apart: the larger as it is
            uint64_t small = extended(b, bits);
            for (; apart >= 8; apart -= 8) // whole bytes: what drops out, or lies below the sticky bit, sets it
            {
                const bool dropped = small & 0xFF;
                small >>= 8;
                if (dropped || (small & (STICKY - 1)))
                    small |= STICKY;
            }
            for (; apart; --apart) // then bits: the sticky bit, shifted down one, is set again
            {
                small >>= 1;
                if (small & (STICKY >> 1))
                    small |= STICKY;
            }
            const uint64_t big = extended(a, bits);
            int exp = a.exp;
            // A sum's overflow is +max whatever the sign.
            if (a.neg == b.neg)
            {
                uint64_t sum = big + small;
                if (sum >> (bits + EXT)) // a carry: the sticky bit moves below what the rounding looks at
                {
                    sum >>= 1;
                    ++exp;
                }
                return round_ext(a.neg, exp, sum, bits, TOP3, false, err);
            }
            const bool swapped = small > big;
            uint64_t diff = swapped ? small - big : big - small;
            if (!diff)
                return {};
            for (; !(diff >> (bits + EXT - 1)); --exp)
                diff <<= 1;
            if (exp < 1) // before the rounding, which could otherwise carry it back into range
            {
                err |= UNF;
                return {};
            }
            return round_ext(a.neg != swapped, exp, diff, bits, TOP3, false, err);
        }

        Value multiply_mbf(Value a, Value b, Mode m, uint8_t &err)
        {
            const unsigned bits = m.bits();
            const bool neg = a.neg != b.neg;
            int exp = a.exp + b.exp - 129; // the product's, if its fraction is under a half
            if (exp > 0xFF)
            {
                err |= OVF;
                return largest(neg, bits);
            }
            if (exp < 0)
            {
                err |= UNF;
                return {};
            }
            // The product's top bits + 8; what is below them is lost.
            uint64_t x = (extended(a, bits) >> EXT) * (extended(b, bits) >> EXT) >> (bits - EXT);
            if (x >> (bits + EXT - 1))
                ++exp;
            else
                x <<= 1;
            return round_ext(neg, exp, x, bits, TOP3, neg, err);
        }

        Value divide_mbf(Value a, Value b, Mode m, uint8_t &err)
        {
            const unsigned bits = m.bits();
            const bool neg = a.neg != b.neg;
            int exp = a.exp - b.exp + 128; // the quotient's, if it is under 1
            if (exp > 0xFF)
            {
                err |= OVF;
                return largest(neg, bits);
            }
            if (exp < 0)
            {
                err |= UNF;
                return {};
            }
            // bits + 8 of the quotient, the remainder a sticky bit at its end.
            const Wide n = Wide(a.mant >> (32 - bits)) << (bits + EXT - 1);
            const uint64_t d = b.mant >> (32 - bits);
            uint64_t x = static_cast<uint64_t>(n / d);
            if (n % d)
                x |= 1;
            if (x >> (bits + EXT - 1))
            {
                if (++exp > 0xFF) // signed here, where the rounding's overflow isn't
                {
                    err |= OVF;
                    return largest(neg, bits);
                }
            }
            else
            {
                x <<= 1;
                if (!exp)
                {
                    err |= UNF;
                    return {};
                }
            }
            return round_ext(neg, exp, x, bits, ALL8, false, err);
        }

        unsigned size_of(uint8_t format)
        {
            switch (format)
            {
            case INT8:
                return 1;
            case INT16:
                return 2;
            case MBF40:
                return 5;
            case MBF64:
                return 8;
            default:
                return 4;
            }
        }

        uint64_t little_endian(const Bytes &b, unsigned n)
        {
            uint64_t v = 0;
            while (n--)
                v = v << 8 | b[n];
            return v;
        }
    } // namespace

    // ---- loads and stores ----------------------------------------------------------------------------------

    Value load(const Bytes &b, uint8_t format, Mode m, uint8_t &err)
    {
        if (format >= FORMATS)
        {
            err |= BADOP;
            return {};
        }
        const unsigned n = size_of(format), bits = m.bits();
        const uint64_t raw = little_endian(b, n);
        Wideval w;
        switch (format)
        {
        case MBF40:
            w.exp = b[0];
            w.neg = b[1] & 0x80;
            w.frac = uint64_t{b[1] | 0x80u} << 56 | uint64_t{b[2]} << 48 | uint64_t{b[3]} << 40 | uint64_t{b[4]} << 32;
            break;
        case MBF32:
        case MBF64:
            w.exp = b[n - 1];
            w.neg = b[n - 2] & 0x80;
            // The exponent off the top, and the implied bit in the sign's place.
            w.frac = (raw << (72 - 8 * n)) | uint64_t{1} << 63;
            break;
        case IEEE32:
        {
            const unsigned e = static_cast<unsigned>(raw >> 23) & 0xFF;
            w.neg = raw >> 31 & 1;
            if (e == 0)
                return {}; // 0, -0 or a denormal
            if (e == 0xFF)
            {
                err |= OPERR;
                return raw & 0x7FFFFF ? Value{} : largest(w.neg, bits);
            }
            w.exp = static_cast<int>(e) + 2; // 1.f x 2^(e - 127), as a fraction under 1
            w.frac = raw << 40 | uint64_t{1} << 63;
            break;
        }
        default: // the integers: their sign extended, then their magnitude
        {
            uint64_t v = raw;
            w.neg = v >> (8 * n - 1) & 1;
            if (w.neg)
                v = (uint64_t{1} << (8 * n)) - v;
            w.frac = v;
            w.exp = 128 + 64 - (format == FIXED ? 16 : 0);
            break;
        }
        }
        if (w.exp == 0)
            return {}; // MBF's 0, whatever its mantissa
        if (format == MBF64 && (w.frac & (~uint64_t{0} >> bits)))
            err |= INEXACT;
        return settle(w, bits, conversion(m), err);
    }

    void store(Value v, uint8_t format, Mode m, Bytes &b, uint8_t &err)
    {
        if (format >= FORMATS)
        {
            err |= BADOP;
            return;
        }
        const unsigned n = size_of(format);
        uint64_t raw = 0; // little-endian, but MBF40's
        if (format == MBF32)
            v = settle(widen(v), 24, conversion(m), err);
        if (!v.zero())
            switch (format)
            {
            case MBF40:
                b = {v.exp, static_cast<uint8_t>((v.mant >> 24 & 0x7F) | (v.neg ? 0x80 : 0)),
                     static_cast<uint8_t>(v.mant >> 16), static_cast<uint8_t>(v.mant >> 8),
                     static_cast<uint8_t>(v.mant), b[5], b[6], b[7]};
                return;
            case MBF32:
            case MBF64:
                raw = uint64_t{v.exp} << 56 | uint64_t{v.neg} << 55 | uint64_t{v.mant & 0x7FFFFFFF} << 24;
                raw >>= 64 - 8 * n;
                break;
            case IEEE32:
            {
                Wideval w = widen(v);
                const uint32_t mant = round_once(w, 24, conversion(m)); // 2^127, MBF's limit, is in IEEE's range
                const int e = w.exp - 2;
                if (e < 1)
                {
                    err |= UNF;
                    break;
                }
                raw = uint64_t{v.neg} << 31 | static_cast<uint64_t>(e) << 23 | (mant >> 8 & 0x7FFFFF);
                break;
            }
            default: // the integers, toward 0
            {
                const int whole = v.exp - 128 + (format == FIXED ? 16 : 0); // bits left of the point
                const uint64_t limit = (uint64_t{1} << (8 * n - 1)) - (v.neg ? 0 : 1);
                uint64_t mag = whole <= 0 ? 0 : whole > 32 ? UINT64_MAX : v.mant >> (32 - whole);
                if (mag > limit)
                {
                    err |= OPERR;
                    mag = limit;
                }
                raw = v.neg ? uint64_t{0} - mag : mag;
                break;
            }
            }
        for (unsigned i = 0; i < n; ++i)
            b[i] = static_cast<uint8_t>(raw >> (8 * i));
    }

    // ---- the operations ------------------------------------------------------------------------------------

    Value move(Value v, Mode m, uint8_t &err) { return fit(v, m, err); }

    Value add(Value a, Value b, Mode m, uint8_t &err)
    {
        if (a.zero() || b.zero())
            return fit(a.zero() ? b : a, m, err);
        if (m.nearest)
            return add_exact(a, b, m, err);
        a = fit(a, m, err);
        b = fit(b, m, err);
        return add_mbf(a, b, m, err);
    }

    Value subtract(Value a, Value b, Mode m, uint8_t &err)
    {
        b.neg = !b.neg && !b.zero();
        return add(a, b, m, err);
    }

    Value multiply(Value a, Value b, Mode m, uint8_t &err)
    {
        if (a.zero() || b.zero())
            return {};
        if (!m.nearest)
        {
            a = fit(a, m, err);
            b = fit(b, m, err);
            return multiply_mbf(a, b, m, err);
        }
        return settle(Wideval{a.neg != b.neg, a.exp + b.exp - 128, uint64_t{a.mant} * b.mant, false}, m.bits(),
                      Tie::Even, err);
    }

    Value divide(Value a, Value b, Mode m, uint8_t &err)
    {
        if (b.zero())
        {
            err |= DZ;
            return largest(a.neg, m.bits());
        }
        if (a.zero())
            return {};
        if (!m.nearest)
        {
            a = fit(a, m, err);
            b = fit(b, m, err);
            return divide_mbf(a, b, m, err);
        }
        const Wide n = Wide(a.mant) << 63;
        // a / b < 2, so the quotient has 63 bits below the point and one above.
        const Wide q = n / b.mant;
        const Wideval w{a.neg != b.neg, a.exp - b.exp + 129, static_cast<uint64_t>(q), n % b.mant != 0};
        return settle(w, m.bits(), Tie::Even, err);
    }

    Value square_root(Value v, Mode m, uint8_t &err)
    {
        if (v.zero())
            return {};
        if (v.neg)
        {
            err |= OPERR;
            return {};
        }
        // The fraction over 2^128 with an even power of 2, so its root is a fraction over 2^64.
        int power = v.exp - 128;
        Wide n = Wide(v.mant) << 96;
        if (power & 1)
        {
            n >>= 1;
            ++power;
        }
        uint64_t root = 0;
        for (uint64_t bit = uint64_t{1} << 63; bit; bit >>= 1)
            if (Wide(root | bit) * (root | bit) <= n)
                root |= bit;
        return settle(Wideval{false, 128 + power / 2, root, Wide(root) * root != n}, m.bits(), Tie::Even, err);
    }

    Value integer(Value v, bool down, Mode m, uint8_t &err)
    {
        const int whole = v.exp - 128; // bits left of the point
        if (!v.zero() && whole < 32)
        {
            const uint64_t mag = whole <= 0 ? 0 : v.mant >> (32 - whole);
            const bool fraction = whole <= 0 || (v.mant & (~uint32_t{0} >> whole));
            const uint64_t up = down && v.neg && fraction ? 1 : 0;
            return settle(Wideval{v.neg, 128 + 64, mag + up, false}, m.bits(), conversion(m), err);
        }
        return fit(v, m, err);
    }

    int compare(Value a, Value b)
    {
        const auto rank = [](const Value &v) {
            const int64_t r = v.zero() ? 0 : int64_t{v.exp} << 32 | v.mant;
            return v.neg ? -r : r;
        };
        const int64_t x = rank(a), y = rank(b);
        return x < y ? -1 : x > y ? 1 : 0;
    }

    // ---- fixed point ---------------------------------------------------------------------------------------

    namespace
    {
        int32_t signed32(uint32_t v) { return static_cast<int32_t>(v); }
        uint32_t abs32(uint32_t v) { return v >> 31 ? 0u - v : v; } ///< INT32_MIN stays itself, as a pattern
    } // namespace

    uint32_t fixed_mul(uint32_t a, uint32_t b)
    {
        return static_cast<uint32_t>((int64_t{signed32(a)} * signed32(b)) >> 16);
    }

    uint32_t fixed_div(uint32_t a, uint32_t b, uint8_t &err)
    {
        // id's FixedDiv (its 32-bit abs() and its arithmetic shift, so INT32_MIN's "magnitude" is negative), with the
        // card's answers where id's code has none (host 0.4, ooap issue 46's D1): by 0, the clamp by a's sign with DZ;
        // INT32_MIN by a b of magnitude under 1.0, saturated toward the true quotient's sign with OPERR.
        const int32_t sa = signed32(a), sb = signed32(b);
        if (!sb)
        {
            err |= DZ;
            return sa < 0 ? 0x80000000u : 0x7FFFFFFFu;
        }
        if (a == 0x80000000u && sb >= -65536 && sb < 65536)
        {
            err |= OPERR;
            return sb > 0 ? 0x80000000u : 0x7FFFFFFFu;
        }
        if ((signed32(abs32(a)) >> 14) >= signed32(abs32(b)))
            return (a ^ b) >> 31 ? 0x80000000u : 0x7FFFFFFFu;
        return static_cast<uint32_t>(int64_t{sa} * 65536 / sb);
    }

    uint32_t fixed_recip(uint32_t x) { return x ? 0xFFFFFFFFu / x : 0xFFFFFFFFu; }

    Value from_integer(int64_t n, unsigned frac_bits, Mode m, uint8_t &err)
    {
        const bool neg = n < 0;
        const uint64_t mag = neg ? uint64_t{0} - static_cast<uint64_t>(n) : static_cast<uint64_t>(n);
        // mag / 2^frac_bits = mag / 2^64 x 2^(64 - frac_bits)
        return settle(Wideval{neg, 128 + 64 - static_cast<int>(frac_bits), mag, false}, m.bits(), conversion(m), err);
    }

    int64_t to_integer(Value v, unsigned frac_bits, int64_t lo, int64_t hi, uint8_t &err)
    {
        if (v.zero())
            return 0;
        // |v| x 2^frac_bits = mant x 2^(exp - 160 + frac_bits), truncated toward 0
        const int shift = int{v.exp} - 160 + static_cast<int>(frac_bits);
        uint64_t mag = 0;
        bool huge = false;
        if (shift >= 31)
            huge = true; // 2^62 or more: past every format's range
        else if (shift >= 0)
            mag = uint64_t{v.mant} << shift;
        else if (shift > -32)
            mag = uint64_t{v.mant} >> -shift;
        const int64_t n = huge ? (v.neg ? INT64_MIN : INT64_MAX) : v.neg ? -static_cast<int64_t>(mag) : static_cast<int64_t>(mag);
        if (n < lo || n > hi)
        {
            err |= OPERR;
            return n < lo ? lo : hi;
        }
        return n;
    }
} // namespace ooe::emu::ooap
