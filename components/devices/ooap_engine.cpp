/**
 * @file ooap_engine.cpp
 * @brief The OO-AP's microcode engine (ooap_engine.h): one microword a microcycle.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Written from ooap's docs/spec.md, section 8, docs/microword.md and contracts/firmware.md, with the codes of the
 * vendored microword.h. One microcycle, as microword.md's "One microcycle" orders it: the D bus; both slice groups;
 * the sign unit, HOST and VMEM on the Y bus; the sequencer, testing COND on what the last cycle left; and at the
 * cycle's end every register and latch at once. So a word never sees its own effects.
 */

#include "ooap_engine.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../ooap/0.7/microword.h"

// a microword's field, by microword.h's shift and width
#define OOAP_FIELD(w, NAME) (w).field(OOAP_UW_##NAME##_SHIFT, OOAP_UW_##NAME##_WIDTH)

namespace ooe::emu::ooap
{
    namespace
    {
        constexpr uint64_t bits_mask(unsigned n) { return n >= 64 ? ~uint64_t{0} : (uint64_t{1} << n) - 1; }

        int64_t sext(uint64_t v, unsigned bits)
        {
            v &= bits_mask(bits);
            return (v >> (bits - 1)) & 1 ? static_cast<int64_t>(v) - (int64_t{1} << bits) : static_cast<int64_t>(v);
        }

        unsigned lzc40(uint64_t v)
        {
            v &= M_MASK;
            unsigned n = 0;
            for (uint64_t bit = uint64_t{1} << (M_BITS - 1); bit && !(v & bit); bit >>= 1)
                ++n;
            return n;
        }

        uint32_t le32(const uint8_t *b)
        {
            return uint32_t{b[0]} | uint32_t{b[1]} << 8 | uint32_t{b[2]} << 16 | uint32_t{b[3]} << 24;
        }

        /// A format's bytes, as the crossbar places them (docs/microword.md, "The crossbar"): where they start and
        /// how many, in a slot; a write to a narrower element changes at most its width from the element's start.
        /// INT32HI is bytes 4-7, RAWS and RAWU an element's low 4; 9 (ARGS), 10 (BYTE, apart) and 13-15 hold none.
        struct Lanes
        {
            unsigned at, n;
        };
        Lanes lanes(unsigned fmt)
        {
            switch (fmt)
            {
            case 0: return {0, 5};
            case 1: return {0, 4};
            case 2: return {0, 1};
            case 3: return {0, 2};
            case 4: return {0, 4};
            case 5: return {0, 4};
            case 6: return {0, 4};
            case 7: return {0, 8};
            case Engine::FMT_INT32HI: return {4, 4};
            case Engine::FMT_RAWS:
            case Engine::FMT_RAWU: return {0, 4};
            default: return {0, 0};
            }
        }

        uint64_t exponent_of(int value) { return static_cast<uint64_t>(value) & E_MASK; }

        /// Loading: a value's bytes to (mantissa, exponent, sign), the value -1^sign x mantissa x 2^(exponent - 40),
        /// a float's leading 1 at bit 39 and its exponent unbiased; a zero all 0. A raw format (RAWS, RAWU) gives
        /// the element's `width` bytes (1, 2 or 4; a slot's first 4) sign- or zero-extended to 32 bits at mantissa
        /// bits 39-8, its exponent and sign 0: the crossbar only places the bits (ooap issue 46, U4).
        struct Unpacked
        {
            uint64_t m{0}, e{0};
            unsigned sign{0};
        };
        Unpacked unpack(unsigned fmt, const uint8_t *b, unsigned width = 4)
        {
            Unpacked u;
            switch (fmt)
            {
            case Engine::FMT_RAWS:
            case Engine::FMT_RAWU:
            {
                const unsigned n = std::min(width, 4u);
                uint64_t raw = 0;
                for (unsigned i = 0; i < n; ++i)
                    raw |= uint64_t{b[i]} << (8 * i);
                const uint64_t v = fmt == Engine::FMT_RAWS ? static_cast<uint64_t>(sext(raw, 8 * n)) : raw;
                u.m = (v & 0xFFFFFFFF) << 8;
                return u;
            }
            case 0: // MBF40: the exponent, the sign and the top 7 bits, then 24 more, most significant first
                if (b[0] == 0)
                    return u;
                u.m = uint64_t{static_cast<uint8_t>(b[1] | 0x80)} << 32 | uint64_t{b[2]} << 24 |
                      uint64_t{b[3]} << 16 | uint64_t{b[4]} << 8;
                u.e = exponent_of(b[0] - 128);
                u.sign = b[1] >> 7;
                return u;
            case 1: // IEEE32: the field less 126, so its infinities and NaNs give 129
            {
                const uint32_t v = le32(b);
                const unsigned ex = (v >> 23) & 0xFF;
                if (ex == 0)
                    return u;
                u.m = uint64_t{(1u << 23) | (v & 0x7FFFFF)} << 16;
                u.e = exponent_of(static_cast<int>(ex) - 126);
                u.sign = v >> 31;
                return u;
            }
            case 2:
            case 3:
            case 4:
            case 5:
            case Engine::FMT_INT32HI: // the integers and FIXED: the magnitude, exponent 40 (FIXED 24), the sign
            {
                const Lanes l = lanes(fmt);
                uint64_t raw = 0;
                for (unsigned i = 0; i < l.n; ++i)
                    raw |= uint64_t{b[l.at + i]} << (8 * i);
                const int64_t v = sext(raw, 8 * l.n);
                u.m = static_cast<uint64_t>(v < 0 ? -v : v);
                u.e = fmt == 5 ? 24 : 40;
                u.sign = v < 0 ? 1 : 0;
                return u;
            }
            case 6: // MBF32: the low bits, the sign and the top 7, the exponent
                if (b[3] == 0)
                    return u;
                u.m = (uint64_t{static_cast<uint8_t>(b[2] | 0x80)} << 16 | uint64_t{b[1]} << 8 | uint64_t{b[0]}) << 16;
                u.e = exponent_of(b[3] - 128);
                u.sign = b[2] >> 7;
                return u;
            case 7: // MBF64: the 56 bits' top 40, the other 16 ORed into bit 0
            {
                if (b[7] == 0)
                    return u;
                uint64_t m = uint64_t{static_cast<uint8_t>(b[6] | 0x80)} << 48;
                for (unsigned i = 0; i < 6; ++i)
                    m |= uint64_t{b[i]} << (8 * i);
                u.m = (m >> 16) | ((m & 0xFFFF) ? 1 : 0);
                u.e = exponent_of(b[7] - 128);
                u.sign = b[6] >> 7;
                return u;
            }
            default:
                return u;
            }
        }

        /// Storing: the Y bus and a sign into the format's bytes of `buf`, and only those. The microcode has
        /// rounded and ranged the value: the crossbar places bits.
        void pack(unsigned fmt, uint64_t mant, uint64_t exp, unsigned sign, uint8_t *buf)
        {
            mant &= M_MASK;
            const bool zero = mant == 0;
            const auto ebyte = static_cast<uint8_t>(sext(exp, E_BITS) + 128);
            const auto top = static_cast<uint8_t>(sign << 7);
            switch (fmt)
            {
            case 0:
            {
                const uint64_t m = mant >> 8; // bits 39-8: the leading 1's place, then 31
                if (zero)
                    std::memset(buf, 0, 5);
                else
                {
                    buf[0] = ebyte;
                    buf[1] = static_cast<uint8_t>(top | ((m >> 24) & 0x7F));
                    buf[2] = static_cast<uint8_t>(m >> 16);
                    buf[3] = static_cast<uint8_t>(m >> 8);
                    buf[4] = static_cast<uint8_t>(m);
                }
                return;
            }
            case 1:
            {
                uint32_t v = 0;
                if (!zero)
                    v = uint32_t{sign} << 31 | static_cast<uint32_t>((sext(exp, E_BITS) + 126) & 0xFF) << 23 |
                        static_cast<uint32_t>((mant >> 16) & 0x7FFFFF);
                for (unsigned i = 0; i < 4; ++i)
                    buf[i] = static_cast<uint8_t>(v >> (8 * i));
                return;
            }
            case 2:
            case 3:
            case 4:
            case 5:
            case Engine::FMT_INT32HI:
            {
                const Lanes l = lanes(fmt);
                uint64_t v = mant & 0xFFFFFFFF;
                if (sign)
                    v = ~v + 1;
                for (unsigned i = 0; i < l.n; ++i)
                    buf[l.at + i] = static_cast<uint8_t>(v >> (8 * i));
                return;
            }
            case 6:
            {
                const uint64_t m = mant >> 16; // bits 39-16
                if (zero)
                    std::memset(buf, 0, 4);
                else
                {
                    buf[0] = static_cast<uint8_t>(m);
                    buf[1] = static_cast<uint8_t>(m >> 8);
                    buf[2] = static_cast<uint8_t>(top | ((m >> 16) & 0x7F));
                    buf[3] = ebyte;
                }
                return;
            }
            case 7:
            {
                const uint64_t m = (mant >> 8) << 24; // bits 39-8 at the top of 56, then zeros
                if (zero)
                    std::memset(buf, 0, 8);
                else
                {
                    for (unsigned i = 0; i < 6; ++i)
                        buf[i] = static_cast<uint8_t>(m >> (8 * i));
                    buf[6] = static_cast<uint8_t>(top | ((m >> 48) & 0x7F));
                    buf[7] = ebyte;
                }
                return;
            }
            case Engine::FMT_RAWS:
            case Engine::FMT_RAWU: // mantissa bits 39-8 as they are, unrounded
                for (unsigned i = 0; i < 4; ++i)
                    buf[i] = static_cast<uint8_t>(mant >> (8 + 8 * i));
                return;
            default:
                return;
            }
        }
    } // namespace

    // -- the microword ------------------------------------------------------------------------------------------------

    Microword Microword::from_bytes(const uint8_t *b)
    {
        Microword w;
        w.hi = b[0];
        for (unsigned i = 1; i < 9; ++i)
            w.lo = w.lo << 8 | b[i];
        return w;
    }

    unsigned Microword::field(unsigned shift, unsigned width) const
    {
        if (shift >= 64)
            return static_cast<unsigned>((uint64_t{hi} >> (shift - 64)) & bits_mask(width));
        uint64_t v = lo >> shift;
        if (shift + width > 64)
            v |= uint64_t{hi} << (64 - shift);
        return static_cast<unsigned>(v & bits_mask(width));
    }

    // -- the Am2901 group ---------------------------------------------------------------------------------------------

    Am2901::Am2901(unsigned bits) : bits_(bits), mask_(bits_mask(bits)) {}

    void Am2901::clear()
    {
        ram_.fill(0);
        q_ = 0;
    }

    Am2901::Result Am2901::compute(unsigned i, unsigned a, unsigned b, uint64_t d, unsigned cin, Fill fill) const
    {
        const unsigned dest = (i >> 6) & 7, func = (i >> 3) & 7, src = i & 7;
        const uint64_t av = ram_[a & 15], bv = ram_[b & 15], q = q_, m = mask_;
        d &= m;
        uint64_t r = 0, s = 0;
        switch (src)
        {
        case OOAP_SRC_AQ: r = av, s = q; break;
        case OOAP_SRC_AB: r = av, s = bv; break;
        case OOAP_SRC_ZQ: r = 0, s = q; break;
        case OOAP_SRC_ZB: r = 0, s = bv; break;
        case OOAP_SRC_ZA: r = 0, s = av; break;
        case OOAP_SRC_DA: r = d, s = av; break;
        case OOAP_SRC_DQ: r = d, s = q; break;
        default: r = d, s = 0; break; // DZ
        }

        Result out;
        out.b = static_cast<uint8_t>(b & 15);
        if (func <= OOAP_FUNC_SUBS)
        {
            // R + S, S - R (S + not R + carry), R - S (R + not S + carry)
            const uint64_t x = func == OOAP_FUNC_SUBR ? (~r & m) : r;
            const uint64_t y = func == OOAP_FUNC_SUBS ? (~s & m) : s;
            const uint64_t total = x + y + cin;
            out.f = total & m;
            out.cout = (total >> bits_) & 1;
            const uint64_t low = m >> 1; // every bit but the top: what carries into it
            const bool into_top = (((x & low) + (y & low) + cin) >> (bits_ - 1)) & 1;
            out.ovr = into_top != out.cout;
        }
        else
        {
            switch (func)
            {
            case OOAP_FUNC_OR: out.f = r | s; break;
            case OOAP_FUNC_AND: out.f = r & s; break;
            case OOAP_FUNC_NOTRS: out.f = ~r & s & m; break;
            case OOAP_FUNC_EXOR: out.f = r ^ s; break;
            default: out.f = ~(r ^ s) & m; break; // EXNOR
            }
        }

        const unsigned top = bits_ - 1;
        uint64_t fill_bit = 0;
        switch (fill)
        {
        case Fill::ZERO: fill_bit = 0; break;
        case Fill::ONE: fill_bit = 1; break;
        case Fill::COUT: fill_bit = out.cout ? 1 : 0; break;
        case Fill::SIGN: fill_bit = (out.f >> top) & 1; break;
        case Fill::NOT_SIGN: fill_bit = ((out.f >> top) & 1) ^ 1; break;
        }
        const uint64_t f = out.f;
        out.y = dest == OOAP_DEST_RAMA ? av : f;
        switch (dest)
        {
        case OOAP_DEST_QREG: out.q_write = true, out.q = f; break;
        case OOAP_DEST_NOP: break;
        case OOAP_DEST_RAMA:
        case OOAP_DEST_RAMF: out.ram_write = true, out.ram = f; break;
        case OOAP_DEST_RAMQD: // RAM and Q one double-length register, down: F's bit 0 into Q's top
            out.ram_write = true, out.ram = fill_bit << top | f >> 1;
            out.q_write = true, out.q = (f & 1) << top | q >> 1;
            break;
        case OOAP_DEST_RAMD:
            out.ram_write = true, out.ram = fill_bit << top | f >> 1;
            out.out_bit = static_cast<int>(f & 1);
            break;
        case OOAP_DEST_RAMQU: // up: Q's top into RAM's bottom, the fill into Q's
            out.ram_write = true, out.ram = ((f << 1) & m) | q >> top;
            out.q_write = true, out.q = ((q << 1) & m) | fill_bit;
            break;
        default: // RAMU
            out.ram_write = true, out.ram = ((f << 1) & m) | fill_bit;
            break;
        }
        out.written = out.ram_write ? out.ram : f;
        return out;
    }

    void Am2901::commit(const Result &r)
    {
        if (r.ram_write)
            ram_[r.b & 15] = r.ram & mask_;
        if (r.q_write)
            q_ = r.q & mask_;
    }

    // -- the Am2910 ---------------------------------------------------------------------------------------------------

    void Am2910::reset()
    {
        stack_.fill(0);
        depth_ = 0;
        r_ = 0;
    }

    void Am2910::push(uint16_t a)
    {
        if (depth_ == DEPTH)
            stack_[DEPTH - 1] = a; // full: the top is written over, and the depth stays
        else
            stack_[depth_++] = a;
    }

    void Am2910::pop()
    {
        if (depth_)
            --depth_;
    }

    uint16_t Am2910::next(unsigned seq, bool cc, uint16_t d, uint16_t upc, uint16_t mapped, uint16_t vector)
    {
        const bool r_zero = (r_ & 0xFFF) == 0;
        auto count_down = [this] { r_ = static_cast<uint16_t>((r_ & 0x1000) | ((r_ - 1) & 0xFFF)); };
        switch (seq)
        {
        case OOAP_SEQ_JZ:
            depth_ = 0;
            return 0;
        case OOAP_SEQ_CJS:
            if (!cc)
                return upc;
            push(upc);
            return d;
        case OOAP_SEQ_JMAP:
            return mapped;
        case OOAP_SEQ_CJP:
            return cc ? d : upc;
        case OOAP_SEQ_PUSH:
            push(upc);
            if (cc)
                r_ = d;
            return upc;
        case OOAP_SEQ_JSRP:
            push(upc);
            return cc ? d : r_;
        case OOAP_SEQ_CJV:
            return cc ? vector : upc;
        case OOAP_SEQ_JRP:
            return cc ? d : r_;
        case OOAP_SEQ_RFCT:
            if (!r_zero)
            {
                count_down();
                return top();
            }
            pop();
            return upc;
        case OOAP_SEQ_RPCT:
            if (!r_zero)
            {
                count_down();
                return d;
            }
            return upc;
        case OOAP_SEQ_CRTN:
        {
            if (!cc)
                return upc;
            const uint16_t t = top();
            pop();
            return t;
        }
        case OOAP_SEQ_CJPP:
            if (!cc)
                return upc;
            pop();
            return d;
        case OOAP_SEQ_LDCT:
            r_ = d;
            return upc;
        case OOAP_SEQ_LOOP:
            if (cc)
            {
                pop();
                return upc;
            }
            return top();
        case OOAP_SEQ_CONT:
            return upc;
        default: // TWB
            if (cc)
            {
                pop();
                if (!r_zero)
                    count_down();
                return upc;
            }
            if (!r_zero)
            {
                count_down();
                return top();
            }
            pop();
            return d;
        }
    }

    // -- the address units --------------------------------------------------------------------------------------------

    namespace
    {
        int64_t floor_mod(int64_t a, int64_t m)
        {
            const int64_t r = a % m;
            return r < 0 ? r + m : r;
        }

        /// i with its low `bits` bits reversed and the bits above them as they are (a bit-reversed unit, H5).
        int64_t bitrev(int64_t i, unsigned bits)
        {
            if (!bits)
                return i;
            const int64_t mask = (int64_t{1} << bits) - 1;
            int64_t low = i & mask, out = 0;
            for (unsigned k = 0; k < bits; ++k, low >>= 1)
                out = out << 1 | (low & 1);
            return (i & ~mask) | out;
        }
    } // namespace

    int64_t AddressUnit::wrap(int64_t i) const
    {
        return mode == CIRCULAR && size ? lo + floor_mod(i - lo, size) : i;
    }

    void AddressUnit::place(int64_t i)
    {
        const int64_t rel = wrap(i) - lo;
        if (rel >= 0 && rel < size)
            index = lo + rel, outside = false;
        else
            outside = true; // the index kept
    }

    void AddressUnit::begin()
    {
        start = index;
        place(index);
        if (mode == CIRCULAR) // a circular unit's start is its first element as placed, so LDPTR counts from it
            start = index;
        row = group = index;
        n = 0, part = 0, own = 0;
    }

    void AddressUnit::step()
    {
        if (part + 1 < w)
            ++part;
        else
        {
            part = 0;
            if (own_rows && ++own == own_rows)
            {
                next_row();
                return;
            }
            const int64_t by = stride * static_cast<int64_t>(w);
            if (mode == BITREV)
                group = row + bitrev(++n, bits) * by;
            else
                group = wrap(group + by);
        }
        const bool was = outside;
        place(group + part);
        outside = outside || was;
    }

    void AddressUnit::next_row()
    {
        row = wrap(row + pitch * static_cast<int64_t>(w));
        n = 0, own = 0, part = 0;
        group = row;
        place(row);
    }

    void AddressUnit::ldptr(int64_t y)
    {
        if (indexed)
        {
            const int64_t k = mode == BITREV ? bitrev(y, bits) : y;
            const int64_t target = row + k * stride * static_cast<int64_t>(w);
            group = target, part = 0;
            if (target - lo >= 0 && target - lo < size)
                index = target, outside = false;
            else
                outside = true;
            return;
        }
        if (y >= -(int64_t{1} << 20) && y < (int64_t{1} << 20))
        {
            const int64_t rel = start - lo + y;
            if (rel >= 0 && rel < size)
            {
                group = wrap(lo + rel), part = 0;
                place(lo + rel);
                return;
            }
        }
        outside = true;
    }

    // -- the .MC file -------------------------------------------------------------------------------------------------

    uint32_t crc32(const uint8_t *data, size_t n)
    {
        uint32_t c = 0xFFFFFFFF;
        for (size_t i = 0; i < n; ++i)
        {
            c ^= data[i];
            for (int k = 0; k < 8; ++k)
                c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
        return ~c;
    }

    bool McFile::parse(const std::vector<uint8_t> &data, int bank, McFile &out, std::string *why, Reason *reason,
                       int calls)
    {
        auto refuse = [why, reason](Reason r, const char *what) {
            if (why)
                *why = what;
            if (reason)
                *reason = r;
            return false;
        };
        constexpr size_t HEADER = 48, WORD = 9, ENTRY = 8, CROM_WORD = 5;
        auto u16 = [&data](size_t at) { return static_cast<unsigned>(data[at] | data[at + 1] << 8); };
        if (data.size() < 6 || std::memcmp(data.data(), "OOAPMC", 6) != 0)
            return refuse(R_MAGIC, "no OOAPMC magic");
        if (data.size() < 7 || data[6] != 2)
            return refuse(R_VERSION, "not format version 2");
        if (data.size() < 8 || data[7] > 1 || (bank >= 0 && data[7] != bank))
            return refuse(R_BANK, "not the bank asked for");
        if (data.size() < HEADER + 4)
            return refuse(R_LENGTHS, "too short for a .MC file");
        const unsigned b = data[7], h = data[9], n = u16(10), m = u16(12), c = u16(14);
        if (h < 12 || n < 1 || n > BANK_WORDS)
            return refuse(R_LENGTHS, "its header or its words' count");
        if (b == 1 && (m < 1 || m > 64 || c))
            return refuse(R_LENGTHS, "an overlay names 1-64 entries and no constant ROM");
        if (b == 0 && (m > MAP_ENTRIES || c > 40960 || c % CROM_WORD))
            return refuse(R_LENGTHS, "its entries' count or its constant ROM's length");
        const size_t size = 4 * size_t{h} + WORD * n + ENTRY * m + c + 4;
        if (data.size() != size)
            return refuse(R_LENGTHS, "its length isn't what its header gives");
        const uint32_t crc = le32(data.data() + size - 4);
        if (crc32(data.data(), size - 4) != crc)
            return refuse(R_CRC, "its CRC-32");
        McFile f;
        f.bank = b;
        f.revision = data[8];
        f.name.assign(data.begin() + 16, data.begin() + 24);
        f.calls = u16(24);
        f.needs = le32(data.data() + 28);
        f.crc = crc;
        size_t p = 4 * size_t{h};
        for (unsigned i = 0; i < n; ++i, p += WORD)
            f.words.push_back(Microword::from_bytes(data.data() + p));
        int last = -1;
        const unsigned base = b * BANK_WORDS;
        for (unsigned i = 0; i < m; ++i, p += ENTRY)
        {
            const unsigned index = u16(p), addr = u16(p + 2);
            const bool overlay_op = index >= 0x180 && index < 0x1C0;
            if (index >= MAP_ENTRIES || static_cast<int>(index) <= last || overlay_op != (b == 1) || addr < base ||
                addr >= base + n)
                return refuse(R_ENTRIES, "a mapping entry");
            last = static_cast<int>(index);
            f.mapping.emplace_back(static_cast<uint16_t>(index), static_cast<uint16_t>(addr));
        }
        if (f.needs & ~KNOWN_NEEDS)
            return refuse(R_NEEDS, "a needs bit this card doesn't know");
        if (b == 1 && calls >= 0 && f.calls > static_cast<unsigned>(calls))
            return refuse(R_CALLS, "more of the call table than bank 0 has");
        for (unsigned i = 0; i < c; i += CROM_WORD, p += CROM_WORD)
        {
            uint64_t w = 0;
            for (unsigned k = 0; k < CROM_WORD; ++k)
                w |= uint64_t{data[p + k]} << (8 * k);
            f.crom.push_back(w);
        }
        out = std::move(f);
        if (reason)
            *reason = R_NONE;
        return true;
    }

    // -- the engine ---------------------------------------------------------------------------------------------------

    Engine::Engine()
    {
        mapping_.fill(NO_ROUTINE);
        reset();
    }

    void Engine::attach_memory(uint8_t *vmem, size_t bytes)
    {
        vmem_ = vmem;
        vmem_slots_ = bytes / SLOT_BYTES;
    }

    void Engine::attach_registers(uint8_t *vregs, size_t bytes)
    {
        vregs_ = vregs;
        vregs_bytes_ = vregs ? bytes / SLOT_BYTES * SLOT_BYTES : 0;
    }

    bool Engine::boot(const McFile &image)
    {
        if (image.bank != 0)
            return false;
        cstore_.fill(Microword{});
        std::copy(image.words.begin(), image.words.end(), cstore_.begin());
        mapping_.fill(NO_ROUTINE);
        named_.fill(false);
        for (const auto &[index, addr] : image.mapping)
            mapping_[index] = addr, named_[index] = true;
        crom_ = image.crom;
        calls_ = image.calls;
        ucode_ = true;
        mant_.clear();
        exp_.clear();
        signs_.fill(0);
        control_ = 0x02;
        ubrk_ = 0;
        opbuf_.fill(0);
        text_.fill(0);
        ends_.clear();
        cycle_ = 0; // the trace's cycle: 0 at power-on and FWRESTART (docs/trace.md; ooap issue 42)
        reset();
        start_trace(); // power-on and FWRESTART start a trace again, from cycle 0 (ooap's docs/trace.md)
        return true;
    }

    void Engine::empty_overlay()
    {
        std::fill(cstore_.begin() + BANK_WORDS, cstore_.end(), Microword{});
        for (unsigned i = 0x180; i < 0x1C0; ++i)
            mapping_[i] = NO_ROUTINE, named_[i] = false;
    }

    bool Engine::load_overlay(const McFile &overlay)
    {
        if (overlay.bank != 1)
            return false;
        empty_overlay();
        std::copy(overlay.words.begin(), overlay.words.end(), cstore_.begin() + BANK_WORDS);
        for (const auto &[index, addr] : overlay.mapping)
            mapping_[index] = addr, named_[index] = true;
        return true;
    }

    void Engine::reset()
    {
        status_ = ucode_ ? (ST_UCODE | ST_IDLE) : ST_IDLE;
        errcode_ = cmd_ = regsel_ = cmd_fmt_ = cmd_mode_ = 0;
        host_pending_ = job_pending_ = job_active_ = serving_ = served_ = halted_ = skip_break_ = false;
        stall_ = 0;
        job_ = Job{};
        flags_ = Flags{};
        sticky_ = 0;
        y_latch_ = e_latch_ = ma_ = mb_ = 0;
        vm_latch_.fill(0);
        rom_index_ = 0;
        fmt_latch_ = 0;
        text_ptr_ = 0;
        count_ = row_count_ = rows_left_ = 0;
        vm_width_ = 8;
        units_ = {};
        seq_.reset();
        upc_ = 0;
    }

    void Engine::reset_scalar()
    {
        if (!job_active_)
        {
            reset();
            return;
        }
        status_ = static_cast<uint8_t>(status_ & ~(ST_BUSY | ST_DONE | ST_ERR | ST_IRQ));
        errcode_ = cmd_ = regsel_ = cmd_fmt_ = cmd_mode_ = 0;
        host_pending_ = serving_ = served_ = false; // a stall the HLE began runs out with no DONE
    }

    void Engine::end_hle_command()
    {
        upc_ = seq_.next(OOAP_SEQ_CRTN, true, 0, upc_, 0, 0); // the routine's return
        for (unsigned r = 8; r < 12; ++r)
            set_register(r, Scratch::M, Scratch::E, 1);
        mant_.set_q(Scratch::Q_M);
        exp_.set_q(Scratch::Q_E);
        sticky_ = 1;
        flags_ = Flags{true, true, true, true, true, true, true};
        fmt_latch_ = Scratch::FMT;
        rom_index_ = Scratch::ROM;
        ma_ = mb_ = Scratch::M;
        if (!serving_)
            return; // CONTROL's RESET came while it ran
        serving_ = false;
        served_ = true;
        status_ = static_cast<uint8_t>((status_ & ~ST_BUSY) | ST_DONE | ST_IRQ);
        busy_cycles_ = cycle_ - cmd_cycle_;
    }

    void Engine::command(uint8_t cmd, uint8_t regsel, uint8_t fmt, const uint8_t *opbuf)
    {
        if (opbuf)
            std::memcpy(opbuf_.data(), opbuf, 8);
        regsel_ = regsel;
        cmd_ = cmd;
        // the format latch and ARGS's exponent hold 4 bits: FMT 16 and up is taken as 15, a reserved code (ooap
        // issue 62), so a load or a store by FMT sets BADOP as 8-15 do
        cmd_fmt_ = fmt < 16 ? fmt : 0x0F;
        cmd_mode_ = control_ & MODE_BITS;
        errcode_ = 0;
        status_ = static_cast<uint8_t>((status_ | ST_BUSY) & ~(ST_DONE | ST_ERR));
        host_pending_ = true;
        // its RSEL and argument selection, format latch and text pointer take effect when CJV serves it (ooap
        // issue 37): a job mid-element keeps its own until its jnext
        cmd_cycle_ = cycle_;
    }

    bool Engine::submit_job(const JobStart &j)
    {
        static constexpr unsigned WIDTH_BYTES[4] = {8, 4, 2, 1}; // WIDTHS's codes
        if (!named_[0x100 + j.op])
            return false;
        job_ = Job{};
        job_.op = j.op, job_.flags = j.flags, job_.widths = j.widths & 0x3F, job_.fmt = j.fmt;
        job_.scalar = j.scalar, job_.modes = j.modes & 0x3F;
        job_.count = j.count, job_.rows = j.rows, job_.param = j.param;
        job_.mode = control_ & MODE_BITS;
        units_ = j.units;
        for (unsigned k = 0; k < 3; ++k)
        {
            AddressUnit &u = units_[k];
            u.width = WIDTH_BYTES[(j.widths >> (2 * k)) & 3];
            u.mode = static_cast<uint8_t>((j.modes >> (2 * k)) & 3);
            u.bits = (j.param >> 8) & 0xFF;
            u.begin();
        }
        job_active_ = true;
        count_ = row_count_ = j.count;
        rows_left_ = static_cast<uint16_t>(std::max<unsigned>(j.rows, 1) - 1);
        text_ptr_ = static_cast<unsigned>(units_[0].address() & 7);
        job_pending_ = true;
        status_ = static_cast<uint8_t>((status_ | ST_JOBS) & ~ST_IDLE);
        return true;
    }

    void Engine::set_trace(std::string *out)
    {
        trace_ = out;
        start_trace();
    }

    void Engine::start_trace()
    {
        trace_start_ = cycle_; // a trace numbers its first microcycle 0, wherever the run is (docs/trace.md)
        if (trace_)
            *trace_ += "# ooap trace 1\n#    cycle upc  microword          d          ed  mf         ef  flags\n";
    }

    bool Engine::condition(unsigned code) const
    {
        switch (code)
        {
        case OOAP_COND_ALWAYS: return true;
        case OOAP_COND_Z: return flags_.z;
        case OOAP_COND_N: return flags_.n;
        case OOAP_COND_C: return flags_.c;
        case OOAP_COND_V: return flags_.v;
        case OOAP_COND_NORM: return flags_.norm;
        case OOAP_COND_ENEG: return flags_.eneg;
        case OOAP_COND_EZERO: return flags_.ezero;
        case OOAP_COND_STICKY: return sticky_ != 0;
        case OOAP_COND_CZERO: return count_ == 0;
        case OOAP_COND_HOST: return host_pending_;
        case OOAP_COND_JOB: return job_pending_;
        case OOAP_COND_Q0: return mant_.q() & 1;
        case OOAP_COND_AODD: return units_[0].index & 1;
        case OOAP_COND_HALT: return !(control_ & CT_RUN); // the host's halt request: CONTROL's RUN clear
        default: return false; // NEVER
        }
    }

    std::pair<uint64_t, unsigned> Engine::args(bool second) const
    {
        // the exponent: FMT in bits 0-3, ROUND in 4 and SINGLE in 7, for both latches. ARGS's mantissa: the
        // command's (REGSEL in byte 2, CMD in byte 4) while one is served, else the job's (FLAGS, WIDTHS, SCALAR,
        // FMT, OP in bytes 0-4); ARGS2's: 0 while a command is served, else the job's PARAM (bytes 0-1), ROWS (2-3)
        // and MODES (4) (ooap issue 46, U6)
        if (serving_)
            return {second ? 0 : uint64_t{regsel_} << 16 | uint64_t{cmd_} << 32,
                    static_cast<unsigned>(cmd_fmt_ | cmd_mode_)};
        if (job_active_)
        {
            const uint64_t m = second ? uint64_t{job_.param} | uint64_t{job_.rows} << 16 | uint64_t{job_.modes} << 32
                                      : uint64_t{job_.flags} | uint64_t{job_.widths} << 8 |
                                            uint64_t{job_.scalar} << 16 | uint64_t{job_.fmt} << 24 |
                                            uint64_t{job_.op} << 32;
            return {m, static_cast<unsigned>((job_.fmt & 0x0F) | job_.mode)};
        }
        return {0, 0};
    }

    std::pair<uint64_t, unsigned> Engine::product(unsigned part) const
    {
        // MA's and MB's bits 39-8, 32 bits each, multiplied whole (ooap issue 46, U1): HI40 the unsigned product's
        // bits 63-24, the 24 below ORed into sticky; FIX, LO32 and HI32 the signed product's bits 47-16, 31-0 and
        // 63-32 at D's bits 39-8; a reserved code 0
        const uint64_t a = (ma_ >> 8) & 0xFFFFFFFF, b = (mb_ >> 8) & 0xFFFFFFFF;
        if (part == OOAP_PROD_HI40)
        {
            const uint64_t p = a * b; // unsigned: a mantissa's
            return {(p >> 24) & M_MASK, (p & 0xFFFFFF) ? 1u : 0u};
        }
        unsigned shift = 0;
        switch (part)
        {
        case OOAP_PROD_FIX: shift = 16; break;
        case OOAP_PROD_LO32: shift = 0; break;
        case OOAP_PROD_HI32: shift = 32; break;
        default: return {0, 0};
        }
        const auto p = static_cast<uint64_t>(sext(a, 32) * sext(b, 32)); // two's complement's 64 bits
        return {((p >> shift) & 0xFFFFFFFF) << 8, 0};
    }

    uint64_t Engine::aligner(unsigned mode, unsigned imm, unsigned &lost) const
    {
        // the barrel shifter (ooap issue 46, U2): the Y latch by 0-40 bits, from IMM, the E latch (0 if it isn't
        // positive) or the leading-zero count; past 40 everything goes. A right shift's bits out go to sticky.
        const uint64_t y = y_latch_ & M_MASK;
        lost = 0;
        uint64_t n = 0;
        switch (mode)
        {
        case OOAP_ALIGN_RIMM: n = imm; break;
        case OOAP_ALIGN_REXP:
        {
            const int64_t e = sext(e_latch_, E_BITS);
            n = e <= 0 ? 0 : static_cast<uint64_t>(e);
            break;
        }
        case OOAP_ALIGN_LIMM:
        {
            const unsigned k = std::min(imm, M_BITS);
            return k >= M_BITS ? 0 : (y << k) & M_MASK;
        }
        case OOAP_ALIGN_LLZC:
        {
            const unsigned k = lzc40(y);
            return k >= M_BITS ? 0 : (y << k) & M_MASK;
        }
        default: return y; // PASS, the reserved code and the latches' codes
        }
        n = std::min<uint64_t>(n, M_BITS);
        if (n == 0)
            return y;
        lost = (y & bits_mask(static_cast<unsigned>(n))) ? 1 : 0;
        return n >= M_BITS ? 0 : y >> n;
    }

    Engine::DBus Engine::dbus(const Microword &w, unsigned imm) const
    {
        DBus d;
        const unsigned src = OOAP_FIELD(w, DSRC);
        if ((src == OOAP_DSRC_VMEM || src == OOAP_DSRC_OPBUF) && fmt_latch_ == FMT_BYTE)
        {
            d.m = src == OOAP_DSRC_OPBUF ? text_[text_ptr_ % TEXT_BYTES] : vm_latch_[text_ptr_ % 8];
            d.e = 40;
            return d;
        }
        if (src == OOAP_DSRC_OPBUF && (fmt_latch_ == FMT_ARGS || fmt_latch_ == FMT_ARGS2))
        {
            const auto [m, e] = args(fmt_latch_ == FMT_ARGS2);
            d.m = m, d.e = e;
            return d;
        }
        if (src == OOAP_DSRC_VMEM || src == OOAP_DSRC_OPBUF)
        {
            const Unpacked u = src == OOAP_DSRC_VMEM ? unpack(fmt_latch_, vm_latch_.data(), vm_width_)
                                                     : unpack(fmt_latch_, opbuf_.data());
            d.m = u.m, d.e = u.e, d.sign = u.sign;
            return d;
        }
        uint64_t v = 0;
        switch (src)
        {
        case OOAP_DSRC_CROM:
        {
            const unsigned a = (imm + rom_index_) & 0x1FFF;
            v = a < crom_.size() ? crom_[a] & M_MASK : 0;
            break;
        }
        case OOAP_DSRC_PROD:
        {
            const auto [p, lost] = product(OOAP_FIELD(w, MSEL));
            v = p, d.lost = lost;
            break;
        }
        case OOAP_DSRC_ALIGN: v = aligner(OOAP_FIELD(w, ALIGN), imm, d.lost); break;
        case OOAP_DSRC_IMM: v = imm; break;
        case OOAP_DSRC_LZC: v = lzc40(y_latch_); break;
        default: v = 0; break; // ZERO
        }
        d.m = v;
        d.e = v & E_MASK;
        return d;
    }

    void Engine::job_exception(unsigned bit)
    {
        static constexpr uint8_t CLASS[] = {0x40, 0x41, 0x42, 0x43}; // OVF, UNF, DZ, OPERR
        if (!job_active_)
            return;
        // the first element with one is kept, with the lowest class it raises (one compare in the card)
        const uint8_t status = CLASS[bit & 3];
        if (job_.first == NO_EXCEPTION)
            job_.first = job_.done, job_.status = status;
        else if (job_.first == job_.done && status < job_.status)
            job_.status = status;
    }

    void Engine::trace_line(uint16_t upc, const Microword &w, const DBus &d, uint64_t mf, uint64_t ef)
    {
        const bool fl[8] = {flags_.z, flags_.n, flags_.c, flags_.v, flags_.norm, flags_.eneg, flags_.ezero,
                            sticky_ != 0};
        char flags[9];
        for (unsigned i = 0; i < 8; ++i)
            flags[i] = fl[i] ? "ZNCVLEXS"[i] : '.';
        flags[8] = 0;
        char line[128];
        std::snprintf(line, sizeof line, "%10llu %04X %02X%016llX %010llX %03llX %010llX %03llX %s\n",
                      static_cast<unsigned long long>(cycle_ - trace_start_), static_cast<unsigned>(upc), static_cast<unsigned>(w.hi),
                      static_cast<unsigned long long>(w.lo), static_cast<unsigned long long>(d.m & M_MASK),
                      static_cast<unsigned long long>(d.e & E_MASK), static_cast<unsigned long long>(mf),
                      static_cast<unsigned long long>(ef), flags);
        *trace_ += line;
    }

    bool Engine::step()
    {
        if (halted_)
            return false;
        if (stall_)
        {
            ++cycle_;
            if (--stall_ == 0)
                end_hle_command();
            return true;
        }
        const uint16_t upc = upc_;
        const Microword w = cstore_[upc & (CSTORE_WORDS - 1)];
        const bool skip = skip_break_;
        skip_break_ = false;
        if (!skip && (OOAP_FIELD(w, BRK) || ((ubrk_ & 0x8000) && (ubrk_ & 0x1FFF) == upc)))
        {
            halted_ = true; // before the word runs: nothing of it happens, and nothing is traced
            status_ |= ST_HALTED;
            return false;
        }
        const unsigned imm = OOAP_FIELD(w, NEXT);
        const unsigned rsel = OOAP_FIELD(w, RSEL);
        unsigned s = 0, dr = 0; // RSEL's s and d: REGSEL's nibbles while a command is served, else the job's SCALAR
        if (serving_)
            s = regsel_ & 7u, dr = (regsel_ >> 4) & 7u;
        else
            s = dr = job_active_ ? (job_.scalar & 7u) : 0u;
        const unsigned a = (rsel & 1) ? s : OOAP_FIELD(w, A);
        const unsigned b = (rsel & 2) ? dr : OOAP_FIELD(w, B);
        const unsigned dsrc = OOAP_FIELD(w, DSRC);
        const DBus d = dbus(w, imm);

        // the slices, with CARRY's carry-in and fill
        unsigned cin = 0;
        Am2901::Fill fill = Am2901::Fill::ZERO;
        switch (OOAP_FIELD(w, CARRY))
        {
        case OOAP_CARRY_ONE: cin = 1; break;
        case OOAP_CARRY_C: cin = flags_.c ? 1 : 0; break;
        case OOAP_CARRY_F1: fill = Am2901::Fill::ONE; break;
        case OOAP_CARRY_FS: fill = sticky_ ? Am2901::Fill::ONE : Am2901::Fill::ZERO; break;
        case OOAP_CARRY_FCO: fill = Am2901::Fill::COUT; break;
        case OOAP_CARRY_FN: fill = Am2901::Fill::SIGN; break;
        case OOAP_CARRY_ONEF1: cin = 1, fill = Am2901::Fill::ONE; break;
        default: break; // Z
        }
        // the sign unit: MSEL, when D isn't the product
        const unsigned sgn = dsrc == OOAP_DSRC_PROD ? 0xFFu : OOAP_FIELD(w, MSEL);
        Am2901::Result mr;
        if (sgn == OOAP_SGN_DSTEP)
        {
            // a divide step (ooap issue 46, U3), the mantissa group's: R + S when the latched N is set, else S - R,
            // the carry-in to match; the shift's fill is the quotient bit, this cycle's F's top bit inverted
            const unsigned mi = (OOAP_FIELD(w, MI) & ~0070u) | (flags_.n ? 0u + OOAP_FUNC_ADD : 0u + OOAP_FUNC_SUBR) << 3;
            mr = mant_.compute(mi, a, b, d.m, flags_.n ? 0 : 1, Am2901::Fill::NOT_SIGN);
        }
        else
            mr = mant_.compute(OOAP_FIELD(w, MI), a, b, d.m, cin, fill);
        const auto er = exp_.compute(OOAP_FIELD(w, EI), a, b, d.e, cin, fill);
        const unsigned sa = signs_[a], sb = signs_[b];
        int new_sign = -1;
        switch (sgn)
        {
        case OOAP_SGN_COPY: new_sign = static_cast<int>(sa); break;
        case OOAP_SGN_NEG: new_sign = static_cast<int>(sa ^ 1); break;
        case OOAP_SGN_CLR: new_sign = 0; break;
        case OOAP_SGN_SET: new_sign = 1; break;
        case OOAP_SGN_XOR: new_sign = static_cast<int>(sa ^ sb); break;
        case OOAP_SGN_XBAR: new_sign = static_cast<int>(d.sign); break;
        case OOAP_SGN_INV: new_sign = static_cast<int>(sb ^ 1); break;
        case OOAP_SGN_N: new_sign = static_cast<int>((mr.f >> (M_BITS - 1)) & 1); break;
        default: break; // KEEP, TSTA, TSTX and TSTLT (with FLAGS, below), DSTEP, the reserved codes
        }

        // the host's side
        const unsigned host = OOAP_FIELD(w, HOST);
        const unsigned hcode = host & 7;
        unsigned text_steps = ((dsrc == OOAP_DSRC_VMEM || dsrc == OOAP_DSRC_OPBUF) && fmt_latch_ == FMT_BYTE) ? 1 : 0;
        switch (hcode)
        {
        case OOAP_HOST_OPBUF: pack(fmt_latch_, mr.y, er.y, sa, opbuf_.data()); break;
        case OOAP_HOST_TEXT:
            text_[text_ptr_ % TEXT_BYTES] = static_cast<uint8_t>(mr.y);
            ++text_steps;
            break;
        case OOAP_HOST_ERR:
        {
            const auto bits = static_cast<uint8_t>(mr.y);
            if (serving_) // a command's, from its CJV to its DONE; otherwise a job's exception (ooap issue 37)
            {
                errcode_ |= bits;
                if (bits) // ERR and IRQ, as DONE sets IRQ (host.md's STATUS; ooap issues 42 and 44)
                    status_ |= ST_ERR | ST_IRQ;
            }
            else
                for (unsigned bit = 0; bit < 4; ++bit) // in a job: the first exception's class, in that order
                    if (bits >> bit & 1)
                    {
                        job_exception(bit);
                        break;
                    }
            break;
        }
        default: break;
        }

        // vector memory and the address units
        const unsigned vmem = OOAP_FIELD(w, VMEM);
        bool latch_vm = false;
        unsigned vm_width = vm_width_;
        std::array<uint8_t, 8> vm{};
        const bool stepping = vmem >= OOAP_VMEM_RDA_STEP && vmem <= OOAP_VMEM_WRD_STEP;
        const unsigned access = stepping ? vmem - OOAP_VMEM_RDA_STEP + OOAP_VMEM_RDA : vmem;
        const bool rd = access >= OOAP_VMEM_RDA && access <= OOAP_VMEM_RDD;
        const bool wr = access >= OOAP_VMEM_WRA && access <= OOAP_VMEM_WRD;
        if (rd || wr)
        {
            AddressUnit &u = units_[(access - OOAP_VMEM_RDA) % 3];
            // vector memory, then the direct mode's registers after it (the reserved handle's, host 0.4)
            const size_t bytes = vmem_slots_ * SLOT_BYTES + vregs_bytes_;
            const unsigned width = u.width;
            // the element's first byte, by the unit's width (H2), and its slot's
            const size_t at = bytes ? static_cast<size_t>(floor_mod(u.address(), static_cast<int64_t>(bytes))) : 0;
            const size_t base = at & ~size_t{7};
            const auto byte = [this](size_t off) {
                const size_t main = vmem_slots_ * SLOT_BYTES;
                return off < main ? vmem_ + off : vregs_ + (off - main);
            };
            if (u.outside || !vmem_) // outside its handle: a read gives 0 and a write is dropped, each with OPERR
            {
                job_exception(3);
                latch_vm = rd;
            }
            else if (rd)
            {
                latch_vm = true;
                // a slot, and a byte read, latch the whole slot; a narrower element goes to the latch's start, the
                // rest 0, or with format 8 (INT32HI) to bytes 4-7 (its first 4 bytes)
                if (width == 8 || fmt_latch_ == FMT_BYTE)
                    std::memcpy(vm.data(), byte(base), 8);
                else if (fmt_latch_ == FMT_INT32HI)
                    std::memcpy(vm.data() + 4, byte(at), std::min(width, 4u));
                else
                    std::memcpy(vm.data(), byte(at), width);
            }
            else if (fmt_latch_ == FMT_BYTE)
            {
                *byte(base + text_ptr_ % 8) = static_cast<uint8_t>(mr.y);
                ++text_steps;
            }
            else
            {
                // only the format's bytes change (docs/microword.md, "The crossbar"): its own place in a slot, or
                // in a narrower element at most its width from the element's start; 9 and 13-15 write nothing
                uint8_t buf[8] = {};
                pack(fmt_latch_, mr.y, er.y, sa, buf);
                const Lanes l = lanes(fmt_latch_);
                if (l.n && width == 8)
                    std::memcpy(byte(base) + l.at, buf + l.at, l.n);
                else if (l.n)
                    std::memcpy(byte(at), buf + l.at, std::min(l.n, width));
            }
            vm_width = width;
            if (stepping)
                u.step();
        }

        // the sequencer, on the conditions the last cycle left
        const bool cc = condition(OOAP_FIELD(w, COND));
        const unsigned seq = OOAP_FIELD(w, SEQ);
        const auto upc_next = static_cast<uint16_t>((upc & 0x1000) | ((upc + 1) & 0xFFF));
        const uint16_t mapped = job_active_ ? mapping_[0x100u + job_.op] : NO_ROUTINE;
        const uint16_t vector = mapping_[cmd_];
        const auto dnext = static_cast<uint16_t>(OOAP_FIELD(w, BANK) << 12 | imm);
        const bool serve = seq == OOAP_SEQ_CJV && cc && host_pending_;
        const bool hle = serve && hle_serve_; // the hybrid: the HLE runs the command (ooap issue 29, D9.2)
        const uint16_t next = hle ? upc_next : seq_.next(seq, cc, dnext, upc_next, mapped, vector);
        const bool jmap = seq == OOAP_SEQ_JMAP;
        if (jmap)
            job_pending_ = false;
        if (seq == OOAP_SEQ_CJV && cc)
            host_pending_ = false;

        // the cycle's end: the registers, the flags, sticky and the latches, all at once
        mant_.commit(mr);
        exp_.commit(er);
        if (new_sign >= 0)
            signs_[b] = static_cast<uint8_t>(new_sign);
        if (host & OOAP_HOST_FLAGS)
        {
            bool n = (mr.f >> (M_BITS - 1)) & 1;
            if (sgn == OOAP_SGN_TSTA)
                n = sa != 0;
            else if (sgn == OOAP_SGN_TSTX)
                n = (sa ^ sb) != 0;
            else if (sgn == OOAP_SGN_TSTLT)
                n = n != mr.ovr; // signed "less than" (ooap issue 46, U5)
            flags_.z = mr.f == 0;
            flags_.n = n;
            flags_.c = mr.cout;
            flags_.v = mr.ovr;
            flags_.norm = (mr.written >> (M_BITS - 1)) & 1;
            flags_.eneg = (er.f >> (E_BITS - 1)) & 1;
            flags_.ezero = er.f == 0;
        }
        sticky_ = (hcode == OOAP_HOST_CLRSTK ? 0 : sticky_) | d.lost | (mr.out_bit > 0 ? 1u : 0u);
        const unsigned align = OOAP_FIELD(w, ALIGN);
        if (align == OOAP_ALIGN_LDMA)
            ma_ = mr.y;
        else if (align == OOAP_ALIGN_LDMB)
            mb_ = mr.y;
        if (latch_vm)
            vm_latch_ = vm, vm_width_ = vm_width;
        if (vmem == OOAP_VMEM_LDROM)
            rom_index_ = static_cast<uint16_t>(mr.y & 0x1FFF);
        else if (vmem == OOAP_VMEM_LDFMT)
            fmt_latch_ = static_cast<uint8_t>(mr.y & 0x0F);
        else if (vmem == OOAP_VMEM_LDPTR && (imm & 3))
            units_[(imm & 3) - 1].ldptr(sext(mr.y, M_BITS));
        if (jmap && job_active_) // the job's format, at its JMAP: a command served before it doesn't leave its FMT
            fmt_latch_ = static_cast<uint8_t>(job_.fmt & 0x0F);
        if (hcode == OOAP_HOST_ENDEL)
        {
            count_ = static_cast<uint16_t>(count_ - 1);
            if (job_active_)
                ++job_.done;
            if (count_ == 0 && rows_left_) // a row's end (H4): every unit to its next row's start, and CZERO only at
            {                              // the last row's end
                --rows_left_;
                count_ = row_count_;
                for (AddressUnit &u : units_)
                    if (!u.own_rows) // a unit that runs its rows by its own steps ignores it
                        u.next_row();
            }
        }
        y_latch_ = mr.y;
        e_latch_ = er.y;
        text_ptr_ = (text_ptr_ + text_steps) % TEXT_BYTES;
        if (serve) // CJV took the command: from here to its DONE it is the command's (ooap issue 37)
        {
            serving_ = true;
            fmt_latch_ = cmd_fmt_;
            text_ptr_ = 0;
        }

        if (trace_)
            trace_line(upc, w, d, mr.f, er.f);
        ++cycle_;
        upc_ = next;
        if (hle)
            stall_ = std::max(1u, hle_serve_()); // the routine's microcycles, its CRTN and DONE in the last

        // DONE and a job's end, at this cycle's end
        if (hcode == OOAP_HOST_DONE && serving_)
        {
            serving_ = false;
            status_ = static_cast<uint8_t>((status_ & ~ST_BUSY) | ST_DONE | ST_IRQ);
            busy_cycles_ = cycle_ - cmd_cycle_;
        }
        else if (hcode == OOAP_HOST_JOBEND && job_active_)
        {
            // every row's elements, not one row's; none for a refusal's class
            const auto done = static_cast<uint16_t>(job_.count * std::max<unsigned>(job_.rows, 1));
            ends_.push_back({job_.op, job_.status, job_.status < 0x44 ? done : uint16_t{0}, job_.first});
            job_active_ = false;
            status_ = static_cast<uint8_t>((status_ & ~ST_JOBS) | ST_IDLE);
        }
        return true;
    }

    uint64_t Engine::run(const std::function<bool(const Engine &)> &until, uint64_t max_cycles)
    {
        const uint64_t start = cycle_;
        while (!until(*this) && cycle_ - start < max_cycles)
            if (!step())
                break;
        return cycle_ - start;
    }
} // namespace ooe::emu::ooap
