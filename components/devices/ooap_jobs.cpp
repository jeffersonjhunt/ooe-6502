/**
 * @file ooap_jobs.cpp
 * @brief The OO-AP's JOB: a vector job over the card's memory, element by element (ooap.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's ref.jobs (ooap-0.5's, unchanged at 0.6; its contracts/host.md, "JOB", host 0.2, and docs/ref.md, "Jobs") says how every build
 * runs a job, and its vectors' set `job` holds this to it byte for byte: the checks first, with nothing written if
 * one fails; then the elements one at a time, in index order, each loaded as FLD loads, made by the scalar unit's own
 * steps in the job's mode, and stored as FST stores before the next is read. So a reduction's sum is the one its
 * order makes, and a result that overlaps its operand reads what the elements before it wrote.
 *
 * The HLE runs a built-in job at once, as its command is taken: its REPLY is the next event. The scalar unit's
 * registers are the job's R[s]; a scalar command running at the time keeps its own results, and the job's go to the
 * registers after it as well (the spec leaves their order to the host). An overlay's operation ($80-$BF) runs on the
 * microcode engine instead (ooap.cpp, ooap.h), after the front end's checks here (contracts/host.md, "JOB" on an
 * overlay op); and every JOB waits while UCLOAD's transfer is open (ooap issue 29, D4, RD29-1).
 */

#include "ooap.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace ooe::emu
{
    namespace
    {
        using ooap::Value;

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
            VFXMUL = 0x18,
            VFXDIV = 0x19,
            VFXRECIP = 0x1A,
            VSUM = 0x20,
            VDOT = 0x21,
            VMAX = 0x22,
            VMIN = 0x23,
            VGATHER = 0x24,
            VSQRT = 0x30,
            VSIN = 0x31,
            VCOS = 0x32,
            VEXP = 0x33,
            VLN = 0x34,
            VATAN2 = 0x35,
            VPOLY = 0x40,
            MATMUL = 0x50,
            MAT4 = 0x51,
            FFTPASS = 0x60,
            BITREV = 0x61,
            FTOA = 0x70,
            ATOF = 0x71,
            SYNC = 0x7F,
        };
        constexpr uint8_t OVERLAY_FIRST = 0x80, OVERLAY_LAST = 0xBF;
        constexpr uint8_t ACC = 0x02, COMPLEX = 0x04, PACKED = 0x10;
        constexpr uint16_t OFF_HALF = 0x8000;
        constexpr uint8_t EXC = ooap::OVF | ooap::UNF | ooap::DZ | ooap::OPERR;
        constexpr uint32_t TEXT_BYTES = 32;

        /// What an operation takes (ref.jobs's SHAPES): its operands, A B D as bits 0-2; the registers from R[s]
        /// it uses; whether it takes COMPLEX and ACC; whether FMT is its elements' format.
        struct Shape
        {
            bool known{false};
            uint8_t operands{0};
            uint8_t regs{0};
            bool complex{false}, acc{false}, fmt{true};
        };
        constexpr uint8_t OA = 1, OB = 2, OD = 4;

        Shape shape_of(uint8_t op)
        {
            const auto s = [](uint8_t operands, uint8_t regs = 0, bool cplx = false, bool acc = false,
                              bool fmt = true) { return Shape{true, operands, regs, cplx, acc, fmt}; };
            switch (op)
            {
            case VCOPY:
                return s(OA | OD, 0, true, true);
            case VFILL:
                return s(OD, 1, true);
            case VCONV:
                return s(OA | OD, 0, true, true, false);
            case VADD:
            case VSUB:
            case VMUL:
                return s(OA | OB | OD, 0, true, true);
            case VDIV:
                return s(OA | OB | OD, 0, false, true);
            case VSCALE:
                return s(OA | OD, 1, true);
            case SAXPY:
            case VLERP:
                return s(OA | OB | OD, 1, true);
            case VCLAMP:
                return s(OA | OD, 2);
            case VFXMUL:
            case VFXDIV:
                return s(OA | OB | OD, 0, false, false, false);
            case VFXRECIP:
                return s(OA | OD, 0, false, false, false);
            case VSUM:
                return s(OA, 1, true, true);
            case VDOT:
                return s(OA | OB, 1, true, true);
            case VMAX:
            case VMIN:
                return s(OA, 2);
            case VGATHER:
            case VATAN2:
            case MATMUL:
            case MAT4:
                return s(OA | OB | OD);
            case VSQRT:
            case VSIN:
            case VCOS:
            case VEXP:
            case VLN:
                return s(OA | OD, 0, false, true);
            case VPOLY:
                return s(OA | OB | OD, 0, false, true);
            case FFTPASS:
                return s(OA | OB | OD, 0, true);
            case BITREV:
                return s(OA | OD, 0, true);
            case FTOA:
                return s(OD, 1, false, false, false);
            case ATOF:
                return s(OA, 1, false, false, false);
            case SYNC:
                return s(0, 0, false, false, false);
            default:
                return {};
            }
        }

        constexpr unsigned FORMAT_BYTES[ooap::FORMATS] = {5, 4, 1, 2, 4, 4, 4, 8};

        /// log2(n) of a power of 2, else -1.
        int log2_exact(uint32_t n)
        {
            if (!n || (n & (n - 1)))
                return -1;
            int k = 0;
            while (n >>= 1)
                ++k;
            return k;
        }

        /// JOB's 24 bytes.
        struct Job
        {
            uint8_t op, flags;
            uint16_t count, a, aoff, b, boff, d, doff;
            int8_t stra, strb, strd;
            uint8_t scalar, param, fmt;
            uint16_t reserved;
        };

        /// An operand's elements: its handle, the first element's index (a slot, or with PACKED slot x 2 + half),
        /// the stride in elements, and an element's width in indices (2 for a pair, 4 for MAT4's vector).
        struct Run
        {
            uint16_t handle{0};
            int64_t start{0}, stride{0}, width{1};
            int64_t index(int64_t k, int64_t part = 0) const { return start + k * stride * width + part; }
        };

        int64_t start_of(uint16_t off, bool packed)
        {
            return packed ? int64_t{off & 0x7FFF} * 2 + (off >> 15) : int64_t{off & 0x7FFF};
        }

        bool bad_job(const Job &j, const Shape &sh)
        {
            const bool packed = j.flags & PACKED, cplx = j.flags & COMPLEX, acc = j.flags & ACC;
            if ((j.flags & ~(ACC | COMPLEX | PACKED)) || j.reserved || j.count == 0)
                return true;
            if ((cplx && !sh.complex) || (acc && !sh.acc))
                return true;
            unsigned regs = sh.regs ? sh.regs : acc ? 1 : 0;
            if (cplx && (j.op == VFILL || j.op == VSUM || j.op == VDOT || acc))
                regs = 2; // a pair in R[s] and R[s+1]
            if (regs && j.scalar + regs > 8)
                return true;
            if (!packed && (((sh.operands & OA) && (j.aoff & OFF_HALF)) || ((sh.operands & OB) && (j.boff & OFF_HALF)) ||
                            ((sh.operands & OD) && (j.doff & OFF_HALF))))
                return true;
            uint8_t formats[2];
            unsigned n = 0;
            if (sh.fmt)
                formats[n++] = j.fmt;
            if (j.op == VCONV)
            {
                formats[0] = j.param & 0x0F;
                formats[1] = j.param >> 4;
                n = 2;
            }
            if (j.op == VGATHER)
            {
                if (j.param >> 4)
                    return true;
                formats[n++] = j.param & 0x0F;
            }
            for (unsigned i = 0; i < n; ++i)
                if (formats[i] >= ooap::FORMATS || (packed && FORMAT_BYTES[formats[i]] > 4))
                    return true;
            if (j.op == FFTPASS || j.op == BITREV)
            {
                const int lg = log2_exact(j.count);
                if (lg < 0 || (j.op == FFTPASS && (lg == 0 || j.param >= lg)))
                    return true;
            }
            if (j.op == MATMUL && !(j.stra >= 1 && j.strb >= 1))
                return true;
            if ((j.op == FTOA || j.op == ATOF) && j.count != 1)
                return true;
            return false;
        }

        /// Each operand's Run and the elements the range check sees it cover.
        struct Operands
        {
            Run a, b, d;
            int64_t na{0}, nb{0}, nd{0};
        };

        Operands runs_of(const Job &j)
        {
            const bool packed = j.flags & PACKED;
            const int64_t w = (j.flags & COMPLEX) || j.op == FFTPASS ? 2 : 1;
            const int64_t text = TEXT_BYTES / (packed ? 4 : 8);
            Operands o;
            o.a = Run{j.a, start_of(j.aoff, packed), j.stra, w};
            o.b = Run{j.b, start_of(j.boff, packed), j.strb, w};
            o.d = Run{j.d, start_of(j.doff, packed), j.strd, w};
            o.na = o.nb = o.nd = j.count;
            switch (j.op)
            {
            case VATAN2:
                o.a.width = o.b.width = 1;
                o.d.width = 2;
                break;
            case FFTPASS:
                o.nb = j.count / 2;
                break;
            case VPOLY:
                o.nb = j.param + 1;
                break;
            case VGATHER:
                o.nb = 1;
                break;
            case MATMUL:
                o.a = Run{j.a, o.a.start, 1, 1};
                o.b = Run{j.b, o.b.start, 1, 1};
                o.d = Run{j.d, o.d.start, 1, 1};
                o.na = int64_t{j.count} * j.stra;
                o.nb = int64_t{j.stra} * j.strb;
                o.nd = int64_t{j.count} * j.strb;
                break;
            case MAT4:
                o.a.width = o.d.width = 4;
                o.b = Run{j.b, o.b.start, 1, 1};
                o.nb = 16;
                break;
            case FTOA:
            case ATOF:
                o.a = Run{j.a, o.a.start, 0, text};
                o.d = Run{j.d, o.d.start, 0, text};
                o.na = o.nd = 1;
                break;
            default:
                break;
            }
            return o;
        }

        /// Whole number `n` (below 2^32) as a register's value.
        Value value_of(uint32_t n)
        {
            if (!n)
                return {};
            unsigned len = 0;
            for (uint32_t t = n; t; t >>= 1)
                ++len;
            return Value{false, static_cast<uint8_t>(128 + len), n << (32 - len)};
        }

        /// `v` truncated toward 0, held to +-2^40 (past any handle either way).
        int64_t truncate(Value v)
        {
            if (v.zero() || v.exp <= 128)
                return 0;
            const int bits = v.exp - 128;
            const int64_t m = bits >= 40 ? int64_t{1} << 40 : static_cast<int64_t>(uint64_t{v.mant} >> (32 - bits));
            return v.neg ? -m : m;
        }

        bool same(const Value &a, const Value &b) { return a.neg == b.neg && a.exp == b.exp && a.mant == b.mant; }

    /// A job running: vector memory, the registers, the mode taken at its start, and its first exception.
    class JobRun
    {
    public:
        JobRun(DpCard &card, const Job &j, ooap::Mode mode, std::array<Value, 8> &regs)
            : card_(card), j_(j), mode_(mode), r_(regs), unit_(j.flags & PACKED ? 4 : 8)
        {
        }

        uint8_t status{0};
        uint16_t first{0xFFFF};

        uint8_t *at(const Run &run, int64_t index) const
        {
            return card_.memory() + card_.handle(run.handle)->addr + static_cast<uint32_t>(index) * unit_;
        }
        Value load(uint8_t fmt, const Run &run, int64_t k, int64_t part, uint8_t &f) const
        {
            ooap::Bytes b{};
            std::memcpy(b.data(), at(run, run.index(k, part)), FORMAT_BYTES[fmt]);
            return ooap::load(b, fmt, mode_, f);
        }
        void store(uint8_t fmt, const Run &run, int64_t k, Value v, int64_t part, uint8_t &f)
        {
            ooap::Bytes b{};
            ooap::store(v, fmt, mode_, b, f);
            std::memcpy(at(run, run.index(k, part)), b.data(), FORMAT_BYTES[fmt]);
        }
        uint32_t load_fixed(const Run &run, int64_t k) const
        {
            const uint8_t *p = at(run, run.index(k));
            return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
        }
        void store_fixed(const Run &run, int64_t k, uint32_t v)
        {
            uint8_t *p = at(run, run.index(k));
            for (int i = 0; i < 4; ++i)
                p[i] = static_cast<uint8_t>(v >> (8 * i));
        }
        /// An element's exceptions: the first one's element, and its class, are the REPLY's.
        void note(uint32_t element, uint8_t f)
        {
            if (first != 0xFFFF || !(f & EXC))
                return;
            first = static_cast<uint16_t>(element);
            status = f & ooap::OVF ? Ooap::E_OVF : f & ooap::UNF ? Ooap::E_UNF : f & ooap::DZ ? Ooap::E_DZ : Ooap::E_OPERR;
        }

        Value add(Value a, Value b, uint8_t &f) const { return ooap::add(a, b, mode_, f); }
        Value sub(Value a, Value b, uint8_t &f) const { return ooap::subtract(a, b, mode_, f); }
        Value mul(Value a, Value b, uint8_t &f) const { return ooap::multiply(a, b, mode_, f); }
        Value div(Value a, Value b, uint8_t &f) const { return ooap::divide(a, b, mode_, f); }
        /// A complex product by four products and two sums: (ar br - ai bi, ar bi + ai br).
        void cmul(const Value (&a)[2], const Value (&b)[2], Value (&out)[2], uint8_t &f) const
        {
            const Value p1 = mul(a[0], b[0], f), p2 = mul(a[1], b[1], f), p3 = mul(a[0], b[1], f),
                        p4 = mul(a[1], b[0], f);
            out[0] = sub(p1, p2, f);
            out[1] = add(p3, p4, f);
        }

        void run(const Operands &o);

    private:
        void map(const Operands &o);
        void fixed(const Operands &o);
        void reduce(const Operands &o);
        void extreme(const Operands &o);
        void gather(const Operands &o);
        void atan2(const Operands &o);
        void poly(const Operands &o);
        Value dot(const Value *u, const Value *v, unsigned n, uint8_t &f) const;
        void matmul(const Operands &o);
        void mat4(const Operands &o);
        void fftpass(const Operands &o);
        void bitrev(const Operands &o);
        void ftoa(const Operands &o);
        void atof(const Operands &o);

        DpCard &card_;
        const Job &j_;
        ooap::Mode mode_;
        std::array<Value, 8> &r_;
        uint32_t unit_;
    };

    void JobRun::run(const Operands &o)
    {
        switch (j_.op)
        {
        case VFXMUL:
        case VFXDIV:
        case VFXRECIP:
            return fixed(o);
        case VSUM:
        case VDOT:
            return reduce(o);
        case VMAX:
        case VMIN:
            return extreme(o);
        case VGATHER:
            return gather(o);
        case VATAN2:
            return atan2(o);
        case VPOLY:
            return poly(o);
        case MATMUL:
            return matmul(o);
        case MAT4:
            return mat4(o);
        case FFTPASS:
            return fftpass(o);
        case BITREV:
            return bitrev(o);
        case FTOA:
            return ftoa(o);
        case ATOF:
            return atof(o);
        case SYNC:
            return;
        default:
            return map(o);
        }
    }

    // ---- element-wise: D = f(A, B, R[s]), one element at a time ---------------------------------------------------

    void JobRun::map(const Operands &o)
    {
        const bool cplx = j_.flags & COMPLEX, acc = j_.flags & ACC;
        const unsigned s = j_.scalar, parts = cplx ? 2 : 1;
        const uint8_t fin = j_.op == VCONV ? j_.param & 0x0F : j_.fmt, fout = j_.op == VCONV ? j_.param >> 4 : j_.fmt;
        const Shape sh = shape_of(j_.op);
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            Value va[2]{}, vb[2]{}, out[2]{};
            if (sh.operands & OA)
                for (unsigned p = 0; p < parts; ++p)
                    va[p] = load(fin, o.a, k, p, f);
            if (sh.operands & OB)
                for (unsigned p = 0; p < parts; ++p)
                    vb[p] = load(fin, o.b, k, p, f);
            const Value rs = r_[s];
            switch (j_.op)
            {
            case VCOPY:
            case VCONV:
                out[0] = va[0];
                out[1] = va[1];
                break;
            case VFILL:
                out[0] = r_[s];
                if (cplx)
                    out[1] = r_[s + 1];
                break;
            case VADD:
                for (unsigned p = 0; p < parts; ++p)
                    out[p] = add(va[p], vb[p], f);
                break;
            case VSUB:
                for (unsigned p = 0; p < parts; ++p)
                    out[p] = sub(va[p], vb[p], f);
                break;
            case VMUL:
                if (cplx)
                    cmul(va, vb, out, f);
                else
                    out[0] = mul(va[0], vb[0], f);
                break;
            case VDIV:
                out[0] = div(va[0], vb[0], f);
                break;
            case VSCALE:
                for (unsigned p = 0; p < parts; ++p)
                    out[p] = mul(rs, va[p], f);
                break;
            case SAXPY:
                for (unsigned p = 0; p < parts; ++p)
                    out[p] = add(mul(rs, va[p], f), vb[p], f);
                break;
            case VLERP:
                for (unsigned p = 0; p < parts; ++p)
                    out[p] = add(va[p], mul(rs, sub(vb[p], va[p], f), f), f);
                break;
            case VCLAMP:
                out[0] = ooap::compare(va[0], r_[s]) < 0   ? r_[s]
                         : ooap::compare(va[0], r_[s + 1]) > 0 ? r_[s + 1]
                                                               : va[0];
                break;
            case VSQRT:
                out[0] = ooap::square_root(va[0], mode_, f);
                break;
            default: // VSIN, VCOS, VEXP, VLN
            {
                constexpr uint8_t T[] = {ooap::T_FSIN, ooap::T_FCOS, ooap::T_FEXP, ooap::T_FLN};
                Value second;
                out[0] = ooap::transcendental(T[j_.op - VSIN], Value{}, va[0], mode_, f, second);
                break;
            }
            }
            for (unsigned p = 0; p < parts; ++p)
                store(fout, o.d, k, out[p], p, f);
            if (acc)
                for (unsigned p = 0; p < parts; ++p)
                    r_[s + p] = add(r_[s + p], out[p], f);
            note(k, f);
        }
    }

    // ---- fixed point: the spec's C definitions on 4-byte elements, no flags --------------------------------------

    void JobRun::fixed(const Operands &o)
    {
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            const uint32_t va = load_fixed(o.a, k);
            uint32_t r = 0;
            if (j_.op == VFXRECIP)
                r = ooap::fixed_recip(va);
            else
            {
                const uint32_t vb = load_fixed(o.b, k);
                r = j_.op == VFXMUL ? ooap::fixed_mul(va, vb) : ooap::fixed_div(va, vb);
            }
            store_fixed(o.d, k, r);
        }
    }

    // ---- reductions: into R[s], in element order -------------------------------------------------------------------

    void JobRun::reduce(const Operands &o)
    {
        const bool cplx = j_.flags & COMPLEX;
        const unsigned s = j_.scalar, parts = cplx ? 2 : 1;
        Value acc[2]{};
        for (unsigned p = 0; p < parts; ++p)
            acc[p] = j_.flags & ACC ? r_[s + p] : Value{};
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            Value va[2]{}, vb[2]{}, term[2]{};
            for (unsigned p = 0; p < parts; ++p)
                va[p] = load(j_.fmt, o.a, k, p, f);
            if (j_.op == VDOT)
            {
                for (unsigned p = 0; p < parts; ++p)
                    vb[p] = load(j_.fmt, o.b, k, p, f);
                if (cplx)
                    cmul(va, vb, term, f);
                else
                    term[0] = mul(va[0], vb[0], f);
            }
            else
            {
                term[0] = va[0];
                term[1] = va[1];
            }
            for (unsigned p = 0; p < parts; ++p)
                acc[p] = add(acc[p], term[p], f);
            note(k, f);
        }
        for (unsigned p = 0; p < parts; ++p)
            r_[s + p] = acc[p];
    }

    void JobRun::extreme(const Operands &o)
    {
        Value best{};
        uint32_t where = 0;
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            const Value v = load(j_.fmt, o.a, k, 0, f);
            if (k == 0 || ooap::compare(v, best) == (j_.op == VMAX ? 1 : -1))
            {
                best = v;
                where = k;
            }
            note(k, f);
        }
        r_[j_.scalar] = best;
        r_[j_.scalar + 1] = value_of(where);
    }

    // ---- gather, the two-operand transcendental, polynomials, matrices -----------------------------------------------

    void JobRun::gather(const Operands &o)
    {
        const int64_t size = card_.handle(o.b.handle)->size / unit_;
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            const Value iv = load(j_.param & 0x0F, o.a, k, 0, f);
            const int64_t pos = o.b.index(truncate(iv));
            Value v{};
            if (pos >= 0 && pos < size)
                v = load(j_.fmt, Run{o.b.handle, pos, 0, 1}, 0, 0, f);
            else
                f |= ooap::OPERR;
            store(j_.fmt, o.d, k, v, 0, f);
            note(k, f);
        }
    }

    void JobRun::atan2(const Operands &o)
    {
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            const Value y = load(j_.fmt, o.a, k, 0, f);
            const Value x = load(j_.fmt, o.b, k, 0, f);
            Value mag;
            const Value ang = ooap::transcendental(ooap::T_FATAN2, y, x, mode_, f, mag);
            store(j_.fmt, o.d, k, ang, 0, f);
            store(j_.fmt, o.d, k, mag, 1, f);
            note(k, f);
        }
    }

    void JobRun::poly(const Operands &o)
    {
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            const Value v = load(j_.fmt, o.a, k, 0, f);
            Value r = load(j_.fmt, o.b, 0, 0, f);
            for (unsigned c = 1; c <= j_.param; ++c)
            {
                r = mul(r, v, f);
                const Value coef = load(j_.fmt, o.b, c, 0, f);
                r = add(r, coef, f);
            }
            store(j_.fmt, o.d, k, r, 0, f);
            if (j_.flags & ACC)
                r_[j_.scalar] = add(r_[j_.scalar], r, f);
            note(k, f);
        }
    }

    Value JobRun::dot(const Value *u, const Value *v, unsigned n, uint8_t &f) const
    {
        Value acc{};
        for (unsigned t = 0; t < n; ++t)
            acc = add(acc, mul(u[t], v[t], f), f);
        return acc;
    }

    void JobRun::matmul(const Operands &o)
    {
        const unsigned n = static_cast<unsigned>(j_.stra), p = static_cast<unsigned>(j_.strb);
        std::vector<Value> u(n), v(n);
        for (uint32_t i = 0; i < j_.count; ++i)
        {
            uint8_t f = 0;
            for (unsigned c = 0; c < p; ++c)
            {
                for (unsigned t = 0; t < n; ++t)
                {
                    u[t] = load(j_.fmt, o.a, int64_t{i} * n + t, 0, f);
                    v[t] = load(j_.fmt, o.b, int64_t{t} * p + c, 0, f);
                }
                store(j_.fmt, o.d, int64_t{i} * p + c, dot(u.data(), v.data(), n, f), 0, f);
            }
            note(i, f);
        }
    }

    void JobRun::mat4(const Operands &o)
    {
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint8_t f = 0;
            Value vec[4], out[4], row[4];
            for (unsigned c = 0; c < 4; ++c)
                vec[c] = load(j_.fmt, o.a, k, c, f);
            for (unsigned r = 0; r < 4; ++r)
            {
                for (unsigned c = 0; c < 4; ++c)
                    row[c] = load(j_.fmt, o.b, 4 * r + c, 0, f);
                out[r] = dot(row, vec, 4, f);
            }
            for (unsigned r = 0; r < 4; ++r)
                store(j_.fmt, o.d, k, out[r], r, f);
            note(k, f);
        }
    }

    // ---- the FFT's pass and reorder ----------------------------------------------------------------------------------

    void JobRun::fftpass(const Operands &o)
    {
        const uint32_t n = j_.count, h = uint32_t{1} << j_.param, step = n / (2 * h);
        for (uint32_t g = 0; g < n; g += 2 * h)
            for (uint32_t t = 0; t < h; ++t)
            {
                const uint32_t i0 = g + t, i1 = g + t + h;
                uint8_t f = 0, g1 = 0;
                Value x0[2], x1[2], w[2], prod[2], y0[2], y1[2];
                for (unsigned p = 0; p < 2; ++p)
                    x0[p] = load(j_.fmt, o.a, i0, p, f);
                for (unsigned p = 0; p < 2; ++p)
                    x1[p] = load(j_.fmt, o.a, i1, p, f);
                for (unsigned p = 0; p < 2; ++p)
                    w[p] = load(j_.fmt, o.b, int64_t{t} * step, p, f);
                cmul(x1, w, prod, f);
                for (unsigned p = 0; p < 2; ++p)
                    y0[p] = add(x0[p], prod[p], f);
                for (unsigned p = 0; p < 2; ++p)
                    y1[p] = sub(x0[p], prod[p], g1);
                for (unsigned p = 0; p < 2; ++p)
                    store(j_.fmt, o.d, i0, y0[p], p, f);
                note(i0, f);
                for (unsigned p = 0; p < 2; ++p)
                    store(j_.fmt, o.d, i1, y1[p], p, g1);
                note(i1, g1);
            }
    }

    void JobRun::bitrev(const Operands &o)
    {
        const int bits = log2_exact(j_.count);
        const unsigned parts = j_.flags & COMPLEX ? 2 : 1;
        for (uint32_t k = 0; k < j_.count; ++k)
        {
            uint32_t r = 0;
            for (int b = 0; b < bits; ++b)
                r |= ((k >> b) & 1) << (bits - 1 - b);
            uint8_t f = 0;
            for (unsigned p = 0; p < parts; ++p)
            {
                const Value v = load(j_.fmt, o.a, k, p, f);
                store(j_.fmt, o.d, r, v, p, f);
            }
            note(k, f);
        }
    }

    // ---- text in vector memory ----------------------------------------------------------------------------------------

    void JobRun::ftoa(const Operands &o)
    {
        const std::string t = ooap::ftoa(r_[j_.scalar], mode_);
        uint8_t *p = at(o.d, o.d.index(0));
        std::memcpy(p, t.data(), t.size());
        p[t.size()] = 0;
    }

    void JobRun::atof(const Operands &o)
    {
        const uint8_t *p = at(o.a, o.a.index(0));
        const uint8_t *end = std::find(p, p + TEXT_BYTES, uint8_t{0});
        const std::string t(p, end);
        uint8_t f = 0;
        r_[j_.scalar] = ooap::atof(t, mode_, f);
        note(0, f);
    }

    /// The REPLY's status if a built-in job is refused before it runs (nothing written), else 0.
    uint8_t check_job(const Job &j, const DpCard &card)
    {
        const Shape sh = shape_of(j.op);
        if (!sh.known || bad_job(j, sh))
            return Ooap::E_BADJOB;
        const Operands o = runs_of(j);
        const struct
        {
            uint8_t bit;
            const Run &run;
            int64_t n;
        } each[] = {{OA, o.a, o.na}, {OB, o.b, o.nb}, {OD, o.d, o.nd}};
        for (const auto &e : each)
            if ((sh.operands & e.bit) && !card.handle(e.run.handle))
                return dp::E_HANDLE;
        const int64_t unit = j.flags & PACKED ? 4 : 8;
        for (const auto &e : each)
        {
            if (!(sh.operands & e.bit))
                continue;
            const int64_t size = card.handle(e.run.handle)->size / unit;
            const int64_t first = e.run.index(0), last = e.run.index(e.n - 1);
            if (std::min(first, last) < 0 || std::max(first, last) + e.run.width > size)
                return dp::E_RANGE;
        }
        return 0;
    }

    } // namespace

    // ---- JOB itself -----------------------------------------------------------------------------------------------------

    DpCard::Outcome Ooap::class_command(const Command &c, Reply &r)
    {
        if (c.op == UCLOAD)
            return ucload(c, r);
        if (c.op != JOB)
            return DpCard::class_command(c, r);
        if (loading_ || overlay_ == Overlay::Running)
            return Outcome::Wait; // behind UCLOAD's transfer until its XFERDONE; or the overlay job holds the ring
        if (overlay_ == Overlay::Ended)
        {
            overlay_ = Overlay::Idle;
            r.status = ended_.status;
            r.u16(ended_.done);
            r.u16(ended_.first);
            return Outcome::Done;
        }
        if (c.args[0] >= OVERLAY_FIRST && c.args[0] <= OVERLAY_LAST)
        {
            r.status = start_overlay_job(c);
            if (!r.status)
                return Outcome::Wait; // it runs, and holds the ring until its last microcycle
            r.u16(0);
            r.u16(0xFFFF);
            return Outcome::Done;
        }
        Job j{};
        j.op = c.args[0];
        j.flags = c.args[1];
        j.count = c.u16(2);
        j.a = c.u16(4);
        j.aoff = c.u16(6);
        j.b = c.u16(8);
        j.boff = c.u16(10);
        j.d = c.u16(12);
        j.doff = c.u16(14);
        j.stra = static_cast<int8_t>(c.args[16]);
        j.strb = static_cast<int8_t>(c.args[17]);
        j.strd = static_cast<int8_t>(c.args[18]);
        j.scalar = c.args[19];
        j.param = c.args[20];
        j.fmt = c.args[21];
        j.reserved = c.u16(22);

        uint16_t done = 0, first = 0xFFFF;
        r.status = check_job(j, *this);
        if (!r.status)
        {
            const ooap::Mode mode{(control_ & CT_ROUND) != 0, (control_ & CT_SINGLE) != 0};
            std::array<Value, 8> regs = state_.r;
            JobRun m(*this, j, mode, regs);
            m.run(runs_of(j));
            for (size_t i = 0; i < regs.size(); ++i)
                if (!same(regs[i], state_.r[i]))
                {
                    state_.r[i] = regs[i];
                    if (busy_)
                        next_.r[i] = regs[i];
                }
            r.status = m.status;
            done = j.count;
            first = m.first;
        }
        r.u16(done);
        r.u16(first);
        return Outcome::Done;
    }

    uint8_t Ooap::start_overlay_job(const Command &c)
    {
        // the front end's checks, in contracts/host.md's order, and nothing run if one fails
        const uint8_t op = c.args[0], flags = c.args[1], scalar = c.args[19], fmt = c.args[21];
        const uint16_t count = c.u16(2);
        const bool packed = flags & PACKED;
        constexpr unsigned WIDTH[8] = {5, 4, 1, 2, 4, 4, 4, 8}; // each format's bytes
        if (!engine_.named(0x100u + op))
            return E_NOUCODE;
        if (c.u16(22) || !count || scalar > 7 || fmt > 7 || (packed && WIDTH[fmt] > 4))
            return E_BADJOB;
        for (unsigned k = 0; k < 3; ++k)
            if (!packed && c.u16(4 + 4 * k) && (c.u16(6 + 4 * k) & OFF_HALF))
                return E_BADJOB;
        for (unsigned k = 0; k < 3; ++k)
            if (c.u16(4 + 4 * k) && !handle(c.u16(4 + 4 * k)))
                return dp::E_HANDLE;
        ooap::Engine::JobStart js;
        js.op = op, js.flags = flags, js.scalar = scalar, js.param = c.args[20], js.fmt = fmt, js.count = count;
        const int64_t per = packed ? 2 : 1;
        for (unsigned k = 0; k < 3; ++k)
        {
            const uint16_t h = c.u16(4 + 4 * k), off = c.u16(6 + 4 * k);
            const Handle *hd = h ? handle(h) : nullptr;
            ooap::AddressUnit &u = js.units[k];
            const int64_t slot = hd ? hd->addr / SLOT : 0, slots = hd ? hd->size / SLOT : 0;
            u.index = u.start = hd ? slot * per + (off & 0x7FFF) * per + (packed ? off >> 15 : 0) : 0;
            u.stride = static_cast<int8_t>(c.args[16 + k]);
            u.lo = slot * per;
            u.size = slots * per;
            u.outside = !(u.index - u.lo >= 0 && u.index - u.lo < u.size);
            // the whole run inside its handle, COUNT elements by the stride (RD29-3)
            const int64_t first = u.index - u.lo, last = first + (int64_t{count} - 1) * u.stride;
            if (hd && !(first >= 0 && first < u.size && last >= 0 && last < u.size))
                return dp::E_RANGE;
        }
        to_engine();
        engine_.set_control(control_);
        if (!engine_.submit_job(js))
            return E_NOUCODE;
        overlay_ = Overlay::Running;
        engine_at_ = edge() + 1; // its first microcycle from the card's next clock edge
        return 0;
    }

    void Ooap::class_names(const Command &c, std::vector<uint16_t> &out) const
    {
        if (c.op == UCLOAD)
            return;
        if (c.op != JOB)
            return DpCard::class_names(c, out);
        for (unsigned at : {4u, 8u, 12u})
            if (c.u16(at))
                out.push_back(c.u16(at));
    }
} // namespace ooe::emu
