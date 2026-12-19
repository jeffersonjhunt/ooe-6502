// Derived from Microsoft GW-BASIC (1983): STR$, VAL and the double arithmetic they use.
// Copyright (c) Microsoft Corporation. MIT licence, see licenses/gwbasic_LICENSE.

/**
 * @file ooap_text.cpp
 * @brief The OO-AP's FTOA and ATOF: a register as decimal text, and text as a register (ooap_math.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's reference (ooap-0.3: ref/gwtext.py, ref/gw.py's doubles, and ref/exact.py's ftoa() and atof(); its
 * docs/ref.md) says what the card writes and reads, and its vectors hold this to it byte for byte:
 *
 * - **In MBF mode with SINGLE** they are GW-BASIC's STR$ and VAL of a single, its own steps, quirks included: STR$
 *   brings the number by a double's multiply or divide by a power of ten from GW-BASIC's own table until its seven
 *   digits are its integer part, rounds by adding .5 in single arithmetic and takes the digits by subtracting powers
 *   of ten ($FOUT, $FOFMT, $FOTNV, $FOTCV, $SIGD); VAL gathers the digits in a double and applies the exponent the
 *   same way, then makes a single by CSNG ($FINDB, $FINE, MDPTEN, $CSD). The steps follow the meaning of
 *   Microsoft's 1983 source (MATH1.ASM, MATH2.ASM, BISTRS.ASM) as ooap's reference gives it.
 * - **In the other modes** ATOF reads VAL's syntax and rounds the number once, a tie by the mode's conversion rule
 *   (away from 0 in MBF mode, to even in nearest-even mode); FTOA writes STR$'s layout with the fewest digits that
 *   ATOF reads back, at most 10 at 24 bits and 11 at 32 (the owner, 2026-12-18).
 */

#include "ooap_math.h"

#include "ooap_big.h"
#include "timebase.h" // Wide, the doubles' 128-bit products

#include <array>
#include <string>

namespace ooe::emu::ooap
{
    namespace
    {
        using timebase::Wide;

        // ---- GW-BASIC's double: a 56-bit mantissa (top bit set) and an exponent byte; 0 is exponent 0 -----------

        constexpr unsigned DP = 56, EXT = 8;
        constexpr uint64_t M64 = ~uint64_t{0};

        struct D
        {
            bool neg{false};
            int exp{0};
            uint64_t m{0};
            bool zero() const { return exp == 0; }
        };

        D negate(D v)
        {
            v.neg = !v.neg && !v.zero();
            return v;
        }

        /// A double from its eight bytes as GW-BASIC's tables hold them, the exponent the top byte.
        constexpr D word(uint64_t w)
        {
            if (!(w >> 56))
                return {};
            return D{((w >> 55) & 1) != 0, static_cast<int>(w >> 56), (w & ((uint64_t{1} << 56) - 1)) | uint64_t{1} << 55};
        }

        // $DP00-$DP38 (MATH1.ASM 572-611): 10^0 to 10^38 as GW-BASIC holds them; from 10^25 up not exactly the powers.
        constexpr std::array<uint64_t, 39> POW10 = {
            0x8100000000000000, 0x8420000000000000, 0x8748000000000000, 0x8A7A000000000000, 0x8E1C400000000000,
            0x9143500000000000, 0x9474240000000000, 0x9818968000000000, 0x9B3EBC2000000000, 0x9E6E6B2800000000,
            0xA21502F900000000, 0xA53A43B740000000, 0xA868D4A510000000, 0xAC1184E72A000000, 0xAF35E620F4800000,
            0xB2635FA931A00000, 0xB60E1BC9BF040000, 0xB931A2BC2EC50000, 0xBC5E0B6B3A764000, 0xC00AC7230489E800,
            0xC32D78EBC5AC6200, 0xC658D726B7177A80, 0xCA078678326EAC90, 0xCD2968163F0A57B4, 0xD053C21BCECCEDA1,
            0xD404595161401485, 0xD7256FA5B99019A6, 0xDA4ECB8F27F4200F, 0xDE013F3978F8940A, 0xE1218F07D736B90C,
            0xE449F2C9CD04674F, 0xE77C6F7C40458123, 0xEB1DC5ADA82B70B6, 0xEE45371912364CE3, 0xF17684DF56C3E01C,
            0xF51A130B963A6C11, 0xF84097CE7BC90716, 0xFB70BDC21ABB48DB, 0xFF16769950B50D89};
        constexpr uint64_t TENTH = 0x7D4CCCCCCCCCCCCD; // $DPM01 (571): .1

        // $FOTB (MATH1.ASM 526-559): by a single's exponent byte, the power of ten $FOTNV multiplies by next (0: done).
        constexpr std::array<int8_t, 256> FOTB = {
            38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,  38,
            38,  38,  38,  37,  37,  37,  36,  36,  36,  35,  35,  35,  34,  34,  34,  34,  33,  33,  33,  32,  32,  32,
            31,  31,  31,  31,  30,  30,  30,  29,  29,  29,  29,  28,  28,  28,  27,  27,  27,  26,  26,  26,  25,  25,
            25,  25,  24,  24,  24,  23,  23,  23,  23,  22,  22,  22,  22,  21,  21,  21,  20,  20,  20,  19,  19,  19,
            19,  18,  18,  18,  17,  17,  17,  16,  16,  16,  16,  15,  15,  15,  14,  14,  14,  13,  13,  13,  13,  12,
            12,  12,  11,  11,  11,  10,  10,  10,  10,  9,   9,   9,   8,   8,   8,   7,   7,   7,   6,   6,   6,   6,
            5,   5,   5,   4,   4,   4,   3,   3,   3,   3,   2,   2,   2,   1,   1,   1,   0,   0,   0,   0,   -1,  -1,
            -1,  -2,  -2,  -2,  -3,  -3,  -3,  -3,  -4,  -4,  -4,  -5,  -5,  -5,  -6,  -6,  -6,  -6,  -7,  -7,  -7,  -8,
            -8,  -8,  -9,  -9,  -9,  -9,  -10, -10, -10, -11, -11, -11, -12, -12, -12, -12, -13, -13, -13, -14, -14, -14,
            -15, -15, -15, -15, -16, -16, -16, -17, -17, -17, -18, -18, -18, -18, -19, -19, -19, -20, -20, -20, -21, -21,
            -21, -21, -22, -22, -22, -23, -23, -23, -24, -24, -24, -25, -25, -25, -25, -26, -26, -26, -27, -27, -27, -28,
            -28, -28, -28, -29, -29, -29, -30, -30, -30, -31, -31, -31, -31, -32};
        constexpr std::array<uint32_t, 7> DIGITS = {1000000, 100000, 10000, 1000, 100, 10, 1}; // $FOSTB, $FOITB[1:]

        D pow10(int t) { return word(POW10[static_cast<size_t>(t)]); }

        D dmax(bool neg) { return D{neg, 0xFF, (uint64_t{1} << DP) - 1}; }

        /// A small whole number as a double.
        D from_int(uint64_t n)
        {
            if (!n)
                return {};
            unsigned len = 0;
            for (uint64_t t = n; t; t >>= 1)
                ++len;
            return D{false, static_cast<int>(len) + 128, n << (DP - len)};
        }

        /// A single (a register of 24 bits) as a double, exactly (FRCDBL).
        D widen(Value s)
        {
            if (s.zero())
                return {};
            return D{s.neg, s.exp, uint64_t{s.mant >> 8} << 32};
        }

        /// A routine's end: its overflow (to +-max with OVF), or its result, a 0 that the true value isn't with UNF.
        struct Out
        {
            bool overflow{false};
            bool neg{false};
            int exp{0};
            uint64_t m{0};
        };
        D settle(const Out &o, bool exact_zero, uint8_t &err)
        {
            if (o.overflow)
            {
                err |= OVF;
                return dmax(o.neg);
            }
            if (o.exp == 0)
            {
                if (!exact_zero)
                    err |= UNF;
                return {};
            }
            return D{o.neg, o.exp, o.m};
        }

        /// $ROUND (MATH2.ASM 1739-1755) on t, the mantissa over the extension byte.
        Out roundd(uint64_t t, int exp, bool neg)
        {
            const uint64_t ext = t & 0xFF;
            uint64_t m = t >> EXT;
            if (ext >= 0x80)
            {
                ++m;
                if (m == uint64_t{1} << DP)
                {
                    m = uint64_t{1} << (DP - 1);
                    if (++exp == 0x100)
                        return Out{true, neg};
                }
                if (ext == 0x80)
                    m &= ~uint64_t{1};
            }
            return Out{false, neg, exp, m};
        }

        /// $NORMD (MATH2.ASM 1064-1104), then $ROUND.
        Out normd(uint64_t t, int exp, bool neg)
        {
            int left = 57;
            while (!(t >> 63))
            {
                if (!(t >> 56))
                {
                    if (exp <= 8 || left <= 8)
                        return Out{false, neg};
                    exp -= 8;
                    left -= 8;
                    t <<= 8;
                    continue;
                }
                t <<= 1;
                --exp;
                --left;
                if (exp == 0 || left == 0)
                    return Out{false, neg};
            }
            return roundd(t, exp, neg);
        }

        /// $FMULD (MATH2.ASM 321-406): a x b, correctly rounded.
        D fmuld(D a, D b, uint8_t &err)
        {
            if (a.zero() || b.zero())
                return {};
            const bool neg = a.neg != b.neg;
            const int ax = a.exp + b.exp - 0x101;
            if (ax >= 0x80)
                return settle(Out{true, neg}, false, err);
            int exp = ax + 0x80;
            if (exp < 0)
                return settle(Out{false, neg}, false, err);
            const Wide p = Wide{a.m} * b.m;
            uint64_t t = static_cast<uint64_t>(p >> 48) | ((p & ((Wide{1} << 48) - 1)) ? 0x20 : 0);
            if (static_cast<uint64_t>(p >> 111))
            {
                if (++exp == 0x100)
                    return settle(Out{true, neg}, false, err);
            }
            else
                t <<= 1;
            return settle(roundd(t, exp, neg), false, err);
        }

        /// $FADDD (MATH1.ASM 3137-3263): a + b; b is the FAC, kept when the exponents are equal.
        D faddd(D a, D b, uint8_t &err)
        {
            if (a.zero())
                return b;
            if (b.zero())
                return a;
            const bool exact_zero = a.neg != b.neg && a.exp == b.exp && a.m == b.m;
            bool sl = b.neg, ss = a.neg;
            int el = b.exp, es = a.exp;
            uint64_t ml = b.m, ms = a.m;
            if (es > el)
            {
                std::swap(sl, ss);
                std::swap(el, es);
                std::swap(ml, ms);
            }
            int cl = el - es;
            if (cl >= 57)
                return D{sl, el, ml};
            uint64_t u = ms << EXT; // $SHRA on the ARG and its byte
            while (cl)
            {
                if (cl >= 8)
                {
                    const uint64_t old = u & 0xFF;
                    u >>= 8;
                    if (old & 0x20)
                        u |= 0x20;
                    cl -= 8;
                    continue;
                }
                u >>= 1;
                if (u & 0x10)
                    u |= 0x20;
                --cl;
            }
            const uint64_t f = ml << EXT;
            if (sl != ss)
            {
                bool neg = sl;
                uint64_t t = f - u;
                if (u > f)
                {
                    t = u - f;
                    neg = !neg;
                }
                return settle(normd(t, el, neg), exact_zero, err);
            }
            Wide t = Wide{f} + u;
            int exp = el;
            if (t >> 64)
            {
                if (++exp == 0x100)
                    return settle(Out{true, sl}, false, err);
                t >>= 1;
            }
            return settle(roundd(static_cast<uint64_t>(t), exp, sl), false, err);
        }

        /// DDIV (MATH1.ASM 3441-3652): a / b, SDIV's steps at 56 bits.
        D ddiv(D a, D b, uint8_t &err)
        {
            if (b.zero())
            {
                err |= DZ;
                return dmax(a.neg);
            }
            if (a.zero())
                return {};
            const bool neg = a.neg != b.neg;
            const int e = (a.exp - 128) - (b.exp - 128);
            if (e > 127)
                return settle(Out{true, neg}, false, err);
            if (e < -128)
                return settle(Out{false, neg}, false, err);
            int exp = e + 128;
            const Wide n = Wide{a.m} << (DP + EXT - 1);
            uint64_t q = static_cast<uint64_t>(n / b.m);
            if (n % b.m)
                q |= 1;
            if (q >> (DP + EXT - 1))
            {
                if (++exp == 0x100)
                    return settle(Out{true, neg}, false, err);
            }
            else
            {
                q <<= 1;
                if (exp == 0)
                    return settle(Out{false, neg}, false, err);
            }
            const uint64_t dl = q & 0xFF;
            uint64_t m = q >> EXT;
            if (dl > 0x80 || (dl == 0x80 && (m & 1)))
            {
                ++m;
                if (m == uint64_t{1} << DP)
                {
                    m = uint64_t{1} << (DP - 1);
                    if (++exp == 0x100)
                        return settle(Out{true, false}, false, err);
                }
            }
            return settle(Out{false, neg, exp, m}, false, err);
        }

        /// $CSD, CSNG (MATH2.ASM 197-206): a double to a single; the first bit lost decides, a half away from 0.
        Value csd(D v, uint8_t &err)
        {
            if (v.zero())
                return {};
            const unsigned ah = static_cast<unsigned>((v.m >> 24) & 0xFF) | 0x40;
            uint32_t m = static_cast<uint32_t>(v.m >> 32);
            int exp = v.exp;
            if (ah >= 0x80)
            {
                ++m;
                if (m == uint32_t{1} << 24)
                {
                    m = uint32_t{1} << 23;
                    if (++exp == 0x100)
                    {
                        err |= OVF;
                        return Value{v.neg, 0xFF, 0xFFFFFF00};
                    }
                }
            }
            return Value{v.neg, static_cast<uint8_t>(exp), m << 8};
        }

        // ---- singles, as STR$ works on them ---------------------------------------------------------------------

        constexpr Mode SINGLE_MBF{false, true};

        Value mul_single(Value a, Value b)
        {
            uint8_t ignored = 0;
            return multiply(a, b, SINGLE_MBF, ignored);
        }
        Value add_single(Value a, Value b)
        {
            uint8_t ignored = 0;
            return add(a, b, SINGLE_MBF, ignored);
        }
        Value half() { return Value{false, 0x80, 0x80000000}; }
        Value ten()
        {
            uint8_t ignored = 0;
            return csd(pow10(1), ignored);
        }
        Value tenth()
        {
            uint8_t ignored = 0;
            return csd(word(TENTH), ignored);
        }
        /// floor(v) of a positive single, exactly (it has 24 bits).
        Value floor_single(Value v)
        {
            uint8_t ignored = 0;
            return fit(Q(to_q(v).floor()), 32, false, ignored);
        }
        bool equal(Value a, Value b) { return compare(a, b) == 0; }

        /// MDPTEN on a single: made a double, multiplied by 10^t or divided by 10^-t, made a single again.
        Value mdpten_single(Value x, int t)
        {
            uint8_t ignored = 0;
            const D d = t > 0 ? fmuld(widen(x), pow10(t), ignored) : ddiv(widen(x), pow10(-t), ignored);
            return csd(d, ignored);
        }

        /// $FOTNV (MATH2.ASM 716-771): x brought until $FOTB says done, then once more by 10 below 10^6.
        Value fotnv(Value x, int &e10)
        {
            e10 = 0;
            while (true)
            {
                const int t = FOTB[x.exp];
                if (t == 0)
                    break;
                e10 -= t;
                x = mdpten_single(x, t);
            }
            const Value million = Value{false, 0x94, 0xF4240000}; // 1,000,000: 0.F4240 x 2^20
            if (compare(x, million) < 0)
            {
                x = mul_single(x, ten());
                --e10;
            }
            return x;
        }

        /// $SIGD (MATH2.ASM 1827-1882): CL counts the integer's trailing zero digits.
        uint8_t sigd(Value x, uint8_t cl)
        {
            Value z = ((x.exp - 0x98) & 0x80) == 0 ? x : floor_single(add_single(x, half()));
            while (true)
            {
                const Value z1 = z;
                z = floor_single(mul_single(z, tenth()));
                if (!equal(mul_single(z, ten()), z1))
                    return cl;
                cl = static_cast<uint8_t>(cl + 1);
            }
        }

        int s8(int n)
        {
            n &= 0xFF;
            return n & 0x80 ? n - 0x100 : n;
        }

        /// $FBUFF and BX: the bytes written, and where the next goes.
        struct Buffer
        {
            std::array<char, 40> b{};
            int bx{0};
            void put(char c) { b[static_cast<size_t>(bx)] = c; }
        };

        /// $FOTED (MATH2.ASM 522-536).
        void foted(Buffer &buf, uint8_t &ch, uint8_t &cl)
        {
            ch = static_cast<uint8_t>(ch - 1);
            if (ch == 0)
            {
                buf.put('.');
                ++buf.bx;
                ch = cl = 0;
                return;
            }
            cl = static_cast<uint8_t>(cl - 1);
            if (cl == 0)
            {
                buf.put(',');
                ++buf.bx;
                cl = 3;
            }
        }

        /// $FOTAN (MATH2.ASM 510-521). @return whether the point is written
        bool fotan(Buffer &buf, uint8_t &ch, uint8_t &cl)
        {
            ch = static_cast<uint8_t>(ch - 1);
            if (ch & 0x80)
            {
                buf.put('.');
                while (true)
                {
                    ++buf.bx;
                    buf.put('0');
                    ch = static_cast<uint8_t>(ch + 1);
                    if (ch == 0)
                        break;
                }
                ++buf.bx;
                ch = cl = 0;
                return true;
            }
            if (ch == 0)
            {
                buf.put('.');
                ++buf.bx;
                ch = cl = 0;
                return true;
            }
            cl = static_cast<uint8_t>(cl - 1);
            if (cl == 0)
            {
                buf.put(',');
                ++buf.bx;
                cl = 3;
            }
            return false;
        }

        /// $FOTCV (MATH2.ASM 611-672, then $FCI4): .5 added unless x is whole, its integer's seven digits.
        void fotcv(Buffer &buf, Value x, uint8_t ch, uint8_t cl)
        {
            if (!equal(floor_single(x), x))
                x = add_single(x, half());
            uint64_t n = to_q(x).floor().low64();
            for (uint32_t p : DIGITS)
            {
                foted(buf, ch, cl);
                int d = 0;
                while (n >= p)
                {
                    n -= p;
                    ++d;
                }
                buf.put(static_cast<char>('0' + d));
                ++buf.bx;
            }
            foted(buf, ch, cl);
            buf.put('\0');
        }

        /// STR$ of a single ($FOUT and $FOFMT, MATH1.ASM 1335-1448).
        std::string str_single(Value v)
        {
            if (v.zero())
                return " 0";
            Buffer buf;
            buf.put(v.neg ? '-' : ' ');
            buf.bx = 1;
            buf.put('0');
            Value x = v;
            x.neg = false;
            uint8_t ch = 8, cl = 8;
            int e10 = 0;
            x = fotnv(x, e10);
            int al = e10;
            if (al > 0)
            {
                al += ch;
                ch = 3;
            }
            else if (al + 7 >= 0)
            {
                al += ch;
                ++ch;
                if (ch < al)
                    ch = 3;
                else
                {
                    ch = static_cast<uint8_t>(al + 1);
                    al = 2;
                }
            }
            else
            {
                cl = sigd(x, cl);
                if (s8(al + cl) <= 0)
                {
                    al += ch;
                    ch = 3;
                }
                else
                {
                    ch = static_cast<uint8_t>(ch + al + 1);
                    al = 2;
                }
            }
            al = s8(al - 2);
            cl = 0;
            const bool point = fotan(buf, ch, cl);
            buf.put('0');
            if (point)
                ++buf.bx;
            fotcv(buf, x, ch, cl);
            while (true)
            {
                --buf.bx;
                if (buf.b[static_cast<size_t>(buf.bx)] != '0')
                    break;
            }
            if (buf.b[static_cast<size_t>(buf.bx)] != '.')
                ++buf.bx;
            if (al)
            {
                buf.put('E');
                ++buf.bx;
                buf.put(al < 0 ? '-' : '+');
                ++buf.bx;
                const int e = al < 0 ? -al : al;
                buf.put(static_cast<char>('0' + e / 10));
                ++buf.bx;
                buf.put(static_cast<char>('0' + e % 10));
                ++buf.bx;
            }
            return std::string(buf.b.data(), static_cast<size_t>(buf.bx));
        }

        // ---- VAL's syntax ---------------------------------------------------------------------------------------

        /// The text and CHRGTR: the next character, spaces, tabs and line feeds skipped.
        struct Text
        {
            const std::string &s;
            int i{-1};
            char at() const { return i >= 0 && static_cast<size_t>(i) < s.size() ? s[static_cast<size_t>(i)] : '\0'; }
            char chrgt()
            {
                while (true)
                {
                    ++i;
                    const char c = at();
                    if (c != ' ' && c != '\t' && c != '\n')
                        return c;
                }
            }
        };
        bool digit(char c) { return c >= '0' && c <= '9'; }

        /// The exponent after the digits: E or D (but EL and EQ, ELSE and EQV, aren't), a sign, digits saturating
        /// at 32767. `c` is the character that ended the digits. @return whether there was one
        bool exponent(Text &t, char c, int &dx, bool &eneg)
        {
            dx = 0;
            eneg = false;
            if (c != 'E' && c != 'e' && c != 'D' && c != 'd')
                return false;
            if (c == 'E' || c == 'e')
            {
                const int save = t.i;
                const char next = t.chrgt();
                t.i = save;
                if (next == 'L' || next == 'l' || next == 'Q' || next == 'q')
                    return false;
            }
            char e = t.chrgt();
            if (e == '-' || e == '+')
            {
                eneg = e == '-';
                e = t.chrgt();
            }
            while (digit(e))
            {
                dx = dx >= 3276 ? 32767 : dx * 10 + (e - '0');
                e = t.chrgt();
            }
            return true;
        }

        /// The sign before the number: VAL's DEC BX, CHRGTR, and one '-' or '+'.
        bool sign(Text &t)
        {
            const char c = t.chrgt();
            if (c != '-' && c != '+')
                --t.i;
            return c == '-';
        }

        /// $FINE and MDPTEN on a double: the exponent less the digits after the point, by GW-BASIC's powers of ten.
        D fine(D acc, int dx, bool neg, int di, uint8_t &err)
        {
            if (neg)
                dx = -dx;
            dx -= di;
            if (dx < -0x8000 || dx > 0x7FFF)
            {
                if (!acc.zero())
                    err |= UNF;
                return {};
            }
            if (dx == 0)
                return acc;
            if (dx > 0)
            {
                if (acc.zero())
                    return {};
                if (dx >= 39)
                {
                    err |= OVF;
                    return dmax(false);
                }
                return fmuld(acc, pow10(dx), err);
            }
            if (dx >= -38)
                return ddiv(acc, pow10(-dx), err);
            dx += 38;
            if (dx < -38)
            {
                if (!acc.zero())
                    err |= UNF;
                return {};
            }
            const D r = ddiv(acc, pow10(-dx), err);
            return ddiv(r, pow10(38), err);
        }

        /// VAL's number as $FINDB builds it (a double; a single after '!').
        D val(const std::string &text, uint8_t &err)
        {
            Text t{text};
            const bool neg = sign(t);
            D acc;
            int di = 0;
            bool point = false;
            char c = 0;
            while (true)
            {
                c = t.chrgt();
                if (digit(c))
                {
                    if (point)
                        ++di;
                    acc = faddd(fmuld(acc, from_int(10), err), from_int(static_cast<uint64_t>(c - '0')), err);
                    continue;
                }
                if (c == '.' && !point)
                {
                    point = true;
                    continue;
                }
                break;
            }
            int dx = 0;
            bool eneg = false;
            if (!exponent(t, c, dx, eneg) && c == '!')
            {
                D s = widen(csd(acc, err));
                if (di)
                    s = widen(csd(fine(s, 0, false, di, err), err));
                return neg ? negate(s) : s;
            }
            acc = fine(acc, dx, eneg, di, err);
            return neg ? negate(acc) : acc;
        }

        /// VAL's syntax alone: (negative, the digits, the power of ten they are scaled by).
        void scan(const std::string &text, bool &neg, Big &digits, int &e10)
        {
            Text t{text};
            neg = sign(t);
            digits = Big(0);
            int di = 0;
            bool point = false;
            char c = 0;
            while (true)
            {
                c = t.chrgt();
                if (digit(c))
                {
                    if (point)
                        ++di;
                    digits = digits * Big(10) + Big(c - '0');
                    continue;
                }
                if (c == '.' && !point)
                {
                    point = true;
                    continue;
                }
                break;
            }
            int dx = 0;
            bool eneg = false;
            exponent(t, c, dx, eneg);
            e10 = (eneg ? -dx : dx) - di;
        }

        // ---- the other modes: correctly rounded, the fewest digits ------------------------------------------------

        Big ten_to(unsigned n)
        {
            Big r(1);
            for (unsigned i = 0; i < n; ++i)
                r *= Big(10);
            return r;
        }
        Q pow10_q(int e) { return e >= 0 ? Q(ten_to(static_cast<unsigned>(e))) : Q(Big(1), ten_to(static_cast<unsigned>(-e))); }
        unsigned decimal_length(const Big &n)
        {
            unsigned len = 1;
            for (Big p(10); p <= n; p *= Big(10))
                ++len;
            return len;
        }

        /// v > 0 to d significant digits, the nearest, a tie to an even digit: the digits and the power of ten of the
        /// first.
        void round_digits(const Q &v, unsigned d, Big &n, int &e)
        {
            e = static_cast<int>(v.floor_log2() * 3 / 10); // near log10; then made exact
            while (pow10_q(e) > v)
                --e;
            while (pow10_q(e + 1) <= v)
                ++e;
            const Q q = v / pow10_q(e - static_cast<int>(d) + 1);
            Big rem;
            divmod(q.n, q.d, n, rem);
            const int c = compare(rem << 1, q.d);
            if (c > 0 || (c == 0 && n.odd()))
                n += Big(1);
            if (n == ten_to(d))
            {
                n = ten_to(d - 1);
                ++e;
            }
        }

        /// STR$'s layout for `width` digits: fixed while it fits, else E format; trailing zeros go.
        std::string layout(bool neg, const Big &digits, int e, int width)
        {
            std::string s;
            for (Big n = digits; !n.zero();)
            {
                Big q, r;
                divmod(n, Big(10), q, r);
                s.insert(s.begin(), static_cast<char>('0' + r.low64()));
                n = q;
            }
            while (!s.empty() && s.back() == '0')
                s.pop_back();
            if (s.empty())
                s = "0";
            const int k = static_cast<int>(s.size());
            std::string body;
            if (e >= 0 && e < width)
                body = k <= e + 1 ? s + std::string(static_cast<size_t>(e + 1 - k), '0')
                                  : s.substr(0, static_cast<size_t>(e + 1)) + "." + s.substr(static_cast<size_t>(e + 1));
            else if (e < 0 && -e - 1 + k <= width)
                body = "." + std::string(static_cast<size_t>(-e - 1), '0') + s;
            else
            {
                const int a = e < 0 ? -e : e;
                body = s.substr(0, 1) + (k > 1 ? "." + s.substr(1) : "") + "E" + (e < 0 ? "-" : "+") +
                       (a < 10 ? "0" : "") + std::to_string(a);
            }
            return (neg ? "-" : " ") + body;
        }

        bool gw_single(Mode m) { return !m.nearest && m.single; }
    } // namespace

    Value atof(const std::string &text, Mode m, uint8_t &err)
    {
        if (gw_single(m))
        {
            const D v = val(text, err);
            return csd(v, err);
        }
        bool neg = false;
        Big digits;
        int e10 = 0;
        scan(text, neg, digits, e10);
        if (digits.zero())
            return {};
        const int size = static_cast<int>(decimal_length(digits)) + e10;
        Q v;
        if (size - 1 >= 39)
            v = Q::dyadic(Big(1), 127);
        else if (size <= -46)
            v = Q::dyadic(Big(1), -168);
        else
            v = Q(digits) * pow10_q(e10);
        return fit(neg ? -v : v, m.bits(), !m.nearest, err);
    }

    std::string ftoa(Value v, Mode m)
    {
        if (gw_single(m))
            return str_single(v);
        if (v.zero())
            return " 0";
        const unsigned bits = m.bits();
        const int width = bits == 24 ? 10 : 11;
        Value a = v;
        a.neg = false;
        const Q av = to_q(a);
        Big n;
        int e = 0;
        for (int d = 1; d <= width; ++d)
        {
            round_digits(av, static_cast<unsigned>(d), n, e);
            uint8_t err = 0;
            const Value back = fit(Q(n) * pow10_q(e - d + 1), bits, !m.nearest, err);
            if (!err && compare(back, a) == 0)
                break;
        }
        return layout(v.neg, n, e, width);
    }
} // namespace ooe::emu::ooap
