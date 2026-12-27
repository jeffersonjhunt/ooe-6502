#pragma once

/**
 * @file ooap_big.h
 * @brief Whole numbers of any size and exact fractions of them: what the OO-AP's transcendentals and its decimal
 *        text compute with where 64 or 128 bits aren't enough (ooap_trans.cpp, ooap_text.cpp).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's reference model (its ref/) works in Python's integers and Fractions: a range reduction by pi/2 to 96
 * fraction bits of a value up to 2^127, a decimal text's digits times a power of ten, a quotient rounded once. These
 * give the same values in integers, so the model's results are its bits, native and in WebAssembly alike. Small and
 * plain, not fast: a number here is a few hundred bits at most, and the scalar commands that need one are slow on the
 * card too. Internal to the devices' library.
 */

#include "ooap_math.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ooe::emu::ooap
{
    /// A signed whole number of any size: its magnitude in 32-bit limbs, least significant first, no leading zero
    /// limbs (0 has none), and a sign that is never set on 0.
    class Big
    {
    public:
        Big() = default;
        Big(int64_t v) // NOLINT: a plain number is a Big
        {
            neg_ = v < 0;
            uint64_t m = neg_ ? uint64_t{0} - static_cast<uint64_t>(v) : static_cast<uint64_t>(v);
            set_u64(m);
        }
        static Big from_u64(uint64_t v)
        {
            Big b;
            b.set_u64(v);
            return b;
        }
        /// 2^n
        static Big pow2(unsigned n) { return Big(1) << n; }

        bool zero() const { return mag_.empty(); }
        bool negative() const { return neg_; }
        bool odd() const { return !mag_.empty() && (mag_[0] & 1); }
        int sign() const { return zero() ? 0 : neg_ ? -1 : 1; }

        /// The bits of its magnitude (0 for 0).
        unsigned bit_length() const
        {
            if (mag_.empty())
                return 0;
            unsigned n = static_cast<unsigned>(mag_.size() - 1) * 32;
            for (uint32_t top = mag_.back(); top; top >>= 1)
                ++n;
            return n;
        }
        /// Its magnitude's low 64 bits.
        uint64_t low64() const
        {
            uint64_t v = 0;
            for (size_t i = 0; i < mag_.size() && i < 2; ++i)
                v |= uint64_t{mag_[i]} << (32 * i);
            return v;
        }
        /// As a signed 64-bit number; the caller knows it fits.
        int64_t to_i64() const
        {
            const uint64_t m = low64();
            return neg_ ? static_cast<int64_t>(uint64_t{0} - m) : static_cast<int64_t>(m);
        }

        Big operator-() const
        {
            Big r = *this;
            r.neg_ = !r.neg_ && !r.zero();
            return r;
        }
        /// Its sign flipped in place (0 stays 0): no copy of the magnitude.
        void negate() { neg_ = !neg_ && !zero(); }
        Big abs() const
        {
            Big r = *this;
            r.neg_ = false;
            return r;
        }

        friend int compare(const Big &a, const Big &b)
        {
            if (a.neg_ != b.neg_)
                return a.neg_ ? -1 : 1;
            const int m = compare_mag(a.mag_, b.mag_);
            return a.neg_ ? -m : m;
        }
        friend bool operator==(const Big &a, const Big &b) { return a.neg_ == b.neg_ && a.mag_ == b.mag_; }
        friend bool operator!=(const Big &a, const Big &b) { return !(a == b); }
        friend bool operator<(const Big &a, const Big &b) { return compare(a, b) < 0; }
        friend bool operator>(const Big &a, const Big &b) { return compare(a, b) > 0; }
        friend bool operator<=(const Big &a, const Big &b) { return compare(a, b) <= 0; }
        friend bool operator>=(const Big &a, const Big &b) { return compare(a, b) >= 0; }

        friend Big operator+(const Big &a, const Big &b)
        {
            if (a.neg_ == b.neg_)
                return make(add_mag(a.mag_, b.mag_), a.neg_);
            const int c = compare_mag(a.mag_, b.mag_);
            if (c == 0)
                return Big();
            return c > 0 ? make(sub_mag(a.mag_, b.mag_), a.neg_) : make(sub_mag(b.mag_, a.mag_), b.neg_);
        }
        friend Big operator-(const Big &a, const Big &b) { return a + (-b); }
        friend Big operator*(const Big &a, const Big &b)
        {
            if (a.zero() || b.zero())
                return Big();
            std::vector<uint32_t> r(a.mag_.size() + b.mag_.size(), 0);
            for (size_t i = 0; i < a.mag_.size(); ++i)
            {
                uint64_t carry = 0;
                for (size_t j = 0; j < b.mag_.size(); ++j)
                {
                    const uint64_t t = uint64_t{a.mag_[i]} * b.mag_[j] + r[i + j] + carry;
                    r[i + j] = static_cast<uint32_t>(t);
                    carry = t >> 32;
                }
                for (size_t k = i + b.mag_.size(); carry; ++k)
                {
                    const uint64_t t = uint64_t{r[k]} + carry;
                    r[k] = static_cast<uint32_t>(t);
                    carry = t >> 32;
                }
            }
            return make(std::move(r), a.neg_ != b.neg_);
        }
        Big &operator+=(const Big &b) { return *this = *this + b; }
        Big &operator-=(const Big &b) { return *this = *this - b; }
        Big &operator*=(const Big &b) { return *this = *this * b; }

        /// Times 2^n.
        friend Big operator<<(const Big &a, unsigned n)
        {
            if (a.zero())
                return a;
            std::vector<uint32_t> r(n / 32, 0);
            const unsigned s = n % 32;
            uint32_t carry = 0;
            for (uint32_t limb : a.mag_)
            {
                r.push_back(s ? (limb << s) | carry : limb);
                carry = s ? limb >> (32 - s) : 0;
            }
            if (carry)
                r.push_back(carry);
            return make(std::move(r), a.neg_);
        }
        /// floor(a / 2^n), as Python's >> (toward minus infinity).
        friend Big operator>>(const Big &a, unsigned n)
        {
            if (!a.neg_)
                return make(shr_mag(a.mag_, n), false);
            // -floor(-a / 2^n) rounded the other way: -ceil(|a| / 2^n)
            const Big q = make(shr_mag(a.mag_, n), false);
            return (q << n) == a.abs() ? -q : -(q + Big(1));
        }

        /// floor(a / b) and a - b floor(a / b), as Python's divmod (b not 0).
        friend void divmod(const Big &a, const Big &b, Big &q, Big &r)
        {
            std::vector<uint32_t> qm, rm;
            divmod_mag(a.mag_, b.mag_, qm, rm);
            q = make(std::move(qm), a.neg_ != b.neg_);
            r = make(std::move(rm), a.neg_);
            if (!r.zero() && a.neg_ != b.neg_) // truncated toward 0: step to the floor
            {
                q -= Big(1);
                r += b;
            }
        }
        friend Big floordiv(const Big &a, const Big &b)
        {
            Big q, r;
            divmod(a, b, q, r);
            return q;
        }

    private:
        std::vector<uint32_t> mag_;
        bool neg_{false};

        void set_u64(uint64_t m)
        {
            mag_.clear();
            if (m)
                mag_.push_back(static_cast<uint32_t>(m));
            if (m >> 32)
                mag_.push_back(static_cast<uint32_t>(m >> 32));
        }
        static Big make(std::vector<uint32_t> m, bool neg)
        {
            while (!m.empty() && !m.back())
                m.pop_back();
            Big b;
            b.mag_ = std::move(m);
            b.neg_ = neg && !b.mag_.empty();
            return b;
        }
        static int compare_mag(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b)
        {
            if (a.size() != b.size())
                return a.size() < b.size() ? -1 : 1;
            for (size_t i = a.size(); i-- > 0;)
                if (a[i] != b[i])
                    return a[i] < b[i] ? -1 : 1;
            return 0;
        }
        static std::vector<uint32_t> add_mag(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b)
        {
            std::vector<uint32_t> r(std::max(a.size(), b.size()) + 1, 0);
            uint64_t carry = 0;
            for (size_t i = 0; i < r.size(); ++i)
            {
                const uint64_t t = (i < a.size() ? a[i] : 0) + uint64_t{i < b.size() ? b[i] : 0} + carry;
                r[i] = static_cast<uint32_t>(t);
                carry = t >> 32;
            }
            return r;
        }
        /// a - b, |a| >= |b|.
        static std::vector<uint32_t> sub_mag(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b)
        {
            std::vector<uint32_t> r(a.size(), 0);
            int64_t borrow = 0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                int64_t t = int64_t{a[i]} - (i < b.size() ? b[i] : 0) - borrow;
                borrow = t < 0;
                if (t < 0)
                    t += int64_t{1} << 32;
                r[i] = static_cast<uint32_t>(t);
            }
            return r;
        }
        static std::vector<uint32_t> shr_mag(const std::vector<uint32_t> &a, unsigned n)
        {
            const size_t skip = n / 32;
            if (skip >= a.size())
                return {};
            const unsigned s = n % 32;
            std::vector<uint32_t> r(a.size() - skip, 0);
            for (size_t i = 0; i < r.size(); ++i)
            {
                const uint64_t lo = a[i + skip], hi = i + skip + 1 < a.size() ? a[i + skip + 1] : 0;
                r[i] = static_cast<uint32_t>(((hi << 32) | lo) >> s);
            }
            return r;
        }
        /// Long division of magnitudes, a bit at a time (they are a few hundred bits).
        static void divmod_mag(const std::vector<uint32_t> &a, const std::vector<uint32_t> &b,
                               std::vector<uint32_t> &q, std::vector<uint32_t> &r)
        {
            q.assign(a.size(), 0);
            Big rem, div = make(b, false);
            for (size_t i = a.size() * 32; i-- > 0;)
            {
                rem = rem << 1;
                if (a[i / 32] >> (i % 32) & 1)
                    rem += Big(1);
                if (compare_mag(rem.mag_, div.mag_) >= 0)
                {
                    rem = rem - div;
                    q[i / 32] |= uint32_t{1} << (i % 32);
                }
            }
            r = rem.mag_;
        }
    };

    /// An exact fraction n / d, d > 0, not reduced: what ref's Fractions are, by value.
    struct Q
    {
        Big n{0};
        Big d{1};

        Q() = default;
        Q(Big num, Big den = Big(1)) : n(std::move(num)), d(std::move(den)) // NOLINT: a whole number is a Q
        {
            if (d.negative()) // in place: GCC 14 under C++20 misreads a copy here as out of bounds (ooe-6502 issue 123)
            {
                n.negate();
                d.negate();
            }
        }
        /// m x 2^e
        static Q dyadic(const Big &m, int e) { return e >= 0 ? Q(m << static_cast<unsigned>(e)) : Q(m, Big::pow2(static_cast<unsigned>(-e))); }

        bool zero() const { return n.zero(); }
        int sign() const { return n.sign(); }
        Q operator-() const { return Q(-n, d); }
        Q abs() const { return Q(n.abs(), d); }
        friend Q operator+(const Q &a, const Q &b) { return a.d == b.d ? Q(a.n + b.n, a.d) : Q(a.n * b.d + b.n * a.d, a.d * b.d); }
        friend Q operator-(const Q &a, const Q &b) { return a + (-b); }
        friend Q operator*(const Q &a, const Q &b) { return Q(a.n * b.n, a.d * b.d); }
        /// b not 0.
        friend Q operator/(const Q &a, const Q &b) { return Q(a.n * b.d, a.d * b.n); }
        friend int compare(const Q &a, const Q &b) { return compare(a.n * b.d, b.n * a.d); }
        friend bool operator==(const Q &a, const Q &b) { return compare(a, b) == 0; }
        friend bool operator!=(const Q &a, const Q &b) { return compare(a, b) != 0; }
        friend bool operator<(const Q &a, const Q &b) { return compare(a, b) < 0; }
        friend bool operator>(const Q &a, const Q &b) { return compare(a, b) > 0; }
        friend bool operator<=(const Q &a, const Q &b) { return compare(a, b) <= 0; }
        friend bool operator>=(const Q &a, const Q &b) { return compare(a, b) >= 0; }
        /// Times 2^e.
        Q scaled(int e) const { return e >= 0 ? Q(n << static_cast<unsigned>(e), d) : Q(n, d << static_cast<unsigned>(-e)); }
        /// floor(n / d)
        Big floor() const { return floordiv(n, d); }
        /// floor(log2(|this|)) of a value not 0, exactly.
        int floor_log2() const
        {
            const Big a = n.abs();
            const int k = static_cast<int>(a.bit_length()) - static_cast<int>(d.bit_length());
            const bool at_least = k >= 0 ? a >= (d << static_cast<unsigned>(k)) : (a << static_cast<unsigned>(-k)) >= d;
            return at_least ? k : k - 1;
        }
    };

    /// A register's value, exactly.
    Q to_q(Value v);
    /// `v` rounded once to `bits` significant bits (a half to even, or away from 0 with `away`), then held to MBF's
    /// range: +-max with OVF past it, 0 with UNF below it (ref.exact's fit()).
    Value fit(const Q &v, unsigned bits, bool away, uint8_t &err);
    /// floor(sqrt(n)), n >= 0.
    Big isqrt(const Big &n);
} // namespace ooe::emu::ooap
