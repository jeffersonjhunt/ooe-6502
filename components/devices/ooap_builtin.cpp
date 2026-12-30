/**
 * @file ooap_builtin.cpp
 * @brief The OO-AP's built-in job operations, element by element (ooap_job.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's ref.jobs (ooap-0.7; its contracts/host.md, "JOB", host 0.4, and docs/ref.md, "Jobs") says how every build
 * runs a job, and its vectors' set `job` (0.3) holds this to it byte for byte: the checks first, with nothing written
 * if one fails; then the elements one at a time, row by row and in index order within a row, each result written
 * before the next element is read. On the MBF and IEEE formats an element is loaded as FLD loads, made by the scalar
 * unit's own steps in the job's mode and stored as FST stores; on INT8, INT16, INT32 and FIXED it is exact integer
 * arithmetic by contract (a)'s "Integer arithmetic" (ooap_lanes.h's `ints`). So a float reduction's sum is the one
 * its order makes, and a result that overlaps its operand reads what the elements before it wrote.
 *
 * An operand's element is its width (WIDTHS: a slot, or 4, 2 or 1 bytes), element i at byte i x width of its handle;
 * a row is COUNT elements by the stride, and each row starts its pitch on from the last; a circular operand wraps at
 * its handle's end, and a bit-reversed one reverses the low bits (PARAM's high byte) of the element's index in its row.
 */

#include "ooap_job.h"

#include "ooap_lanes.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace ooe::emu::ooap
{
    namespace
    {
        enum JobOp : uint8_t
        {
            VCOPY = 0x01,
            VFILL = 0x02,
            VCONV = 0x03,
            VADD = 0x10,
            VSUB = 0x11,
            VMUL = 0x12,
            VDIV = 0x13,
            VSCALE = 0x14,
            SAXPY = 0x15,
            VLERP = 0x16,
            VCLAMP = 0x17,
            VFXRECIP = 0x18,
            VABS = 0x19,
            VNEG = 0x1A,
            VMIN2 = 0x1B,
            VMAX2 = 0x1C,
            VAVG = 0x1D,
            VSUM = 0x20,
            VDOT = 0x21,
            VMAX = 0x22,
            VMIN = 0x23,
            VGATHER = 0x24,
            VSCATTER = 0x25,
            VSCAN = 0x26,
            VHIST = 0x27,
            VCMP = 0x28,
            VSEL = 0x29,
            VCOMPRESS = 0x2A,
            VEXPAND = 0x2B,
            VCOUNT = 0x2C,
            VSQRT = 0x30,
            VSIN = 0x31,
            VCOS = 0x32,
            VEXP = 0x33,
            VLN = 0x34,
            VATAN2 = 0x35,
            VSHL = 0x38,
            VSAR = 0x39,
            VSHR = 0x3A,
            VAND = 0x3B,
            VOR = 0x3C,
            VXOR = 0x3D,
            VPOLY = 0x40,
            VRAMP = 0x41,
            VFIR = 0x42,
            VBIQUAD = 0x43,
            VCROSS = 0x44,
            VRAND = 0x45,
            MATMUL = 0x50,
            MAT4 = 0x51,
            FFTPASS = 0x60,
            BITREV = 0x61,
            FTOA = 0x70,
            ATOF = 0x71,
            SYNC = 0x7F,
        };
        constexpr uint8_t ACC = 0x02, COMPLEX = 0x04, SAT = 0x08, UNSIGNED = 0x10;
        constexpr uint8_t FLAG_BITS = ACC | COMPLEX | SAT | UNSIGNED;
        constexpr unsigned LINEAR = 0, CIRCULAR = 1, BITREVERSED = 2;
        constexpr uint32_t MAX_ELEMENTS = 65535; // COUNT x ROWS: the REPLY's 2-byte counts hold them
        constexpr uint8_t E_HANDLE = 3, E_RANGE = 13; // the device protocol's
        constexpr uint8_t E_OVF = 0x40, E_UNF = 0x41, E_DZ = 0x42, E_OPERR = 0x43, E_BADJOB = 0x44;
        constexpr uint8_t EXC = OVF | UNF | DZ | OPERR;
        constexpr int64_t TEXT_BYTES = 32;
        constexpr unsigned FORMAT_BYTES[FORMATS] = {5, 4, 1, 2, 4, 4, 4, 8};
        constexpr unsigned A = 0, B = 1, D = 2;

        bool is_int(uint8_t fmt) { return fmt == INT8 || fmt == INT16 || fmt == INT32 || fmt == FIXED; }
        bool is_ints(uint8_t fmt) { return fmt == INT8 || fmt == INT16 || fmt == INT32; } // UNSIGNED's

        /// What an operation takes (ref.jobs' SHAPES): its operands (A B D as bits 0-2); the registers from R[s] it
        /// uses; whether it takes COMPLEX and ACC; whether FMT is its elements' format; float alone; integers alone.
        struct Shape
        {
            bool known{false};
            uint8_t operands{0};
            unsigned regs{0};
            bool complex{false}, acc{false}, fmt{true}, float_only{false}, int_only{false};
        };
        constexpr uint8_t OA = 1, OB = 2, OD = 4;

        Shape shape_of(uint8_t op)
        {
            const auto s = [](uint8_t operands, unsigned regs = 0, bool cplx = false, bool acc = false,
                              bool fmt = true, bool float_only = false, bool int_only = false) {
                return Shape{true, operands, regs, cplx, acc, fmt, float_only, int_only};
            };
            switch (op)
            {
            case VCOPY: return s(OA | OD, 0, true, true);
            case VFILL: return s(OD, 1, true);
            case VCONV: return s(OA | OD, 0, true, true, false);
            case VADD:
            case VSUB:
            case VMUL: return s(OA | OB | OD, 0, true, true);
            case VDIV: return s(OA | OB | OD, 0, false, true);
            case VSCALE: return s(OA | OD, 1, true);
            case SAXPY:
            case VLERP: return s(OA | OB | OD, 1, true);
            case VCLAMP: return s(OA | OD, 2);
            case VFXRECIP: return s(OA | OD, 0, false, false, false);
            case VSUM: return s(OA, 1, true, true);
            case VDOT: return s(OA | OB, 1, true, true);
            case VMAX:
            case VMIN: return s(OA, 2);
            case VGATHER: return s(OA | OB | OD);
            case VSQRT:
            case VSIN:
            case VCOS:
            case VEXP:
            case VLN: return s(OA | OD, 0, false, true, true, true);
            case VATAN2: return s(OA | OB | OD, 0, false, false, true, true);
            case VPOLY: return s(OA | OB | OD, 0, false, true, true, true);
            case MATMUL:
            case MAT4: return s(OA | OB | OD);
            case FFTPASS: return s(OA | OB | OD, 0, true, false, true, true);
            case BITREV: return s(OA | OD, 0, true);
            case FTOA: return s(OD, 1, false, false, false);
            case ATOF: return s(OA, 1, false, false, false);
            case SYNC: return s(0, 0, false, false, false);
            case VABS:
            case VNEG: return s(OA | OD);
            case VMIN2:
            case VMAX2:
            case VAVG:
            case VSCATTER: return s(OA | OB | OD);
            case VSCAN: return s(OA | OD);
            case VHIST: return s(OA | OB | OD, 0, false, true);
            case VCMP: return s(OA | OB | OD);
            case VSEL:
            case VCOMPRESS: return s(OA | OB | OD, 1);
            case VEXPAND: return s(OA | OB | OD);
            case VCOUNT: return s(OA, 1);
            case VSHL:
            case VSAR:
            case VSHR:
            case VAND:
            case VOR:
            case VXOR: return s(OA | OB | OD, 0, false, false, true, false, true);
            case VRAMP: return s(OD, 2);
            case VFIR: return s(OA | OB | OD);
            case VBIQUAD: return s(OA | OB | OD, 4, false, false, true, true);
            case VCROSS: return s(OA | OB | OD);
            case VRAND: return s(OD, 1, false, false, true, false, true);
            default: return {};
            }
        }

        bool shift_op(uint8_t op) { return op == VSHL || op == VSAR || op == VSHR; }
        bool indexed(uint8_t op) { return op == VGATHER || op == VSCATTER || op == VHIST; }
        bool int_multiply(uint8_t op) { return op == VMUL || op == VSCALE || op == SAXPY || op == VLERP || op == VDOT; }
        bool whole_param(uint8_t op) { return op == MATMUL || op == VPOLY || op == VFIR; }

        /// The operands the job uses: its shape's, less VHIST's B without ACC and a shift's B with handle 0.
        uint8_t used_of(const Job &j)
        {
            uint8_t used = shape_of(j.op).operands;
            if ((j.op == VHIST && !(j.flags & ACC)) || (shift_op(j.op) && !j.opd[B].handle))
                used = static_cast<uint8_t>(used & ~OB);
            return used;
        }

        /// The format each used operand's elements hold; `none` where FMT isn't the operation's.
        struct Formats
        {
            uint8_t f[3]{0, 0, 0};
            uint8_t has{0}; ///< the operands that have one
        };
        Formats formats_of(const Job &j)
        {
            Formats out;
            const uint8_t used = used_of(j);
            const Shape sh = shape_of(j.op);
            for (unsigned o = 0; o < 3; ++o)
                if (used & (1u << o))
                {
                    out.f[o] = j.fmt;
                    out.has = static_cast<uint8_t>(out.has | 1u << o);
                }
            if (j.op == VCONV)
            {
                out.f[A] = j.param & 0x0F;
                out.f[D] = j.param >> 4 & 0x0F;
            }
            else if (indexed(j.op))
                out.f[A] = j.param & 0x0F;
            else if (j.op == VFXRECIP)
            {
                out.f[A] = out.f[D] = FIXED;
                out.has = OA | OD;
            }
            else if (!sh.fmt)
                out.has = 0;
            return out;
        }

        bool integer_job(const Job &j) { return shape_of(j.op).fmt && is_int(j.fmt); }

        int log2_exact(uint32_t n)
        {
            if (!n || (n & (n - 1)))
                return -1;
            int k = 0;
            while (n >>= 1)
                ++k;
            return k;
        }

        int64_t reverse_bits(int64_t k, unsigned bits)
        {
            if (!bits)
                return k;
            const int64_t low = k & ((int64_t{1} << bits) - 1);
            int64_t r = 0;
            for (unsigned b = 0; b < bits; ++b)
                r |= ((low >> b) & 1) << (bits - 1 - b);
            return (k >> bits << bits) | r;
        }

        bool bad_job(const Job &j)
        {
            const Shape sh = shape_of(j.op);
            const bool cplx = j.flags & COMPLEX, acc = j.flags & ACC, sat = j.flags & SAT, uns = j.flags & UNSIGNED;
            if ((j.flags & ~FLAG_BITS) || (j.widths >> 6) || (j.modes >> 6) || j.reserved || j.count == 0)
                return true;
            if (job_elements(j) > MAX_ELEMENTS)
                return true;
            const uint8_t used = used_of(j);
            for (unsigned o = 0; o < 3; ++o)
                if ((used & (1u << o)) && j.mode(o) == 3)
                    return true;
            const unsigned idx_operand = j.op == VGATHER ? B : D;
            if (indexed(j.op) && (used & (1u << idx_operand)) && j.mode(idx_operand) == CIRCULAR)
                return true; // an indexed operand isn't circular (ooap issue 46)
            const Formats fm = formats_of(j);
            bool any_int = false, any_ints = false;
            for (unsigned o = 0; o < 3; ++o)
            {
                if (!(fm.has & (1u << o)))
                    continue;
                if (fm.f[o] >= FORMATS || FORMAT_BYTES[fm.f[o]] > j.width(o))
                    return true;
                any_int = any_int || is_int(fm.f[o]);
                any_ints = any_ints || is_ints(fm.f[o]);
            }
            const bool integer = integer_job(j);
            if ((cplx && !sh.complex) || (cplx && integer && (j.op == VMUL || j.op == VDOT)))
                return true;
            if (acc && !(sh.acc || (j.op == SAXPY && integer)))
                return true;
            if ((integer && sh.float_only) || (sh.int_only && !integer))
                return true;
            if ((sat && !any_int) || (uns && !any_ints))
                return true;
            unsigned regs = sh.regs ? sh.regs : (acc && j.op != VHIST ? 1 : 0);
            if (cplx && (j.op == VFILL || j.op == VSUM || j.op == VDOT || (acc && j.op != SAXPY)))
                regs = 2; // a pair in R[s] and R[s+1]
            if (regs && j.scalar + regs > 8)
                return true;
            // PARAM's high byte: a bit-reversed unit's bits where MODES names one, else 0, but where PARAM is all 16
            bool rev = false, rev_b = false;
            for (unsigned o = 0; o < 3; ++o)
                if ((used & (1u << o)) && j.mode(o) == BITREVERSED)
                {
                    rev = true;
                    rev_b = rev_b || o == B;
                }
            if (rev)
            {
                const unsigned b = j.param >> 8;
                const bool no_b = j.op == VGATHER || j.op == FFTPASS || j.op == MAT4 || j.op == VBIQUAD;
                if (whole_param(j.op) || j.op == FTOA || j.op == ATOF || (no_b && rev_b))
                    return true;
                if (b < 1 || b > 20 || j.count % (1u << b))
                    return true;
            }
            else if (!whole_param(j.op) && (j.param >> 8))
                return true;
            const unsigned low = j.param & 0xFF;
            if (integer && int_multiply(j.op) && (j.fmt == FIXED ? low : low >> 6))
                return true;
            if (indexed(j.op) && (low >> 4))
                return true;
            if ((j.op == VCMP && low > 4) || (shift_op(j.op) && j.opd[B].handle && low))
                return true;
            if (j.op == VFIR && j.param == 0)
                return true;
            if (j.op == FFTPASS || j.op == BITREV)
            {
                const int n = log2_exact(j.count);
                if (n < 0 || (j.op == FFTPASS && (n == 0 || static_cast<int>(low) >= n)))
                    return true;
            }
            if (j.op == MATMUL && j.param == 0)
                return true;
            if (j.op == FTOA || j.op == ATOF)
            {
                if (j.count != 1 || j.rows > 1)
                    return true;
                for (unsigned o = 0; o < 3; ++o)
                    if ((used & (1u << o)) && j.mode(o))
                        return true;
            }
            return false;
        }

        /// An address unit as a job sets it (ref.jobs' Unit): an element's width in bytes, its mode and a
        /// bit-reversed unit's bits, and `w`, an element's width in indices (2 for a pair, 4 for MAT4's vector).
        struct Unit
        {
            uint16_t handle{0};
            int64_t start{0}, stride{0}, pitch{0};
            unsigned width{8}, mode{LINEAR}, bits{0};
            int64_t w{1}, size{0};
            Span span{};
            int64_t index(int64_t row, int64_t k, int64_t part = 0) const
            {
                if (mode == BITREVERSED)
                    k = reverse_bits(k, bits);
                const int64_t i = start + (row * pitch + k * stride) * w + part;
                if (mode == CIRCULAR && size)
                {
                    const int64_t r = i % size;
                    return r < 0 ? r + size : r;
                }
                return i;
            }
            int64_t linear(int64_t row, int64_t k) const { return start + (row * pitch + k * stride) * w; }
            uint8_t *at(int64_t i) const { return span.data + i * width; }
        };

        /// Each used operand's Unit and the part the range check covers.
        struct Units
        {
            Unit u[3];
            int64_t rows[3]{}, n[3]{};
            uint8_t used{0};
        };
        Units units_of(const Job &j, const Memory &mem)
        {
            Units out;
            out.used = used_of(j);
            const int64_t rows = std::max<int64_t>(j.rows, 1);
            const int64_t w = (j.flags & COMPLEX) || j.op == FFTPASS ? 2 : 1;
            for (unsigned o = 0; o < 3; ++o)
            {
                if (!(out.used & (1u << o)))
                    continue;
                Unit &u = out.u[o];
                u.handle = j.opd[o].handle;
                u.start = j.opd[o].first;
                u.stride = j.opd[o].stride;
                u.pitch = j.opd[o].pitch;
                u.width = j.width(o);
                u.mode = j.mode(o);
                u.bits = j.param >> 8;
                u.w = w;
                if (u.handle && mem(u.handle, u.span))
                    u.size = u.span.size / u.width;
                out.rows[o] = rows;
                out.n[o] = j.count;
            }
            switch (j.op)
            {
            case VATAN2:
                out.u[A].w = out.u[B].w = 1;
                out.u[D].w = 2;
                break;
            case FFTPASS: out.n[B] = j.count / 2; break;
            case VPOLY: out.n[B] = int64_t{j.param} + 1; break;
            case VGATHER: out.n[B] = 1; break; // each lookup is checked as it is made
            case VSCATTER:
            case VHIST: out.n[D] = 1; break;
            case VFIR: // each result reads PARAM of A's from its own; one row of taps
                out.n[A] = int64_t{j.count} + j.param - 1;
                out.rows[B] = 1;
                out.n[B] = j.param;
                break;
            case VBIQUAD:
                out.rows[B] = 1;
                out.n[B] = 5;
                break;
            case VCROSS:
                out.u[A].w = out.u[B].w = 2;
                out.u[D].w = 1;
                break;
            case MATMUL: // A m x n, B n x p, D m x p: ROWS m, PARAM n, COUNT p
                out.rows[A] = rows;
                out.n[A] = j.param;
                out.rows[B] = j.param;
                out.n[B] = j.count;
                out.rows[D] = rows;
                out.n[D] = j.count;
                break;
            case MAT4:
                out.u[A].w = out.u[D].w = 4;
                out.u[B].w = 1;
                out.n[B] = 16;
                break;
            default: break;
            }
            return out;
        }

        uint8_t check(const Job &j, const Memory &mem, Units &us)
        {
            if (!shape_of(j.op).known || bad_job(j))
                return E_BADJOB;
            us = units_of(j, mem);
            for (unsigned o = 0; o < 3; ++o)
                if ((us.used & (1u << o)) && !us.u[o].span.data)
                    return E_HANDLE;
            for (unsigned o = 0; o < 3; ++o)
            {
                if (!(us.used & (1u << o)))
                    continue;
                const Unit &u = us.u[o];
                if (j.op == FTOA || j.op == ATOF)
                {
                    if (u.start * u.width + TEXT_BYTES > int64_t{u.span.size})
                        return E_RANGE;
                    continue;
                }
                if (u.mode == CIRCULAR)
                {
                    if (!u.size)
                        return E_RANGE;
                    continue; // it never runs past its handle
                }
                int64_t lo = INT64_MAX, hi = INT64_MIN;
                for (const int64_t r : {int64_t{0}, us.rows[o] - 1})
                    for (const int64_t k : {int64_t{0}, us.n[o] - 1})
                    {
                        const int64_t e = u.linear(r, k);
                        lo = std::min(lo, e);
                        hi = std::max(hi, e);
                    }
                if (lo < 0 || hi + u.w > u.size)
                    return E_RANGE;
            }
            return 0;
        }

        Value whole(int64_t n)
        {
            uint8_t none = 0;
            return from_integer(n, 0, Mode{}, none); // exact: |n| below 2^32
        }
        constexpr Value HALF{false, 128, 0x80000000u};

        int sign_of(int c) { return (c > 0) - (c < 0); }

        /// A job running: its memory, the registers, the mode taken at its start, its first exception.
        class Machine
        {
        public:
            Machine(const Job &job, Mode m, std::array<Value, 8> &regs, Units &us)
                : j(job), mode(m), r(regs), u(us.u), uns((job.flags & UNSIGNED) != 0), sat((job.flags & SAT) != 0)
            {
            }

            const Job &j;
            Mode mode;
            std::array<Value, 8> &r;
            Unit *u;
            bool uns, sat;
            uint8_t status{0};
            uint16_t first{0xFFFF};

            // an element: a float through FLD's and FST's rules; an integer's bits exact
            Value load(uint8_t fmt, const Unit &x, int64_t row, int64_t k, int64_t part, uint8_t &f) const
            {
                Bytes b{};
                std::memcpy(b.data(), x.at(x.index(row, k, part)), FORMAT_BYTES[fmt]);
                return ooap::load(b, fmt, mode, f);
            }
            void store(uint8_t fmt, const Unit &x, int64_t row, int64_t k, Value v, int64_t part, uint8_t &f) const
            {
                Bytes b{};
                ooap::store(v, fmt, mode, b, f);
                std::memcpy(x.at(x.index(row, k, part)), b.data(), FORMAT_BYTES[fmt]);
            }
            int64_t iload(uint8_t fmt, const Unit &x, int64_t row, int64_t k, int64_t part = 0) const
            {
                return ints::from_bytes(x.at(x.index(row, k, part)), fmt, uns);
            }
            void istore(uint8_t fmt, const Unit &x, int64_t row, int64_t k, int64_t n, int64_t part = 0) const
            {
                ints::to_bytes(n, fmt, x.at(x.index(row, k, part)));
            }
            /// A register as an integer job reads it: as FST would store it, truncated, saturated with OPERR.
            int64_t ireg(unsigned s, uint8_t fmt, uint8_t &f) const { return to_int(r[s], fmt, f); }
            int64_t to_int(Value v, uint8_t fmt, uint8_t &f) const
            {
                int64_t lo = 0, hi = 0;
                ints::range(fmt, uns, lo, hi);
                return to_integer(v, fmt == FIXED ? 16 : 0, lo, hi, f);
            }
            /// An integer result into a register, as FLD loads it.
            Value from_int(int64_t n, uint8_t fmt, uint8_t &f) const
            {
                return from_integer(n, fmt == FIXED ? 16 : 0, mode, f);
            }
            int64_t fit(Int128 n, uint8_t fmt, uint8_t &f) const { return ints::fit(n, fmt, uns, sat, f); }

            void note(uint32_t element, uint8_t f)
            {
                if (first != 0xFFFF || !(f & EXC))
                    return;
                first = static_cast<uint16_t>(element);
                status = f & OVF ? E_OVF : f & UNF ? E_UNF : f & DZ ? E_DZ : E_OPERR;
            }
            uint32_t last() const { return job_elements(j) - 1; }
            int64_t rows() const { return std::max<int64_t>(j.rows, 1); }

            Value add(Value a, Value b, uint8_t &f) const { return ooap::add(a, b, mode, f); }
            Value sub(Value a, Value b, uint8_t &f) const { return ooap::subtract(a, b, mode, f); }
            Value mul(Value a, Value b, uint8_t &f) const { return ooap::multiply(a, b, mode, f); }
            Value div(Value a, Value b, uint8_t &f) const { return ooap::divide(a, b, mode, f); }
            void cmul(const Value (&a)[2], const Value (&b)[2], Value (&out)[2], uint8_t &f) const
            {
                const Value p1 = mul(a[0], b[0], f), p2 = mul(a[1], b[1], f), p3 = mul(a[0], b[1], f),
                            p4 = mul(a[1], b[0], f);
                out[0] = sub(p1, p2, f);
                out[1] = add(p3, p4, f);
            }

            /// For the operations that take either: an integer element (as its integer, in `n`) or a float's value.
            struct Elem
            {
                int64_t n{0};
                Value v{};
                bool nonzero() const { return n != 0 || !v.zero(); }
            };
            Elem get(uint8_t fmt, const Unit &x, int64_t row, int64_t k, int64_t part, uint8_t &f) const
            {
                Elem e;
                if (is_int(fmt))
                    e.n = iload(fmt, x, row, k, part);
                else
                    e.v = load(fmt, x, row, k, part, f);
                return e;
            }
            void set(uint8_t fmt, const Unit &x, int64_t row, int64_t k, const Elem &e, int64_t part, uint8_t &f) const
            {
                if (is_int(fmt))
                    istore(fmt, x, row, k, e.n, part);
                else
                    store(fmt, x, row, k, e.v, part, f);
            }
            /// R[s] as the job reads it: an integer job's as FST would store it, a float job's as it is.
            Elem reg(unsigned s, uint8_t fmt, uint8_t &f) const
            {
                Elem e;
                if (is_int(fmt))
                    e.n = ireg(s, fmt, f);
                else
                    e.v = r[s];
                return e;
            }
        };

        // ---- element-wise on the floats ------------------------------------------------------------------------

        void op_map(Machine &m)
        {
            const Job &j = m.j;
            const bool cplx = j.flags & COMPLEX, acc = j.flags & ACC;
            const unsigned s = j.scalar, parts = cplx ? 2 : 1;
            const uint8_t used = used_of(j);
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    Value va[2]{}, vb[2]{}, out[2]{};
                    if (used & OA)
                        for (unsigned p = 0; p < parts; ++p)
                            va[p] = m.load(j.fmt, m.u[A], row, k, p, f);
                    if (used & OB)
                        for (unsigned p = 0; p < parts; ++p)
                            vb[p] = m.load(j.fmt, m.u[B], row, k, p, f);
                    const Value rs = m.r[s];
                    switch (j.op)
                    {
                    case VCOPY:
                        out[0] = va[0];
                        out[1] = va[1];
                        break;
                    case VFILL:
                        out[0] = m.r[s];
                        if (cplx)
                            out[1] = m.r[s + 1];
                        break;
                    case VADD:
                        for (unsigned p = 0; p < parts; ++p)
                            out[p] = m.add(va[p], vb[p], f);
                        break;
                    case VSUB:
                        for (unsigned p = 0; p < parts; ++p)
                            out[p] = m.sub(va[p], vb[p], f);
                        break;
                    case VMUL:
                        if (cplx)
                            m.cmul(va, vb, out, f);
                        else
                            out[0] = m.mul(va[0], vb[0], f);
                        break;
                    case VDIV: out[0] = m.div(va[0], vb[0], f); break;
                    case VSCALE:
                        for (unsigned p = 0; p < parts; ++p)
                            out[p] = m.mul(rs, va[p], f);
                        break;
                    case SAXPY:
                        for (unsigned p = 0; p < parts; ++p)
                            out[p] = m.add(m.mul(rs, va[p], f), vb[p], f);
                        break;
                    case VLERP:
                        for (unsigned p = 0; p < parts; ++p)
                            out[p] = m.add(va[p], m.mul(rs, m.sub(vb[p], va[p], f), f), f);
                        break;
                    case VCLAMP:
                        out[0] = compare(va[0], m.r[s]) < 0       ? m.r[s]
                                 : compare(va[0], m.r[s + 1]) > 0 ? m.r[s + 1]
                                                                  : va[0];
                        break;
                    case VSQRT: out[0] = square_root(va[0], m.mode, f); break;
                    default: // VSIN, VCOS, VEXP, VLN
                    {
                        constexpr uint8_t T[] = {T_FSIN, T_FCOS, T_FEXP, T_FLN};
                        Value second;
                        out[0] = transcendental(T[j.op - VSIN], Value{}, va[0], m.mode, f, second);
                        break;
                    }
                    }
                    for (unsigned p = 0; p < parts; ++p)
                        m.store(j.fmt, m.u[D], row, k, out[p], p, f);
                    if (acc)
                        for (unsigned p = 0; p < parts; ++p)
                            m.r[s + p] = m.add(m.r[s + p], out[p], f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        /// ACC on the integer formats: the results summed exactly from R[s], held to the format once at the end,
        /// into R[s] (and im into R[s+1]) as FLD loads; the end's flags are the last element's.
        void int_acc_end(Machine &m, uint8_t fmt, const Int128 (&sums)[2], unsigned parts)
        {
            uint8_t f = 0;
            for (unsigned p = 0; p < parts; ++p)
            {
                const int64_t start = m.to_int(m.r[m.j.scalar + p], fmt, f);
                const int64_t n = m.fit(Int128{start} + sums[p], fmt, f);
                m.r[m.j.scalar + p] = m.from_int(n, fmt, f);
            }
            m.note(m.last(), f);
        }

        // ---- VCONV: a load in one format and a store in another --------------------------------------------------

        void op_conv(Machine &m)
        {
            const Job &j = m.j;
            const uint8_t fin = j.param & 0x0F, fout = j.param >> 4 & 0x0F;
            const bool cplx = j.flags & COMPLEX, acc = j.flags & ACC;
            const unsigned s = j.scalar, parts = cplx ? 2 : 1;
            Int128 sums[2] = {0, 0};
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    for (unsigned p = 0; p < parts; ++p)
                    {
                        if (is_int(fin) && is_int(fout))
                        {
                            // by value, truncated toward 0: n or n / 65536 into the other's units
                            const int64_t n = m.iload(fin, m.u[A], row, k, p);
                            Int128 t = n;
                            if (fin == FIXED && fout != FIXED)
                                t = n / 65536; // C's division: toward 0
                            else if (fin != FIXED && fout == FIXED)
                                t = Int128{n} * 65536;
                            const int64_t out = m.fit(t, fout, f);
                            m.istore(fout, m.u[D], row, k, out, p);
                            if (acc)
                                sums[p] += out;
                            continue;
                        }
                        Value v;
                        if (is_int(fin))
                            v = m.from_int(m.iload(fin, m.u[A], row, k, p), fin, f);
                        else
                            v = m.load(fin, m.u[A], row, k, p, f);
                        if (is_int(fout))
                        {
                            const int64_t n = m.to_int(v, fout, f);
                            m.istore(fout, m.u[D], row, k, n, p);
                            if (acc)
                                sums[p] += n;
                        }
                        else
                        {
                            m.store(fout, m.u[D], row, k, v, p, f);
                            if (acc)
                                m.r[s + p] = m.add(m.r[s + p], v, f);
                        }
                    }
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
            if (acc && is_int(fout))
                int_acc_end(m, fout, sums, parts);
        }

        // ---- element-wise on the integer formats ---------------------------------------------------------------

        void op_imap(Machine &m)
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt;
            const uint16_t param = j.param;
            const bool cplx = j.flags & COMPLEX, acc = j.flags & ACC;
            const unsigned s = j.scalar, parts = cplx ? 2 : 1;
            const uint8_t used = used_of(j);
            Int128 sums[2] = {0, 0};
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    for (unsigned p = 0; p < parts; ++p)
                    {
                        const int64_t va = used & OA ? m.iload(fmt, m.u[A], row, k, p) : 0;
                        const int64_t vb = used & OB ? m.iload(fmt, m.u[B], row, k, p) : 0;
                        uint8_t fl = 0;
                        int64_t rs = 0;
                        if (j.op == VFILL || j.op == VSCALE || j.op == SAXPY || j.op == VLERP || j.op == VCLAMP)
                            rs = m.ireg(j.op == VFILL ? s + p : s, fmt, fl);
                        int64_t n = 0;
                        switch (j.op)
                        {
                        case VCOPY: n = va; break;
                        case VFILL: n = rs; break;
                        case VADD: n = m.fit(Int128{va} + vb, fmt, fl); break;
                        case VSUB: n = m.fit(Int128{va} - vb, fmt, fl); break;
                        case VMUL: n = ints::mul(va, vb, fmt, m.uns, m.sat, param, fl); break;
                        case VDIV: n = ints::div(va, vb, fmt, m.uns, m.sat, fl); break;
                        case VSCALE: n = ints::mul(rs, va, fmt, m.uns, m.sat, param, fl); break;
                        case SAXPY:
                            if (acc) // one multiply-accumulate: B the accumulator, one rounding
                                n = m.fit(ints::scale(Int128{rs} * va, fmt, param) + vb, fmt, fl);
                            else // the multiply's rounding, then the add's
                                n = m.fit(Int128{ints::mul(rs, va, fmt, m.uns, m.sat, param, fl)} + vb, fmt, fl);
                            break;
                        case VLERP: // fused: B - A and the product exact, one rounding
                            n = m.fit(va + ints::scale(Int128{rs} * (Int128{vb} - va), fmt, param), fmt, fl);
                            break;
                        default: // VCLAMP
                        {
                            const int64_t hi = m.ireg(s + 1, fmt, fl);
                            n = va < rs ? rs : va > hi ? hi : va;
                            break;
                        }
                        }
                        f |= fl;
                        m.istore(fmt, m.u[D], row, k, n, p);
                        if (acc && j.op != SAXPY)
                            sums[p] += n;
                    }
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
            if (acc && j.op != SAXPY)
                int_acc_end(m, fmt, sums, parts);
        }

        // ---- reductions: into R[s], in element order -------------------------------------------------------------

        void op_reduce(Machine &m)
        {
            const Job &j = m.j;
            const bool cplx = j.flags & COMPLEX;
            const unsigned s = j.scalar, parts = cplx ? 2 : 1;
            Value acc[2]{};
            for (unsigned p = 0; p < parts; ++p)
                acc[p] = j.flags & ACC ? m.r[s + p] : Value{};
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    Value va[2]{}, vb[2]{}, term[2]{};
                    for (unsigned p = 0; p < parts; ++p)
                        va[p] = m.load(j.fmt, m.u[A], row, k, p, f);
                    if (j.op == VDOT)
                    {
                        for (unsigned p = 0; p < parts; ++p)
                            vb[p] = m.load(j.fmt, m.u[B], row, k, p, f);
                        if (cplx)
                            m.cmul(va, vb, term, f);
                        else
                            term[0] = m.mul(va[0], vb[0], f);
                    }
                    else
                    {
                        term[0] = va[0];
                        term[1] = va[1];
                    }
                    for (unsigned p = 0; p < parts; ++p)
                        acc[p] = m.add(acc[p], term[p], f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
            for (unsigned p = 0; p < parts; ++p)
                m.r[s + p] = acc[p];
        }

        void op_ireduce(Machine &m)
        {
            const Job &j = m.j;
            const bool cplx = j.flags & COMPLEX;
            const unsigned s = j.scalar, parts = cplx ? 2 : 1;
            const uint8_t fmt = j.fmt;
            Int128 total[2] = {0, 0};
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                    for (unsigned p = 0; p < parts; ++p)
                    {
                        const int64_t va = m.iload(fmt, m.u[A], row, k, p);
                        if (j.op == VDOT)
                        {
                            const Int128 prod = Int128{va} * m.iload(fmt, m.u[B], row, k, p);
                            total[p] += fmt == FIXED ? prod >> 16 : prod;
                        }
                        else
                            total[p] += va;
                    }
            uint8_t f = 0;
            for (unsigned p = 0; p < parts; ++p)
            {
                Int128 t = j.op == VDOT && fmt != FIXED ? ints::scale(total[p], INT32, j.param) : total[p];
                if (j.flags & ACC)
                    t += m.to_int(m.r[s + p], fmt, f);
                const int64_t n = m.fit(t, fmt, f);
                m.r[s + p] = m.from_int(n, fmt, f);
            }
            m.note(m.last(), f);
        }

        void op_extreme(Machine &m)
        {
            const Job &j = m.j;
            const bool integer = integer_job(j);
            bool any = false;
            int64_t best_n = 0;
            Value best_v{};
            uint32_t at = 0;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const uint32_t e = static_cast<uint32_t>(row * j.count + k);
                    uint8_t f = 0;
                    if (integer)
                    {
                        const int64_t v = m.iload(j.fmt, m.u[A], row, k);
                        if (!any || (j.op == VMAX ? v > best_n : v < best_n))
                            best_n = v, at = e;
                    }
                    else
                    {
                        const Value v = m.load(j.fmt, m.u[A], row, k, 0, f);
                        if (!any || compare(v, best_v) == (j.op == VMAX ? 1 : -1))
                            best_v = v, at = e;
                    }
                    any = true;
                    m.note(e, f);
                }
            if (integer)
            {
                uint8_t f = 0;
                best_v = m.from_int(best_n, j.fmt, f);
                m.note(m.last(), f);
            }
            m.r[j.scalar] = best_v;
            m.r[j.scalar + 1] = whole(at);
        }

        // ---- fixed point: FixedRecip on FIXED elements, no flags --------------------------------------------------

        void op_recip(Machine &m)
        {
            const Job &j = m.j;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t a = ints::from_bytes(m.u[A].at(m.u[A].index(row, k)), FIXED, false);
                    m.istore(FIXED, m.u[D], row, k, fixed_recip(static_cast<uint32_t>(a)));
                }
        }

        // ---- gather, scatter, the two-operand transcendental, polynomials, matrices ---------------------------------

        /// VGATHER's, VSCATTER's and VHIST's index: A's element in PARAM's low nibble's format, toward 0.
        int64_t index_of(Machine &m, int64_t row, int64_t k, uint8_t &f)
        {
            const uint8_t fi = m.j.param & 0x0F;
            if (is_int(fi))
            {
                const int64_t n = m.iload(fi, m.u[A], row, k);
                return fi == FIXED ? n / 65536 : n;
            }
            const Value v = m.load(fi, m.u[A], row, k, 0, f);
            uint8_t none = 0;
            return to_integer(v, 0, -(int64_t{1} << 40), int64_t{1} << 40, none); // past any handle either way
        }

        void op_gather(Machine &m)
        {
            const Job &j = m.j;
            const Unit &b = m.u[B];
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    const int64_t i = index_of(m, row, k, f);
                    const int64_t pos = b.index(row, i);
                    const bool inside = pos >= 0 && pos < b.size;
                    if (is_int(j.fmt))
                    {
                        m.istore(j.fmt, m.u[D], row, k, inside ? m.iload(j.fmt, b, row, i) : 0);
                        f |= inside ? 0 : OPERR;
                    }
                    else
                    {
                        Value v{};
                        if (inside)
                            v = m.load(j.fmt, b, row, i, 0, f);
                        else
                            f |= OPERR;
                        m.store(j.fmt, m.u[D], row, k, v, 0, f);
                    }
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        void op_indexed(Machine &m) // VSCATTER, VHIST
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt, used = used_of(j);
            const Unit &d = m.u[D];
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const uint32_t e = static_cast<uint32_t>(row * j.count + k);
                    uint8_t f = 0;
                    const int64_t i = index_of(m, row, k, f);
                    Machine::Elem vb;
                    if (used & OB)
                        vb = m.get(fmt, m.u[B], row, k, 0, f);
                    else if (is_int(fmt))
                        vb.n = fmt == FIXED ? 65536 : 1; // 1, or 1.0
                    else
                        vb.v = whole(1);
                    const int64_t pos = d.index(row, i);
                    if (!(pos >= 0 && pos < d.size))
                    {
                        m.note(e, f | OPERR);
                        continue;
                    }
                    if (j.op == VHIST)
                    {
                        const Machine::Elem old = m.get(fmt, d, row, i, 0, f);
                        if (is_int(fmt))
                            vb.n = m.fit(Int128{old.n} + vb.n, fmt, f);
                        else
                            vb.v = m.add(old.v, vb.v, f);
                    }
                    m.set(fmt, d, row, i, vb, 0, f);
                    m.note(e, f);
                }
        }

        void op_atan2(Machine &m)
        {
            const Job &j = m.j;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    const Value y = m.load(j.fmt, m.u[A], row, k, 0, f);
                    const Value x = m.load(j.fmt, m.u[B], row, k, 0, f);
                    Value mag;
                    const Value ang = transcendental(T_FATAN2, y, x, m.mode, f, mag);
                    m.store(j.fmt, m.u[D], row, k, ang, 0, f);
                    m.store(j.fmt, m.u[D], row, k, mag, 1, f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        void op_poly(Machine &m)
        {
            const Job &j = m.j;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    const Value v = m.load(j.fmt, m.u[A], row, k, 0, f);
                    Value res = m.load(j.fmt, m.u[B], row, 0, 0, f);
                    for (int64_t c = 1; c <= j.param; ++c)
                    {
                        res = m.mul(res, v, f);
                        const Value coef = m.load(j.fmt, m.u[B], row, c, 0, f);
                        res = m.add(res, coef, f);
                    }
                    m.store(j.fmt, m.u[D], row, k, res, 0, f);
                    if (j.flags & ACC)
                        m.r[j.scalar] = m.add(m.r[j.scalar], res, f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        /// A sum of products from 0, in order (MATMUL's, MAT4's and VFIR's on the floats).
        Value dot(const Machine &m, const Value *u, const Value *v, size_t n, uint8_t &f)
        {
            Value acc{};
            for (size_t t = 0; t < n; ++t)
                acc = m.add(acc, m.mul(u[t], v[t], f), f);
            return acc;
        }
        /// The same on the integer formats: exact (FIXED's products each FixedMul's), held to the format once.
        int64_t idot(const Machine &m, const int64_t *u, const int64_t *v, size_t n, uint8_t &f)
        {
            Int128 t = 0;
            for (size_t i = 0; i < n; ++i)
            {
                const Int128 p = Int128{u[i]} * v[i];
                t += m.j.fmt == FIXED ? p >> 16 : p;
            }
            return m.fit(t, m.j.fmt, f);
        }

        void op_matmul(Machine &m)
        {
            const Job &j = m.j;
            const int64_t rows = m.rows(), n = j.param, p = j.count;
            const bool integer = integer_job(j);
            std::vector<Value> uv(static_cast<size_t>(n)), vv(static_cast<size_t>(n));
            std::vector<int64_t> un(static_cast<size_t>(n)), vn(static_cast<size_t>(n));
            for (int64_t i = 0; i < rows; ++i)
                for (int64_t c = 0; c < p; ++c)
                {
                    uint8_t f = 0;
                    for (int64_t t = 0; t < n; ++t)
                    {
                        const size_t ti = static_cast<size_t>(t);
                        if (integer)
                        {
                            un[ti] = m.iload(j.fmt, m.u[A], i, t);
                            vn[ti] = m.iload(j.fmt, m.u[B], t, c);
                        }
                        else
                        {
                            uv[ti] = m.load(j.fmt, m.u[A], i, t, 0, f);
                            vv[ti] = m.load(j.fmt, m.u[B], t, c, 0, f);
                        }
                    }
                    if (integer)
                        m.istore(j.fmt, m.u[D], i, c, idot(m, un.data(), vn.data(), un.size(), f));
                    else
                        m.store(j.fmt, m.u[D], i, c, dot(m, uv.data(), vv.data(), uv.size(), f), 0, f);
                    m.note(static_cast<uint32_t>(i * p + c), f);
                }
        }

        void op_mat4(Machine &m)
        {
            const Job &j = m.j;
            const bool integer = integer_job(j);
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    Value vec[4]{}, out[4]{}, mrow[4]{};
                    int64_t vecn[4]{}, outn[4]{}, mrown[4]{};
                    for (unsigned c = 0; c < 4; ++c)
                    {
                        if (integer)
                            vecn[c] = m.iload(j.fmt, m.u[A], row, k, c);
                        else
                            vec[c] = m.load(j.fmt, m.u[A], row, k, c, f);
                    }
                    for (unsigned rr = 0; rr < 4; ++rr)
                    {
                        for (unsigned c = 0; c < 4; ++c)
                        {
                            if (integer)
                                mrown[c] = m.iload(j.fmt, m.u[B], row, 4 * rr + c);
                            else
                                mrow[c] = m.load(j.fmt, m.u[B], row, 4 * rr + c, 0, f);
                        }
                        if (integer)
                            outn[rr] = idot(m, mrown, vecn, 4, f);
                        else
                            out[rr] = dot(m, mrow, vec, 4, f);
                    }
                    for (unsigned rr = 0; rr < 4; ++rr)
                    {
                        if (integer)
                            m.istore(j.fmt, m.u[D], row, k, outn[rr], rr);
                        else
                            m.store(j.fmt, m.u[D], row, k, out[rr], rr, f);
                    }
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        // ---- the FFT's pass and reorder --------------------------------------------------------------------------

        void op_fftpass(Machine &m)
        {
            const Job &j = m.j;
            const int64_t n = j.count, h = int64_t{1} << (j.param & 0xFF), step = n / (2 * h);
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t g = 0; g < n; g += 2 * h)
                    for (int64_t t = 0; t < h; ++t)
                    {
                        const int64_t i0 = g + t, i1 = g + t + h;
                        uint8_t f = 0, g1 = 0;
                        Value x0[2], x1[2], w[2], prod[2], y0[2], y1[2];
                        for (unsigned p = 0; p < 2; ++p)
                            x0[p] = m.load(j.fmt, m.u[A], row, i0, p, f);
                        for (unsigned p = 0; p < 2; ++p)
                            x1[p] = m.load(j.fmt, m.u[A], row, i1, p, f);
                        for (unsigned p = 0; p < 2; ++p)
                            w[p] = m.load(j.fmt, m.u[B], row, t * step, p, f);
                        m.cmul(x1, w, prod, f);
                        for (unsigned p = 0; p < 2; ++p)
                            y0[p] = m.add(x0[p], prod[p], f);
                        for (unsigned p = 0; p < 2; ++p)
                            y1[p] = m.sub(x0[p], prod[p], g1);
                        for (unsigned p = 0; p < 2; ++p)
                            m.store(j.fmt, m.u[D], row, i0, y0[p], p, f);
                        m.note(static_cast<uint32_t>(row * n + i0), f);
                        for (unsigned p = 0; p < 2; ++p)
                            m.store(j.fmt, m.u[D], row, i1, y1[p], p, g1);
                        m.note(static_cast<uint32_t>(row * n + i1), g1);
                    }
        }

        void op_bitrev(Machine &m)
        {
            const Job &j = m.j;
            const unsigned bits = static_cast<unsigned>(log2_exact(j.count));
            const unsigned parts = j.flags & COMPLEX ? 2 : 1, nbytes = FORMAT_BYTES[j.fmt];
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t dk = reverse_bits(k, bits);
                    uint8_t f = 0;
                    for (unsigned p = 0; p < parts; ++p)
                    {
                        if (is_int(j.fmt)) // an integer element moves exactly
                        {
                            uint8_t tmp[8];
                            std::memcpy(tmp, m.u[A].at(m.u[A].index(row, k, p)), nbytes);
                            std::memcpy(m.u[D].at(m.u[D].index(row, dk, p)), tmp, nbytes);
                        }
                        else
                        {
                            const Value v = m.load(j.fmt, m.u[A], row, k, p, f);
                            m.store(j.fmt, m.u[D], row, dk, v, p, f);
                        }
                    }
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        // ---- text in vector memory -------------------------------------------------------------------------------

        void op_ftoa(Machine &m)
        {
            const std::string t = ftoa(m.r[m.j.scalar], m.mode);
            uint8_t *p = m.u[D].span.data + m.u[D].start * m.u[D].width;
            std::memcpy(p, t.data(), t.size());
            p[t.size()] = 0;
        }

        void op_atof(Machine &m)
        {
            const uint8_t *p = m.u[A].span.data + m.u[A].start * m.u[A].width;
            const uint8_t *end = std::find(p, p + TEXT_BYTES, uint8_t{0});
            uint8_t f = 0;
            m.r[m.j.scalar] = atof(std::string(p, end), m.mode, f);
            m.note(0, f);
        }

        // ---- host 0.4's new operations ---------------------------------------------------------------------------

        void op_elementwise(Machine &m) // VABS, VNEG, VMIN2, VMAX2, VAVG, VCMP, VSEL
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt, used = used_of(j);
            const bool integer = is_int(fmt);
            const unsigned low = j.param & 0xFF;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    Machine::Elem va = m.get(fmt, m.u[A], row, k, 0, f), vb, n;
                    if ((used & OB) && j.op != VSEL)
                        vb = m.get(fmt, m.u[B], row, k, 0, f);
                    switch (j.op)
                    {
                    case VSEL:
                    {
                        const Machine::Elem mask = m.get(fmt, m.u[B], row, k, 0, f);
                        n = mask.nonzero() ? va : m.reg(j.scalar, fmt, f);
                        break;
                    }
                    case VCMP:
                    {
                        const int c = integer ? sign_of((va.n > vb.n) - (va.n < vb.n)) : compare(va.v, vb.v);
                        const bool set = low == 1 ? c < 0 : low == 2 ? c <= 0 : low == 3 ? c == 0 : c != 0;
                        int64_t r = low == 0 ? c : set ? -1 : 0;
                        if (fmt == FIXED && low == 0)
                            r *= 65536; // -1.0, 0 or 1.0; a mask stays all ones or 0
                        if (integer)
                            n.n = r;
                        else
                            n.v = whole(r);
                        break;
                    }
                    case VMIN2:
                    case VMAX2:
                    {
                        // Python's min and max: the first unless the second is strictly beyond it
                        const int c = integer ? (vb.n > va.n) - (vb.n < va.n) : compare(vb.v, va.v);
                        n = (j.op == VMIN2 ? c < 0 : c > 0) ? vb : va;
                        break;
                    }
                    case VAVG:
                        if (integer)
                            n.n = static_cast<int64_t>((Int128{va.n} + vb.n) >> 1);
                        else
                            n.v = m.mul(m.add(va.v, vb.v, f), HALF, f);
                        break;
                    default: // VABS, VNEG
                        if (integer)
                        {
                            const Int128 t = j.op == VABS ? (va.n < 0 ? -Int128{va.n} : Int128{va.n}) : -Int128{va.n};
                            n.n = m.fit(t, fmt, f);
                        }
                        else
                        {
                            n.v = va.v;
                            if (j.op == VABS)
                                n.v.neg = false;
                            else
                                n.v.neg = !n.v.neg && !n.v.zero();
                        }
                        break;
                    }
                    m.set(fmt, m.u[D], row, k, n, 0, f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        void op_shift_logic(Machine &m) // VSHL, VSAR, VSHR, VAND, VOR, VXOR, the integer formats
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt, used = used_of(j);
            const unsigned w = 8 * ints::bytes_of(fmt);
            const uint64_t mask = (uint64_t{1} << w) - 1;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t va = m.iload(fmt, m.u[A], row, k);
                    uint8_t f = 0, none = 0;
                    int64_t n = 0;
                    if (shift_op(j.op))
                    {
                        const uint64_t amount =
                            used & OB ? static_cast<uint64_t>(m.iload(fmt, m.u[B], row, k)) & mask : j.param & 0xFF;
                        const unsigned by = amount >= 64 ? 64 : static_cast<unsigned>(amount);
                        if (j.op == VSHL)
                            n = by >= 64 && va ? m.fit(va < 0 ? -(Int128{1} << 100) : Int128{1} << 100, fmt, f)
                                               : m.fit(by >= 64 ? 0 : Int128{va} << by, fmt, f);
                        else if (j.op == VSAR)
                            n = va >> (by > 63 ? 63 : by);
                        else
                            n = ints::fit(by >= 64 ? 0 : Int128{(static_cast<uint64_t>(va) & mask) >> by}, fmt, m.uns,
                                          false, none);
                    }
                    else
                    {
                        const int64_t vb = m.iload(fmt, m.u[B], row, k);
                        n = ints::fit(j.op == VAND ? va & vb : j.op == VOR ? va | vb : va ^ vb, fmt, m.uns, false, none);
                    }
                    m.istore(fmt, m.u[D], row, k, n);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        void op_ramp(Machine &m)
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt;
            uint8_t f0 = 0;
            const Machine::Elem start = m.reg(j.scalar, fmt, f0), step = m.reg(j.scalar + 1, fmt, f0);
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t e = row * j.count + k;
                    uint8_t f = e == 0 ? f0 : 0;
                    Machine::Elem n;
                    if (is_int(fmt))
                        n.n = m.fit(Int128{start.n} + Int128{e} * step.n, fmt, f);
                    else
                        n.v = m.add(start.v, m.mul(whole(e), step.v, f), f);
                    m.set(fmt, m.u[D], row, k, n, 0, f);
                    m.note(static_cast<uint32_t>(e), f);
                }
        }

        void op_rand(Machine &m)
        {
            const Job &j = m.j;
            uint8_t f = 0;
            // the state is R[s] as FST to INT32 with UNSIGNED would store it
            uint32_t state = static_cast<uint32_t>(to_integer(m.r[j.scalar], 0, 0, 0xFFFFFFFF, f));
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t e = row * j.count + k;
                    state = ints::xorshift32(state);
                    m.istore(j.fmt, m.u[D], row, k, state);
                    m.note(static_cast<uint32_t>(e), e == 0 ? f : 0);
                }
            m.r[j.scalar] = whole(state); // exact, all 32 bits, whatever SINGLE says
        }

        void op_scan(Machine &m)
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt;
            Machine::Elem acc;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    const Machine::Elem va = m.get(fmt, m.u[A], row, k, 0, f);
                    if (is_int(fmt))
                        acc.n = m.fit(Int128{acc.n} + va.n, fmt, f);
                    else
                        acc.v = m.add(acc.v, va.v, f);
                    m.set(fmt, m.u[D], row, k, acc, 0, f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        void op_pack(Machine &m) // VCOMPRESS, VEXPAND, VCOUNT
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt;
            int64_t n = 0;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const uint32_t e = static_cast<uint32_t>(row * j.count + k);
                    uint8_t f = 0;
                    if (j.op == VCOUNT)
                    {
                        n += m.get(fmt, m.u[A], row, k, 0, f).nonzero();
                        m.note(e, f);
                        continue;
                    }
                    const Machine::Elem mask = m.get(fmt, m.u[B], row, k, 0, f);
                    if (mask.nonzero())
                    {
                        // D's or A's packed element n is row n / COUNT's element n % COUNT
                        const int64_t pr = n / j.count, pk = n % j.count;
                        const int64_t sr = j.op == VCOMPRESS ? row : pr, sk = j.op == VCOMPRESS ? k : pk;
                        const int64_t dr = j.op == VCOMPRESS ? pr : row, dk = j.op == VCOMPRESS ? pk : k;
                        const Machine::Elem v = m.get(fmt, m.u[A], sr, sk, 0, f);
                        m.set(fmt, m.u[D], dr, dk, v, 0, f);
                        ++n;
                    }
                    m.note(e, f);
                }
            if (j.op != VEXPAND)
                m.r[j.scalar] = whole(n); // at most 65,535: exact in every mode
        }

        void op_fir(Machine &m)
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt;
            const bool integer = is_int(fmt);
            const size_t taps = j.param;
            std::vector<Value> tv(taps), av(taps);
            std::vector<int64_t> tn(taps), an(taps);
            uint8_t f0 = 0;
            for (size_t t = 0; t < taps; ++t)
            {
                const Machine::Elem e = m.get(fmt, m.u[B], 0, static_cast<int64_t>(t), 0, f0);
                tv[t] = e.v;
                tn[t] = e.n;
            }
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t e = row * j.count + k;
                    uint8_t f = e == 0 ? f0 : 0;
                    for (size_t t = 0; t < taps; ++t)
                    {
                        const Machine::Elem a = m.get(fmt, m.u[A], row, k + static_cast<int64_t>(t), 0, f);
                        av[t] = a.v;
                        an[t] = a.n;
                    }
                    Machine::Elem n;
                    if (integer)
                        n.n = idot(m, tn.data(), an.data(), taps, f);
                    else
                        n.v = dot(m, tv.data(), av.data(), taps, f);
                    m.set(fmt, m.u[D], row, k, n, 0, f);
                    m.note(static_cast<uint32_t>(e), f);
                }
        }

        void op_biquad(Machine &m)
        {
            const Job &j = m.j;
            const unsigned s = j.scalar;
            Value coef[5];
            uint8_t f0 = 0;
            for (unsigned t = 0; t < 5; ++t)
                coef[t] = m.load(j.fmt, m.u[B], 0, t, 0, f0);
            Value x1 = m.r[s], x2 = m.r[s + 1], y1 = m.r[s + 2], y2 = m.r[s + 3];
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    const int64_t e = row * j.count + k;
                    uint8_t f = 0;
                    const Value xv = m.load(j.fmt, m.u[A], row, k, 0, f);
                    f |= e == 0 ? f0 : 0;
                    Value y = m.mul(coef[0], xv, f);
                    y = m.add(y, m.mul(coef[1], x1, f), f);
                    y = m.add(y, m.mul(coef[2], x2, f), f);
                    y = m.sub(y, m.mul(coef[3], y1, f), f);
                    y = m.sub(y, m.mul(coef[4], y2, f), f);
                    m.store(j.fmt, m.u[D], row, k, y, 0, f);
                    x2 = x1;
                    x1 = xv;
                    y2 = y1;
                    y1 = y;
                    m.note(static_cast<uint32_t>(e), f);
                }
            m.r[s] = x1;
            m.r[s + 1] = x2;
            m.r[s + 2] = y1;
            m.r[s + 3] = y2;
        }

        /// The sign of a x b - c x d, exactly, for four register values.
        int cross_sign(Value a, Value b, Value c, Value d)
        {
            struct Prod
            {
                bool neg{false}, zero{true};
                int exp{0};
                uint64_t m{0};
            };
            const auto prod = [](Value x, Value y) {
                Prod p;
                if (x.zero() || y.zero())
                    return p;
                p.zero = false;
                p.neg = x.neg != y.neg;
                p.m = uint64_t{x.mant} * y.mant; // bit 63 or 62 its top
                p.exp = int{x.exp} + y.exp;
                if (!(p.m >> 63))
                {
                    p.m <<= 1;
                    --p.exp;
                }
                return p;
            };
            const Prod l = prod(a, b), r = prod(c, d);
            // the sign of l - r: compare magnitudes, signed
            const auto sgn = [](const Prod &p) { return p.zero ? 0 : p.neg ? -1 : 1; };
            if (l.zero || r.zero || l.neg != r.neg)
                return sign_of(sgn(l) - sgn(r));
            int mag = l.exp != r.exp ? (l.exp > r.exp ? 1 : -1) : l.m != r.m ? (l.m > r.m ? 1 : -1) : 0;
            return l.neg ? -mag : mag;
        }

        void op_cross(Machine &m)
        {
            const Job &j = m.j;
            const uint8_t fmt = j.fmt;
            for (int64_t row = 0; row < m.rows(); ++row)
                for (int64_t k = 0; k < j.count; ++k)
                {
                    uint8_t f = 0;
                    Machine::Elem v[4];
                    for (unsigned o = 0; o < 2; ++o)
                        for (unsigned p = 0; p < 2; ++p)
                            v[2 * o + p] = m.get(fmt, m.u[o == 0 ? A : B], row, k, p, f);
                    int c = 0;
                    if (is_int(fmt))
                    {
                        const Int128 t = Int128{v[0].n} * v[3].n - Int128{v[1].n} * v[2].n;
                        c = (t > 0) - (t < 0);
                    }
                    else
                        c = cross_sign(v[0].v, v[3].v, v[1].v, v[2].v);
                    Machine::Elem n;
                    if (is_int(fmt))
                        n.n = fmt == FIXED ? int64_t{c} * 65536 : c;
                    else
                        n.v = whole(c);
                    m.set(fmt, m.u[D], row, k, n, 0, f);
                    m.note(static_cast<uint32_t>(row * j.count + k), f);
                }
        }

        void run_ops(Machine &m)
        {
            const Job &j = m.j;
            const bool integer = integer_job(j);
            switch (j.op)
            {
            case VCOPY:
            case VFILL:
            case VADD:
            case VSUB:
            case VMUL:
            case VDIV:
            case VSCALE:
            case SAXPY:
            case VLERP:
            case VCLAMP: return integer ? op_imap(m) : op_map(m);
            case VSQRT:
            case VSIN:
            case VCOS:
            case VEXP:
            case VLN: return op_map(m);
            case VCONV: return op_conv(m);
            case VFXRECIP: return op_recip(m);
            case VSUM:
            case VDOT: return integer ? op_ireduce(m) : op_reduce(m);
            case VMAX:
            case VMIN: return op_extreme(m);
            case VGATHER: return op_gather(m);
            case VATAN2: return op_atan2(m);
            case VPOLY: return op_poly(m);
            case MATMUL: return op_matmul(m);
            case MAT4: return op_mat4(m);
            case FFTPASS: return op_fftpass(m);
            case BITREV: return op_bitrev(m);
            case FTOA: return op_ftoa(m);
            case ATOF: return op_atof(m);
            case VABS:
            case VNEG:
            case VMIN2:
            case VMAX2:
            case VAVG:
            case VCMP:
            case VSEL: return op_elementwise(m);
            case VSHL:
            case VSAR:
            case VSHR:
            case VAND:
            case VOR:
            case VXOR: return op_shift_logic(m);
            case VRAMP: return op_ramp(m);
            case VRAND: return op_rand(m);
            case VSCATTER:
            case VHIST: return op_indexed(m);
            case VSCAN: return op_scan(m);
            case VCOMPRESS:
            case VEXPAND:
            case VCOUNT: return op_pack(m);
            case VFIR: return op_fir(m);
            case VBIQUAD: return op_biquad(m);
            case VCROSS: return op_cross(m);
            default: return; // SYNC
            }
        }

        int64_t s24(const uint8_t *p)
        {
            const int32_t v = static_cast<int32_t>(uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16);
            return v & 0x800000 ? v - 0x1000000 : v;
        }
        uint16_t u16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
    } // namespace

    Job Job::parse(const uint8_t *b)
    {
        Job j;
        j.op = b[0];
        j.flags = b[1];
        j.widths = b[2];
        j.fmt = b[3];
        j.count = u16(b + 4);
        j.rows = u16(b + 6);
        j.scalar = b[8];
        j.modes = b[9];
        j.param = u16(b + 10);
        for (unsigned o = 0; o < 3; ++o)
        {
            const uint8_t *p = b + 12 + 10 * o;
            j.opd[o].handle = u16(p);
            j.opd[o].first = s24(p + 2) & 0xFFFFFF; // the offset is unsigned, 24 bits
            j.opd[o].stride = static_cast<int16_t>(u16(p + 5));
            j.opd[o].pitch = s24(p + 7);
        }
        j.reserved = u16(b + 42);
        return j;
    }

    uint32_t job_elements(const Job &j) { return uint32_t{j.count} * std::max<uint32_t>(j.rows, 1); }

    uint8_t check_job(const Job &j, const Memory &mem)
    {
        Units us;
        return check(j, mem, us);
    }

    JobReply run_job(const Job &j, Mode mode, std::array<Value, 8> &regs, const Memory &mem)
    {
        JobReply r;
        Units us;
        r.status = check(j, mem, us);
        if (r.status)
            return r;
        Machine m(j, mode, regs, us);
        run_ops(m);
        r.status = m.status;
        r.done = static_cast<uint16_t>(job_elements(j));
        r.first = m.first;
        return r;
    }

    std::vector<uint16_t> job_handles(const Job &j)
    {
        std::vector<uint16_t> out;
        const uint8_t used = shape_of(j.op).known ? used_of(j) : 0;
        for (unsigned o = 0; o < 3; ++o)
            if ((used & (1u << o)) && j.opd[o].handle)
                out.push_back(j.opd[o].handle);
        return out;
    }
} // namespace ooe::emu::ooap
