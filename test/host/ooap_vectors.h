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
    constexpr uint8_t FLD = 0x01, FST = 0x02, FCMP = 0x0C, FSQRT = 0x0D, FINT = 0x10, FTRUNC = 0x11, FXMUL = 0x20,
                      FXRECIP = 0x22;

    /// The card up, its firmware ready.
    struct Card : Ooap
    {
        Card() { advance_to(MS.time_of(STARTUP_MS + 1)); }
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
    inline void show(const std::string &where, const uint8_t *r, const uint8_t (&got)[8], uint8_t err)
    {
        static int shown = 0;
        const unsigned n = std::min(size_of(r[38]), 8u);
        if (shown++ < 20)
            std::printf("  %s: A %s B %s: got %s ERRCODE %02x, want %s %02x\n", where.c_str(), hex(r + 4, 8).c_str(),
                        hex(r + 12, 8).c_str(), hex(got, n).c_str(), err, hex(r + 20, n).c_str(), r[36]);
    }

    /// One record run, R1 the destination: the result's bytes into `got`. @return ERRCODE, the command's and the FST's
    inline uint8_t answer(Card &c, const uint8_t *r, uint8_t (&got)[8])
    {
        const uint8_t op = r[0], fmt = r[3], out_fmt = r[38];
        const bool fixed = op >= FXMUL && op <= FXRECIP;
        c.write(Ooap::CONTROL, static_cast<uint8_t>(Ooap::CT_RUN | r[2]));
        c.write(Ooap::REGSEL, 0x11);
        c.write(Ooap::FMT, fmt);
        uint8_t err = 0;
        c.operand(r + 4);
        if (fixed)
            err = c.command(op);
        else
        {
            if (op == FLD)
                err = c.command(FLD);
            else
            {
                if (op != FSQRT && op != FINT && op != FTRUNC) // those read B alone
                    c.command(FLD);
                c.operand(r + 12);
                err = c.command(op);
            }
            if (op != FCMP)
            {
                c.write(Ooap::FMT, out_fmt);
                err |= c.command(FST);
            }
        }
        for (unsigned i = 0; i < 8; ++i)
            got[i] = c.peek(Ooap::OPBUF + i);
        return err;
    }

    /// One record: its result and its flags. @return whether the card gave both
    inline bool run_record(Card &c, const uint8_t *r, const std::string &where)
    {
        if (r[1] || r[37]) // a job, or a bound: not this version's
            return false;
        uint8_t got[8];
        const uint8_t err = answer(c, r, got);
        const unsigned n = size_of(r[38]);
        if (n && !std::memcmp(got, r + 20, n) && err == r[36])
            return true;
        show(where, r, got, err);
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
        for (const char *set : {"edge", "basic"})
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
