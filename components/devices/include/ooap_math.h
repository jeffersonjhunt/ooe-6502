#pragma once

/**
 * @file ooap_math.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-AP's scalar arithmetic, in integers: its formats, its two rounding modes and its fixed point.
 * @version 0.1.0
 * @date 2026-12-08
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * What the card's high-level engine (ooap.h) computes with: no host floating point anywhere, so the native and the
 * WebAssembly builds give the same bits. The rules are ooap's: contracts/host.md ("Formats", "Rounding") and
 * docs/ref.md ("The rules", "GW-BASIC's steps"); its test vectors (ooap/<release>/vectors) are what holds this to
 * them.
 *
 * A register's value is 0, or a sign, MBF's exponent byte (1-255) and 32 significant bits: mant / 2^32 x
 * 2^(exp - 128), mant's top bit set. Under SINGLE a result keeps 24 of them, the low 8 bits 0.
 *
 * - Nearest-even mode: every result is the true value rounded once, a half to even.
 * - MBF mode: FADD, FSUB, FMUL and FDIV do what GW-BASIC's arithmetic does with its mantissa and one extension
 *   byte below it, bit for bit (and, without SINGLE, the same on 32 bits); a conversion rounds a half away from 0;
 *   a square root a half to even.
 */

#include <array>
#include <cstdint>
#include <string>

namespace ooe::emu::ooap
{
    /// ERRCODE's bits.
    constexpr uint8_t OVF = 0x01, UNF = 0x02, DZ = 0x04, OPERR = 0x08, BADOP = 0x10, NOUCODE = 0x40, INEXACT = 0x80;

    /// The formats' codes (FMT).
    enum Format : uint8_t
    {
        MBF40 = 0,
        IEEE32 = 1,
        INT8 = 2,
        INT16 = 3,
        INT32 = 4,
        FIXED = 5,
        MBF32 = 6,
        MBF64 = 7,
        FORMATS = 8, ///< this and up: reserved (BADOP)
    };

    /// CONTROL's ROUND and SINGLE, as a command finds them.
    struct Mode
    {
        bool nearest{false}; ///< ROUND: false MBF, true nearest-even
        bool single{false};  ///< SINGLE: results of 24 bits
        unsigned bits() const { return single ? 24 : 32; }
    };

    /// A register.
    struct Value
    {
        bool neg{false};
        uint8_t exp{0};   ///< MBF's exponent byte; 0 is the value 0
        uint32_t mant{0}; ///< the top bit set, unless the value is 0
        bool zero() const { return exp == 0; }
    };

    using Bytes = std::array<uint8_t, 8>; ///< OPBUF

    // Each ORs what it found into `err`.
    Value load(const Bytes &b, uint8_t format, Mode m, uint8_t &err);
    /// `v` into `b`'s first bytes, as many as `format` has; the others are left.
    void store(Value v, uint8_t format, Mode m, Bytes &b, uint8_t &err);
    /// A register's value as a result: rounded to 24 bits under SINGLE.
    Value move(Value v, Mode m, uint8_t &err);
    Value add(Value a, Value b, Mode m, uint8_t &err);
    Value subtract(Value a, Value b, Mode m, uint8_t &err);
    Value multiply(Value a, Value b, Mode m, uint8_t &err);
    Value divide(Value a, Value b, Mode m, uint8_t &err);
    Value square_root(Value v, Mode m, uint8_t &err);
    /// The integer at or below `v` (`down`), or toward 0.
    Value integer(Value v, bool down, Mode m, uint8_t &err);
    /// -1, 0 or 1 as `a` is less than, equal to or greater than `b`.
    int compare(Value a, Value b);

    /// The transcendentals' commands, CMD's codes.
    constexpr uint8_t T_FSIN = 0x18, T_FCOS = 0x19, T_FTAN = 0x1A, T_FATAN = 0x1B, T_FATAN2 = 0x1C, T_FEXP = 0x1D,
                      T_FLN = 0x1E;
    /// FSIN-FLN (`op`, T_*) of `src`, as the card's own algorithms give it (ooap's ref.card): bit for bit what every
    /// build gives. FATAN2 is atan2(`a`, `src`) (`a` R[d]) and its magnitude goes to `second` (R[d+1]); the others
    /// leave `second` 0. FLN of 0 or less, and FATAN2(0, 0), are 0 with OPERR; FEXP saturates with OVF and flushes
    /// with UNF.
    Value transcendental(uint8_t op, Value a, Value src, Mode m, uint8_t &err, Value &second);

    /// FTOA: R[s]'s text, as GW-BASIC's STR$ writes a single in MBF mode with SINGLE, else the fewest digits that
    /// ATOF reads back (ooap's docs/ref.md): a space or '-' first, at most 31 characters.
    std::string ftoa(Value v, Mode m);
    /// ATOF: the number in `text` (up to its NUL), as GW-BASIC's VAL reads it in MBF mode with SINGLE, else correctly
    /// rounded. What ooap's reference leaves out (a control character, VAL's &H and &O forms) the model reads as
    /// VAL's syntax does any other character: it ends the number (so "&H10" is 0). That is the owner's to decide.
    Value atof(const std::string &text, Mode m, uint8_t &err);

    // Fixed point, 16.16 (ooap's docs/spec.md, section 5), on the registers' 32-bit patterns.
    uint32_t fixed_mul(uint32_t a, uint32_t b);
    /// FixedDiv as the card gives it (host 0.4): id's answer, and where id's code has none (a divide by 0, or
    /// INT32_MIN by a divisor of magnitude under 1.0) its saturation, with DZ or OPERR ORed into `err`.
    uint32_t fixed_div(uint32_t a, uint32_t b, uint8_t &err);
    uint32_t fixed_recip(uint32_t x);

    // An integer to and from a register, as FLD and FST take the integer formats (host 0.4, "Integer arithmetic").
    /// `n` / 2^`frac_bits` (16 for FIXED, else 0) into a register: exact in 32 bits, rounded to 24 under SINGLE by
    /// the mode's conversion rule.
    Value from_integer(int64_t n, unsigned frac_bits, Mode m, uint8_t &err);
    /// `v` x 2^`frac_bits`, truncated toward 0, held to [lo, hi] with OPERR.
    int64_t to_integer(Value v, unsigned frac_bits, int64_t lo, int64_t hi, uint8_t &err);
} // namespace ooe::emu::ooap
