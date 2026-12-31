/**
 * @file ooap_lanes.cpp
 * @brief The OO-AP's integer rules and its lane unit (ooap_lanes.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "ooap_lanes.h"

#include "ooap_math.h"

namespace ooe::emu::ooap
{
    namespace
    {
        // ref.jobs' operation numbers the unit takes (contracts/host.md, "Job operations", host 0.4)
        constexpr uint8_t VCOPY = 0x01, VFILL = 0x02, VADD = 0x10, VSUB = 0x11, VMUL = 0x12, VSCALE = 0x14,
                          SAXPY = 0x15, VLERP = 0x16, VCLAMP = 0x17, VABS = 0x19, VNEG = 0x1A, VMIN2 = 0x1B,
                          VMAX2 = 0x1C, VAVG = 0x1D, VSUM = 0x20, VDOT = 0x21, VMAX = 0x22, VMIN = 0x23, VCMP = 0x28,
                          VSEL = 0x29, VSHL = 0x38, VSAR = 0x39, VSHR = 0x3A, VAND = 0x3B, VOR = 0x3C, VXOR = 0x3D,
                          VRAMP = 0x41, VRAND = 0x45;
        constexpr uint8_t ACC = 0x02, SAT = 0x08, UNSIGNED = 0x10;

        uint8_t format_of(unsigned width, bool fixed)
        {
            return fixed ? FIXED : width == 8 ? INT8 : width == 16 ? INT16 : INT32;
        }
        int64_t lane(uint64_t slot, unsigned width, unsigned i, bool uns)
        {
            const uint64_t mask = width == 64 ? ~uint64_t{0} : (uint64_t{1} << width) - 1;
            const uint64_t v = slot >> (width * i) & mask;
            if (!uns && (v >> (width - 1)) & 1)
                return static_cast<int64_t>(v) - (int64_t{1} << width);
            return static_cast<int64_t>(v);
        }
        int sign(Int128 c) { return (c > 0) - (c < 0); }
        /// A shift's amount past any lane's bits shifts every bit out: 64 says so without overflowing a shift.
        unsigned amount_of(int64_t n) { return n >= 64 || n < 0 ? 64u : static_cast<unsigned>(n); }
    } // namespace

    // ---- the integer rules -----------------------------------------------------------------------------------

    namespace ints
    {
        unsigned bytes_of(uint8_t fmt) { return fmt == INT8 ? 1 : fmt == INT16 ? 2 : 4; }

        void range(uint8_t fmt, bool uns, int64_t &lo, int64_t &hi)
        {
            const unsigned n = 8 * bytes_of(fmt);
            if (uns && fmt != FIXED)
            {
                lo = 0;
                hi = (int64_t{1} << n) - 1;
                return;
            }
            lo = -(int64_t{1} << (n - 1));
            hi = (int64_t{1} << (n - 1)) - 1;
        }

        int64_t fit(Int128 n, uint8_t fmt, bool uns, bool sat, uint8_t &flags)
        {
            int64_t lo = 0, hi = 0;
            range(fmt, uns, lo, hi);
            if (n >= lo && n <= hi)
                return static_cast<int64_t>(n);
            if (sat)
            {
                flags |= OVF;
                return n < lo ? lo : hi;
            }
            const unsigned bits = 8 * bytes_of(fmt);
            const uint64_t low = static_cast<uint64_t>(n) & ((uint64_t{1} << bits) - 1);
            return low > static_cast<uint64_t>(hi) ? static_cast<int64_t>(low) - (int64_t{1} << bits)
                                                   : static_cast<int64_t>(low);
        }

        Int128 scale(Int128 p, uint8_t fmt, uint16_t param)
        {
            if (fmt == FIXED)
                return p >> 16;
            const unsigned sh = param & 0x1F;
            if (sh)
            {
                if (param & 0x20)
                    p += Int128{1} << (sh - 1);
                p >>= sh;
            }
            return p;
        }

        int64_t mul(int64_t a, int64_t b, uint8_t fmt, bool uns, bool sat, uint16_t param, uint8_t &flags)
        {
            return fit(scale(Int128{a} * b, fmt, param), fmt, uns, sat, flags);
        }

        int64_t div(int64_t a, int64_t b, uint8_t fmt, bool uns, bool sat, uint8_t &flags)
        {
            if (fmt == FIXED)
                return static_cast<int32_t>(
                    fixed_div(static_cast<uint32_t>(a), static_cast<uint32_t>(b), flags));
            int64_t lo = 0, hi = 0;
            range(fmt, uns, lo, hi);
            if (!b)
            {
                flags |= DZ;
                return a > 0 ? hi : a < 0 ? lo : 0;
            }
            return fit(Int128{a} / b, fmt, uns, sat, flags); // C's division: toward 0
        }

        int64_t from_bytes(const uint8_t *p, uint8_t fmt, bool uns)
        {
            const unsigned n = bytes_of(fmt);
            uint64_t v = 0;
            for (unsigned i = 0; i < n; ++i)
                v |= uint64_t{p[i]} << (8 * i);
            return lane(v, 8 * n, 0, uns && fmt != FIXED);
        }

        void to_bytes(int64_t n, uint8_t fmt, uint8_t *p)
        {
            for (unsigned i = 0; i < bytes_of(fmt); ++i)
                p[i] = static_cast<uint8_t>(static_cast<uint64_t>(n) >> (8 * i));
        }

        uint32_t xorshift32(uint32_t s)
        {
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            return s;
        }
    } // namespace ints

    // ---- the lane unit ---------------------------------------------------------------------------------------

    namespace lanes
    {
        bool run(uint8_t op, unsigned width, uint64_t a, uint64_t b, uint8_t flags, uint16_t param,
                 const std::vector<int64_t> &regs, bool fixed, uint32_t index, Result &out)
        {
            const bool uns = flags & UNSIGNED, sat = flags & SAT;
            const uint8_t fmt = format_of(width, fixed);
            const unsigned n = 64 / width;
            const uint64_t mask = (width == 64 ? ~uint64_t{0} : (uint64_t{1} << width) - 1);
            const auto reg = [&](size_t k) { return k < regs.size() ? regs[k] : int64_t{0}; };
            out = {};
            uint32_t state = static_cast<uint32_t>(reg(0));
            for (unsigned i = 0; i < n; ++i)
            {
                const int64_t p = lane(a, width, i, uns), q = lane(b, width, i, uns);
                uint8_t f = 0;
                int64_t r = 0;
                switch (op)
                {
                case VCOPY: r = p; break;
                case VFILL: r = reg(0); break;
                case VADD: r = ints::fit(Int128{p} + q, fmt, uns, sat, f); break;
                case VSUB: r = ints::fit(Int128{p} - q, fmt, uns, sat, f); break;
                case VNEG: r = ints::fit(-Int128{p}, fmt, uns, sat, f); break;
                case VABS: r = ints::fit(p < 0 ? -Int128{p} : Int128{p}, fmt, uns, sat, f); break;
                case VMIN2: r = q < p ? q : p; break;
                case VMAX2: r = q > p ? q : p; break;
                case VAVG: r = static_cast<int64_t>((Int128{p} + q) >> 1); break;
                case VCMP:
                {
                    const int c = sign(Int128{p} - q);
                    const unsigned low = param & 0xFF;
                    const bool set = low == 1 ? c < 0 : low == 2 ? c <= 0 : low == 3 ? c == 0 : c != 0;
                    r = low == 0 ? c : set ? -1 : 0;
                    if (fixed && low == 0)
                        r *= 65536; // -1.0, 0 or 1.0; a mask stays all ones or 0
                    break;
                }
                case VSEL: r = q ? p : reg(0); break;
                case VSHL:
                case VSAR:
                case VSHR:
                {
                    // by PARAM's low byte, or with B's slot (a job's B handle, a DOP's second source) B's lane, unsigned
                    const unsigned by = amount_of(b ? static_cast<int64_t>(static_cast<uint64_t>(q) & mask) : param & 0xFF);
                    if (op == VSHL)
                        r = p && by >= 64 ? ints::fit(p < 0 ? -(Int128{1} << 100) : Int128{1} << 100, fmt, uns, sat, f)
                                          : ints::fit(Int128{p} << by, fmt, uns, sat, f);
                    else if (op == VSAR)
                        r = p >> (by > 63 ? 63 : by);
                    else
                    {
                        uint8_t none = 0;
                        const uint64_t bits = static_cast<uint64_t>(p) & mask;
                        r = ints::fit(by >= 64 ? 0 : Int128{bits >> by}, fmt, uns, false, none);
                    }
                    break;
                }
                case VAND:
                case VOR:
                case VXOR:
                {
                    uint8_t none = 0;
                    r = ints::fit(op == VAND ? p & q : op == VOR ? p | q : p ^ q, fmt, uns, false, none);
                    break;
                }
                case VMUL: r = ints::mul(p, q, fmt, uns, sat, param, f); break;
                case VSCALE: r = ints::mul(reg(0), p, fmt, uns, sat, param, f); break;
                case SAXPY:
                    if (flags & ACC) // one multiply-accumulate: one rounding
                        r = ints::fit(ints::scale(Int128{reg(0)} * p, fmt, param) + q, fmt, uns, sat, f);
                    else
                        r = ints::fit(Int128{ints::mul(reg(0), p, fmt, uns, sat, param, f)} + q, fmt, uns, sat, f);
                    break;
                case VLERP:
                    r = ints::fit(p + ints::scale(Int128{reg(0)} * (Int128{q} - p), fmt, param), fmt, uns, sat, f);
                    break;
                case VCLAMP: r = p < reg(0) ? reg(0) : p > reg(1) ? reg(1) : p; break;
                case VRAMP: r = ints::fit(Int128{reg(0)} + Int128{index + i} * reg(1), fmt, uns, sat, f); break;
                case VRAND:
                    state = ints::xorshift32(state);
                    r = state;
                    break;
                default:
                    return false;
                }
                out.slot |= (static_cast<uint64_t>(r) & mask) << (width * i);
                if (f)
                {
                    out.flags |= f;
                    out.flagged = static_cast<uint8_t>(out.flagged | 1u << i);
                    if (out.first < 0)
                        out.first = static_cast<int>(i);
                }
            }
            out.state = state;
            return true;
        }

        bool reduce(uint8_t op, unsigned width, const std::vector<uint64_t> &slots, uint8_t flags, uint16_t param,
                    bool fixed, const std::vector<uint64_t> &b_slots, Reduced &out)
        {
            const bool uns = flags & UNSIGNED, sat = flags & SAT;
            const uint8_t fmt = format_of(width, fixed);
            const unsigned n = 64 / width;
            out = {};
            if (op == VSUM || op == VDOT)
            {
                Int128 t = 0;
                for (size_t s = 0; s < slots.size(); ++s)
                    for (unsigned i = 0; i < n; ++i)
                    {
                        const Int128 p = lane(slots[s], width, i, uns);
                        if (op == VSUM)
                            t += p;
                        else
                        {
                            const Int128 prod = p * lane(s < b_slots.size() ? b_slots[s] : 0, width, i, uns);
                            t += fixed ? prod >> 16 : prod;
                        }
                    }
                if (op == VDOT && !fixed)
                    t = ints::scale(t, INT32, param);
                out.value = ints::fit(t, fmt, uns, sat, out.flags);
                return true;
            }
            if (op != VMAX && op != VMIN)
                return false;
            for (size_t s = 0; s < slots.size(); ++s)
                for (unsigned i = 0; i < n; ++i)
                {
                    const int64_t v = lane(slots[s], width, i, uns);
                    const int64_t e = static_cast<int64_t>(s * n + i);
                    if (out.element < 0 || (op == VMAX ? v > out.value : v < out.value))
                    {
                        out.value = v;
                        out.element = e;
                    }
                }
            return true;
        }
    } // namespace lanes
} // namespace ooe::emu::ooap
