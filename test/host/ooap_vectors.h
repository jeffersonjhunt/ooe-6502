#pragma once

/**
 * @file ooap_vectors.h
 * @brief ooap's test vectors (its contracts/vectors.md, 0.1) and GW-BASIC's data, of the same records, run on the OO-AP's model through its registers.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * A suite defines EMU_OOAP_DIR, the vendored release's folder. The records are the test: what each asks of a build
 * is the contract's "What a build does with a record".
 */

#include "harness.h"

#include "ooap.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace ooapvec
{
    using namespace ooe::test;
    using namespace ooe::emu;

    constexpr size_t HEADER = 128, RECORD = 96;
    constexpr uint8_t FLD = 0x01, FST = 0x02, FCMP = 0x0C, FSQRT = 0x0D, FINT = 0x10, FTRUNC = 0x11, FSIN = 0x18,
                      FATAN2 = 0x1C, FLN = 0x1E, FXMUL = 0x20, FXRECIP = 0x22, FTOA = 0x30, ATOF = 0x31;
    constexpr uint8_t MBF40 = 0;
    constexpr size_t TEXT_AT = 48, TEXT_SIZE = 32;

    /// A card's time run on to its next events until its firmware is up (READY, and with it UCODE): no time named,
    /// the start-up the card's own. @return whether it is
    inline bool up(DpCard &c)
    {
        for (int i = 0; i < 1000 && !c.ready(); ++i)
        {
            const timebase::Tick next = c.next_event();
            if (next == Device::NO_EVENT)
                break;
            c.advance_to(next);
        }
        return c.ready();
    }

    /// The card up, its firmware ready.
    struct Card : Ooap
    {
        Card() { up(*this); }
        void operand(const uint8_t *b)
        {
            for (uint32_t i = 0; i < 8; ++i)
                write(OPBUF + i, b[i]);
        }
        /// CMD, then time until BUSY clears. @return ERRCODE
        uint8_t command(uint8_t cmd)
        {
            write(CMD, cmd);
            if (peek(STATUS) & ST_BUSY)
                advance_to(next_event());
            CHECK_EQ(peek(STATUS) & (ST_BUSY | ST_DONE), ST_DONE);
            return peek(ERRCODE);
        }
    };

    inline unsigned size_of(uint8_t format)
    {
        constexpr unsigned n[8] = {5, 4, 1, 2, 4, 4, 4, 8};
        return format < 8 ? n[format] : 0;
    }

    inline std::string hex(const uint8_t *b, unsigned n)
    {
        std::string s;
        char t[3];
        for (unsigned i = 0; i < n; ++i)
        {
            std::snprintf(t, sizeof t, "%02x", b[i]);
            s += t;
        }
        return s;
    }

    /// A record the card got wrong, the first 20 of them.
    inline void show(const std::string &where, const uint8_t *r, const std::string &got, uint8_t err)
    {
        static int shown = 0;
        const unsigned n = std::min(size_of(r[38]), 8u);
        if (shown++ < 20)
            std::printf("  %s: A %s B %s: got %s ERRCODE %02x, want %s %s %02x\n", where.c_str(), hex(r + 4, 8).c_str(),
                        hex(r + 12, 8).c_str(), got.c_str(), err, hex(r + 20, n).c_str(), hex(r + 28, n).c_str(), r[36]);
    }

    /// What the card gave: the result's 8 bytes, the second result's (R2 stored, after FATAN2), TEXT, ERRCODE.
    struct Answer
    {
        uint8_t result[8]{}, second[8]{};
        uint8_t text[TEXT_SIZE]{};
        uint8_t err{0};
    };

    /// One record run, R1 the destination (R2 FATAN2's second): what the card gave. ERRCODE is the command's and the
    /// FSTs', and for FTOA its source's load as well (the contract's "What a build does with a record").
    inline Answer answer(Card &c, const uint8_t *r)
    {
        Answer a;
        const uint8_t op = r[0], fmt = r[3], out_fmt = r[38];
        const bool fixed = op >= FXMUL && op <= FXRECIP;
        c.write(Ooap::CONTROL, static_cast<uint8_t>(Ooap::CT_RUN | r[2]));
        c.write(Ooap::REGSEL, 0x11);
        c.write(Ooap::FMT, fmt);
        c.operand(r + 4);
        if (fixed)
            a.err = c.command(op);
        else if (op == FTOA)
        {
            a.err = c.command(FLD);
            a.err |= c.command(FTOA);
        }
        else
        {
            if (op == ATOF)
            {
                for (uint32_t i = 0; i < TEXT_SIZE; ++i)
                    c.write(Ooap::TEXT + i, r[TEXT_AT + i]);
                a.err = c.command(ATOF);
            }
            else if (op == FLD)
                a.err = c.command(FLD);
            else
            {
                if (op != FSQRT && op != FINT && op != FTRUNC && (op < FSIN || op > FLN || op == FATAN2))
                    c.command(FLD); // those read B alone
                c.operand(r + 12);
                a.err = c.command(op);
            }
            if (op != FCMP)
            {
                c.write(Ooap::FMT, out_fmt);
                if (op == FATAN2)
                {
                    c.write(Ooap::REGSEL, 0x02);
                    a.err |= c.command(FST);
                    for (unsigned i = 0; i < 8; ++i)
                        a.second[i] = c.peek(Ooap::OPBUF + i);
                    c.write(Ooap::REGSEL, 0x11);
                }
                a.err |= c.command(FST);
            }
        }
        for (unsigned i = 0; i < 8; ++i)
            a.result[i] = c.peek(Ooap::OPBUF + i);
        for (uint32_t i = 0; i < TEXT_SIZE; ++i)
            a.text[i] = c.peek(Ooap::TEXT + i);
        return a;
    }

    /// A stored MBF40 or MBF32 value as a whole number that counts the values of `bits` bits in order, so two of
    /// them are that many ulps apart.
    inline int64_t ordinal(const uint8_t *b, uint8_t format, bool single)
    {
        uint8_t err = 0;
        ooap::Bytes v{};
        std::copy_n(b, 8, v.begin());
        const ooap::Value x = ooap::load(v, format, ooap::Mode{true, false}, err);
        if (x.zero())
            return 0;
        const int64_t k = (int64_t{x.exp} << 31 | (x.mant & 0x7FFFFFFF)) >> (single ? 8 : 0);
        return x.neg ? -k : k;
    }

    /// One record: its result and its flags (and its second result, its text). @return whether the card gave them
    inline bool run_record(Card &c, const uint8_t *r, const std::string &where)
    {
        if (r[1]) // a job: test_ooap_jobs's
            return false;
        const Answer a = answer(c, r);
        const unsigned n = size_of(r[38]);
        bool ok = a.err == r[36] && !std::memcmp(a.second, r + 28, 8);
        if (r[0] == FTOA)
            ok = ok && !std::memcmp(a.text, r + TEXT_AT, TEXT_SIZE);
        else if (r[37]) // within r[37] ulps of the true value, correctly rounded
        {
            const bool single = r[38] != MBF40;
            const int64_t d = ordinal(a.result, r[38], single) - ordinal(r + 20, r[38], single);
            ok = ok && n && (d < 0 ? -d : d) <= r[37];
        }
        else
            ok = ok && n && !std::memcmp(a.result, r + 20, n);
        if (ok)
            return true;
        std::string got = hex(a.result, std::min(n, 8u)) + " " + hex(a.second, std::min(n, 8u));
        if (r[0] == FTOA)
            got += " \"" + std::string(reinterpret_cast<const char *>(a.text)) + "\" want \"" +
                   std::string(reinterpret_cast<const char *>(r + TEXT_AT)) + "\"";
        show(where, r, got, a.err);
        return false;
    }

    /// A contract's file: its records, its magic, version and lengths checked; empty if they're wrong.
    inline std::vector<uint8_t> read_records(const std::filesystem::path &path, const char *magic)
    {
        std::ifstream in(path, std::ios::binary);
        const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::vector<uint8_t> f(raw.begin(), raw.end());
        const bool ok = f.size() > HEADER && !std::memcmp(f.data(), magic, 8) && f[8] == 0 && f[10] == HEADER &&
                        f[12] == RECORD &&
                        f.size() == HEADER + (f[20] | size_t{f[21]} << 8 | size_t{f[22]} << 16) * RECORD;
        CHECK(ok);
        return ok ? std::vector<uint8_t>(f.begin() + HEADER, f.end()) : std::vector<uint8_t>{};
    }

    /// Every file of both sets whose operation is fixed point (`fixed`), or isn't. @return the records run
    inline size_t run_vectors(bool fixed)
    {
        Card c;
        size_t ran = 0, wrong = 0;
        for (const char *set : {"edge", "basic", "card", "bound"})
            for (const auto &e : std::filesystem::directory_iterator(std::string(EMU_OOAP_DIR "/vectors/") + set))
            {
                const std::vector<uint8_t> f = read_records(e.path(), "OOAPVEC");
                const std::string name = std::string(set) + "/" + e.path().filename().string();
                if (f.empty() || (f[0] >= FXMUL && f[0] <= FXRECIP) != fixed)
                    continue;
                for (size_t i = 0; i < f.size() / RECORD; ++i, ++ran)
                    wrong += !run_record(c, &f[i * RECORD], name + " #" + std::to_string(i));
            }
        std::printf("  %zu records, %zu wrong\n", ran, wrong);
        CHECK_EQ(wrong, 0u);
        return ran;
    }
} // namespace ooapvec
