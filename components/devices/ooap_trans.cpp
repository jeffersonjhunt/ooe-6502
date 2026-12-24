/**
 * @file ooap_trans.cpp
 * @brief The OO-AP's transcendentals, in integers: the card's own algorithms, bit for bit (ooap_math.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's `ref.card` (ref/card.py, ooap-0.3; its docs/ref.md, "ref.card", the owner's decisions of 2026-12-18) says
 * what every build of the card gives, and its vectors' `card` set holds a build to it bit for bit: CORDIC on the
 * constant ROM's tables, at 61 fraction bits in a 64-bit word.
 *
 * - FSIN, FCOS, FTAN: x reduced by the ROM's pi/2 (96 fraction bits) to r, |r| <= pi/4, exactly; 34 steps of
 *   circular CORDIC in rotation, then one multiply by the angle left. Below 2^-16, sin r is r.
 * - FATAN, FATAN2: the point turned to x > 0, 34 steps of circular CORDIC in vectoring, the angle left added as y/x;
 *   where one coordinate is below 2^-16 of the other, y/x, or pi/2 less x/y. FATAN2's magnitude is the correctly
 *   rounded square root.
 * - FEXP: x = n ln 2 + r exactly; hyperbolic CORDIC in rotation (shifts 1-34, 4 and 13 twice), times 2^n.
 * - FLN: x = m 2^e, m in [sqrt(2)/2, sqrt(2)]; ln m by hyperbolic CORDIC in vectoring (below 2^-16 of 1,
 *   2(m - 1)/(m + 1)); then e ln 2.
 *
 * Each result is rounded once, a half to even, at the register's width, and held to the range. The constants are the
 * ROM's (ooap's tools/crom.py), as its image holds them.
 */

#include "ooap_math.h"

#include "ooap_big.h"

#include <array>

namespace ooe::emu::ooap
{
    namespace
    {
        __extension__ typedef __int128 Int128; // the CORDIC's products (__extension__: -Wpedantic)

        constexpr unsigned F = 61;          ///< the CORDIC's fraction bits
        constexpr unsigned PI_BITS = 96;    ///< pi/2's and ln 2's fraction bits
        constexpr unsigned CIRC_STEPS = 34; ///< circular steps, i = 0-33

        // The constant ROM's values (ooap's tools/crom.py at ooap-0.3, read from its image): atan(2^-i), i = 0-33,
        // and the gain's inverse, at 2^-61; atanh(2^-i), i = 1-34, and the gain's inverse over the steps with 4
        // and 13 taken twice; pi/2 and ln 2 at 2^-96, as two 64-bit halves.
        constexpr std::array<int64_t, 34> ATAN = {
            0x1921FB54442D1847, 0x0ED63382B0DDA7B4, 0x07D6DD7E4B203759, 0x03FAB7535585EDB9, 0x01FF55BB72CFDE9C,
            0x00FFEAADDD4BB125, 0x007FFD556EEDCA6B, 0x003FFFAAAB77752E, 0x001FFFF5555BBBB7, 0x000FFFFEAAAADDDE,
            0x0007FFFFD55556EF, 0x0003FFFFFAAAAAB7, 0x0001FFFFFF555556, 0x0000FFFFFFEAAAAB, 0x00007FFFFFFD5555,
            0x00003FFFFFFFAAAB, 0x00001FFFFFFFF555, 0x00000FFFFFFFFEAB, 0x000007FFFFFFFFD5, 0x000003FFFFFFFFFB,
            0x000001FFFFFFFFFF, 0x0000010000000000, 0x0000008000000000, 0x0000004000000000, 0x0000002000000000,
            0x0000001000000000, 0x0000000800000000, 0x0000000400000000, 0x0000000200000000, 0x0000000100000000,
            0x0000000080000000, 0x0000000040000000, 0x0000000020000000, 0x0000000010000000};
        constexpr int64_t KINV = 0x136E9DB5086BCB4D;
        constexpr std::array<int64_t, 34> ATANH = {
            0x1193EA7AAD030A97, 0x082C577D408A28D4, 0x0405624727ABBDDA, 0x0200AB115A6EB59C, 0x01001558891AEE25,
            0x008002AAC44568E5, 0x004000555622246B, 0x0020000AAAB11116, 0x0010000155558889, 0x000800002AAAAC44,
            0x0004000005555562, 0x0002000000AAAAAB, 0x0001000000155555, 0x000080000002AAAB, 0x0000400000005555,
            0x0000200000000AAB, 0x0000100000000155, 0x000008000000002B, 0x0000040000000005, 0x0000020000000001,
            0x0000010000000000, 0x0000008000000000, 0x0000004000000000, 0x0000002000000000, 0x0000001000000000,
            0x0000000800000000, 0x0000000400000000, 0x0000000200000000, 0x0000000100000000, 0x0000000080000000,
            0x0000000040000000, 0x0000000020000000, 0x0000000010000000, 0x0000000008000000};
        constexpr int64_t KHINV = 0x26A3D0E401DD8465;
        constexpr uint64_t PIO2_HI = 0x00000001921FB544, PIO2_LO = 0x42D18469898CC517;
        constexpr uint64_t LN2_HI = 0x00000000B17217F7, LN2_LO = 0xD1CF79ABC9E3B398;
        /// The hyperbolic steps' shifts: 1-34, with 4 and 13 taken twice.
        constexpr std::array<uint8_t, 36> HYP = {1,  2,  3,  4,  4,  5,  6,  7,  8,  9,  10, 11,
                                                 12, 13, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
                                                 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34};

        Big wide(uint64_t hi, uint64_t lo) { return (Big::from_u64(hi) << 64) + Big::from_u64(lo); }
        const Big &pio2()
        {
            static const Big v = wide(PIO2_HI, PIO2_LO);
            return v;
        }
        const Big &ln2()
        {
            static const Big v = wide(LN2_HI, LN2_LO);
            return v;
        }

        /// v / 2^n to the nearest, a half up: the datapath's rounding shift.
        Big shift_round(const Big &v, unsigned n) { return (v + Big::pow2(n - 1)) >> n; }
        /// pi/2 at 2^-61
        int64_t pio2_f() { return shift_round(pio2(), PI_BITS - F).to_i64(); }

        /// A Q at 2^-61, to the nearest, a half up.
        int64_t fixed(const Q &v) { return floordiv((v.n << (F + 1)) + v.d, v.d << 1).to_i64(); }
        /// floor(n / d), d > 0, as Python's // on 128 bits.
        Int128 floor_div(Int128 n, Int128 d)
        {
            const Int128 q = n / d;
            return (n % d != 0 && n < 0) ? q - 1 : q;
        }
        int64_t mul_shift(int64_t a, int64_t b) { return static_cast<int64_t>((Int128{a} * b) >> F); }
        /// py / px at 2^-61, floored. py times 2^F, not py << F: py may be negative, and a left shift of a
        /// negative value is undefined before C++20 (the product is the same bits, and fits: 64 + 61 < 127).
        int64_t over(int64_t py, int64_t px)
        {
            return static_cast<int64_t>(floor_div(Int128{py} * (Int128{1} << F), px));
        }

        const Q &small()
        {
            static const Q v = Q::dyadic(Big(1), -16);
            return v;
        }
        Q at_one(int64_t v) { return Q(Big(v), Big::pow2(F)); }

        /// Circular CORDIC in rotation from (1/K, 0) by angle z: (cos z, sin z) at 2^-61.
        void rotate(int64_t z, int64_t &c, int64_t &s)
        {
            int64_t cx = KINV, cy = 0;
            for (unsigned i = 0; i < CIRC_STEPS; ++i)
            {
                const int64_t dx = cy >> i, dy = cx >> i;
                if (z >= 0)
                {
                    cx -= dx;
                    cy += dy;
                    z -= ATAN[i];
                }
                else
                {
                    cx += dx;
                    cy -= dy;
                    z += ATAN[i];
                }
            }
            c = cx - mul_shift(cy, z);
            s = cy + mul_shift(cx, z);
        }

        /// Circular CORDIC in vectoring from (px, py), px > 0: atan(py/px) at 2^-61.
        int64_t vector(int64_t px, int64_t py)
        {
            int64_t z = 0;
            for (unsigned i = 0; i < CIRC_STEPS; ++i)
            {
                const int64_t dx = py >> i, dy = px >> i;
                if (py >= 0)
                {
                    px += dx;
                    py -= dy;
                    z += ATAN[i];
                }
                else
                {
                    px -= dx;
                    py += dy;
                    z -= ATAN[i];
                }
            }
            return z + over(py, px);
        }

        /// b = k pi/2 + r with the ROM's pi/2, exactly: k mod 4 into `q`, and r.
        Q reduce(const Q &b, unsigned &q)
        {
            const Big &c = pio2();
            // k = floor(b 2^96 / c + 1/2)
            const Big k = floordiv((b.n << (PI_BITS + 1)) + c * b.d, (c * b.d) << 1);
            Big kq, km;
            divmod(k, Big(4), kq, km);
            q = static_cast<unsigned>(km.low64());
            return b - Q(k * c, Big::pow2(PI_BITS));
        }

        /// atan2(y, x), (x, y) not (0, 0).
        Q angle(Q y, Q xv)
        {
            int base = 0;
            if (xv.sign() < 0)
            {
                xv = -xv;
                y = -y;
                base = y.sign() <= 0 ? 1 : -1; // the original y >= 0: +pi
            }
            const int64_t p2 = pio2_f(), pi = 2 * p2;
            if (xv.zero())
                return at_one(y.sign() > 0 ? p2 : -p2);
            if (y.abs() < xv * small())
            {
                if (base == 0)
                    return y / xv;
                return at_one(base * pi + fixed(y / xv));
            }
            if (xv < y.abs() * small())
                return at_one(base * pi + (y.sign() > 0 ? p2 : -p2) - fixed(xv / y));
            const Q big = xv > y.abs() ? xv : y.abs();
            const int e = big.floor_log2() + 1;
            const Q px = xv.scaled(static_cast<int>(F) - e), py = y.scaled(static_cast<int>(F) - e);
            // Register values have 32 bits: at 61 fraction bits from their top they are whole numbers.
            return at_one(base * pi + vector(px.floor().to_i64(), py.floor().to_i64()));
        }

        /// e^b, |b| < 89.
        Q exp(const Q &b)
        {
            const Big &l = ln2();
            const Big n = floordiv((b.n << (PI_BITS + 1)) + l * b.d, (l * b.d) << 1);
            int64_t z = fixed(b - Q(n * l, Big::pow2(PI_BITS)));
            int64_t cx = KHINV, cy = 0;
            for (uint8_t i : HYP)
            {
                const int64_t dx = cy >> i, dy = cx >> i;
                if (z >= 0)
                {
                    cx += dx;
                    cy += dy;
                    z -= ATANH[i - 1];
                }
                else
                {
                    cx -= dx;
                    cy -= dy;
                    z += ATANH[i - 1];
                }
            }
            const int64_t s = cx + cy;
            return Q::dyadic(Big(s + mul_shift(s, z)), static_cast<int>(n.to_i64()) - static_cast<int>(F));
        }

        /// ln b, b > 0.
        Q ln(const Q &b)
        {
            int e = b.floor_log2();
            Q m = b.scaled(-e);
            if (m * m > Q(Big(2)))
            {
                m = m.scaled(-1);
                ++e;
            }
            const Q one(Big(1));
            int64_t lnm;
            if ((m - one).abs() < small())
            {
                const Q t = Q(Big(2)) * (m - one) / (m + one);
                if (e == 0)
                    return t;
                lnm = fixed(t);
            }
            else
            {
                int64_t px = (m + one).scaled(static_cast<int>(F)).floor().to_i64();
                int64_t py = (m - one).scaled(static_cast<int>(F)).floor().to_i64();
                int64_t z = 0;
                for (uint8_t i : HYP)
                {
                    const int64_t dx = py >> i, dy = px >> i;
                    if (py >= 0)
                    {
                        px -= dx;
                        py -= dy;
                        z += ATANH[i - 1];
                    }
                    else
                    {
                        px += dx;
                        py += dy;
                        z -= ATANH[i - 1];
                    }
                }
                lnm = 2 * (z + over(py, px));
            }
            return Q(shift_round(Big(e) * ln2(), PI_BITS - F) + Big(lnm), Big::pow2(F));
        }

        /// The square root of x (a dyadic value, > 0), or a value that rounds as it does at `bits` bits by any rule
        /// (ref.exact's exact_sqrt_bracket).
        Q sqrt_bracket(Q x, unsigned bits)
        {
            while (!x.n.odd() && x.d.bit_length() > 1) // in lowest terms, as ref's Fractions are
            {
                x.n = x.n >> 1;
                x.d = x.d >> 1;
            }
            const int t = static_cast<int>(x.d.bit_length()) - 1; // x's denominator is 2^t
            const int fl = x.floor_log2();
            const int half = fl >= 0 ? fl / 2 : -((-fl + 1) / 2); // floor(fl / 2)
            const int s = std::max((t + 1) / 2, static_cast<int>(bits) + 3 - half);
            const Big n = x.scaled(2 * s).floor();
            const Big q = isqrt(n);
            if (q * q == n)
                return Q(q, Big::pow2(static_cast<unsigned>(s)));
            return Q((q << 1) + Big(1), Big::pow2(static_cast<unsigned>(s + 1)));
        }
    } // namespace

    Q to_q(Value v)
    {
        if (v.zero())
            return Q();
        const Big m = v.neg ? -Big(int64_t{v.mant}) : Big(int64_t{v.mant});
        return Q::dyadic(m, int{v.exp} - 160);
    }

    Value fit(const Q &v, unsigned bits, bool away, uint8_t &err)
    {
        if (v.zero())
            return {};
        const Q a = v.abs();
        int shift = static_cast<int>(bits) - 1 - a.floor_log2();
        const Q scaled = a.scaled(shift);
        Big n, rem;
        divmod(scaled.n, scaled.d, n, rem);
        const int c = compare(rem << 1, scaled.d);
        if (c > 0 || (c == 0 && (away || n.odd())))
            n += Big(1);
        if (n.bit_length() > bits)
        {
            n = n >> 1;
            --shift;
        }
        const int e = static_cast<int>(bits) - shift + 128;
        const bool neg = v.sign() < 0;
        if (e > 0xFF)
        {
            err |= OVF;
            return Value{neg, 0xFF, ~uint32_t{0} << (32 - bits)};
        }
        if (e < 1)
        {
            err |= UNF;
            return {};
        }
        return Value{neg, static_cast<uint8_t>(e), static_cast<uint32_t>(n.low64() << (32 - bits))};
    }

    Big isqrt(const Big &n)
    {
        if (n.sign() <= 0)
            return Big();
        // Newton's method from above: x = floor((x + n/x) / 2) until it stops falling.
        Big x = Big::pow2((n.bit_length() + 1) / 2 + 1);
        while (true)
        {
            const Big y = (x + floordiv(n, x)) >> 1;
            if (y >= x)
                return x;
            x = y;
        }
    }

    Value transcendental(uint8_t op, Value a, Value src, Mode m, uint8_t &err, Value &second)
    {
        const unsigned bits = m.bits();
        const Q b = to_q(src);
        second = {};
        switch (op)
        {
        case T_FATAN2:
        {
            if (a.zero() && src.zero())
            {
                err |= OPERR;
                return {};
            }
            const Q y = to_q(a);
            const Value ang = fit(angle(y, b), bits, false, err);
            second = fit(sqrt_bracket(y * y + b * b, bits), bits, false, err);
            return ang;
        }
        case T_FLN:
            if (b.sign() <= 0)
            {
                err |= OPERR;
                return {};
            }
            return fit(ln(b), bits, false, err);
        case T_FEXP:
            if (b >= Q(Big(89)))
            {
                err |= OVF;
                return Value{false, 0xFF, ~uint32_t{0} << (32 - bits)};
            }
            if (b <= Q(Big(-89)))
            {
                err |= UNF;
                return {};
            }
            return fit(exp(b), bits, false, err);
        case T_FATAN:
            return fit(angle(b, Q(Big(1))), bits, false, err);
        case T_FSIN:
        case T_FCOS:
        case T_FTAN:
        {
            unsigned q = 0;
            const Q r = reduce(b, q);
            int64_t c = 0, s = 0;
            rotate(fixed(r), c, s);
            const Q sn = r.abs() < small() ? r : at_one(s), cs = at_one(c);
            if (op == T_FSIN)
                return fit(q == 0 ? sn : q == 1 ? cs : q == 2 ? -sn : -cs, bits, false, err);
            if (op == T_FCOS)
                return fit(q == 0 ? cs : q == 1 ? -sn : q == 2 ? -cs : sn, bits, false, err);
            const Q num = q % 2 == 0 ? sn : -cs, den = q % 2 == 0 ? cs : sn;
            if (den.zero())
            {
                err |= OVF;
                return Value{num.sign() < 0, 0xFF, ~uint32_t{0} << (32 - bits)};
            }
            return fit(num / den, bits, false, err);
        }
        default:
            return {};
        }
    }
} // namespace ooe::emu::ooap
