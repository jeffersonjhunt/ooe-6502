/**
 * @file test_ooap_jobs.cpp
 * @brief The OO-AP's JOB against ooap's job vectors (its contracts/vectors.md, 0.3, the set `job`: host 0.4's 44-byte JOB).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Every record as the contract's "What a build does with a record" says: each handle allocated by its name and size
 * and its bytes moved in by MEM_WRITE, R0-R7 loaded by FLD from MBF40 in the record's mode, the JOB sent, and then
 * its REPLY (status, the elements done, the first exception's element), R0-R7 (by FST to MBF40) and every handle's
 * bytes (by MEM_READ) compared with the record's. The transfers go a word at a time through the card's DMA side,
 * with CTRL's DRQ, words as the card's WIDE feature offers, as the OO-2's DMA controller moves them on channel 4.
 */

#include "ooap_vectors.h"

using namespace ooapvec;

namespace
{
    constexpr size_t JOB_HEADER = 128;
    constexpr uint8_t TAG = 0x5A;

    uint16_t u16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
    uint32_t u32(const uint8_t *p) { return u16(p) | uint32_t{u16(p + 2)} << 16; }
    std::vector<uint8_t> le(uint32_t v, unsigned n)
    {
        std::vector<uint8_t> out;
        for (unsigned i = 0; i < n; ++i)
            out.push_back(static_cast<uint8_t>(v >> (8 * i)));
        return out;
    }
    std::vector<uint8_t> cat(std::initializer_list<std::vector<uint8_t>> parts)
    {
        std::vector<uint8_t> out;
        for (const auto &p : parts)
            out.insert(out.end(), p.begin(), p.end());
        return out;
    }

    /// A command's REPLY: its status and results (the events before it dropped).
    DpCard::Event call(Card &c, uint8_t op, const std::vector<uint8_t> &args)
    {
        CHECK(c.host_command(op, TAG, args));
        for (const auto &e : c.host_events())
            if (e.kind == dp::EV_REPLY && e.tag == TAG)
                return e;
        CHECK(false); // no REPLY came
        return {};
    }

    /// A job file's records: its header checked (contract (c) 0.3: record length 0, format $FF, set "job").
    std::vector<uint8_t> read_jobs(const std::filesystem::path &path, size_t &count)
    {
        std::ifstream in(path, std::ios::binary);
        const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::vector<uint8_t> f(raw.begin(), raw.end());
        const bool ok = f.size() > JOB_HEADER && !std::memcmp(f.data(), "OOAPVEC", 8) && f[8] == 0 && f[9] == 3 &&
                        f[10] == JOB_HEADER && f[12] == 0 && f[13] == 0 && f[19] == 0xFF &&
                        !std::memcmp(f.data() + 72, "job", 4);
        CHECK(ok);
        count = ok ? (f[20] | size_t{f[21]} << 8 | size_t{f[22]} << 16) : 0;
        return ok ? std::vector<uint8_t>(f.begin() + JOB_HEADER, f.end()) : std::vector<uint8_t>{};
    }

    struct Handle
    {
        uint16_t name;
        uint32_t bytes;
        const uint8_t *before, *after;
    };

    /// One record. @return whether the card did all it says
    bool run_job(Card &c, const uint8_t *r, const std::string &where)
    {
        std::vector<Handle> hs;
        const uint8_t *p = r + 152;
        for (unsigned i = 0; i < r[137]; ++i)
        {
            const uint32_t bytes = u16(p + 2) * 8u;
            hs.push_back({u16(p), bytes, p + 8, p + 8 + bytes});
            p += 8 + 2 * bytes;
        }
        c.write(Ooap::CONTROL, static_cast<uint8_t>(Ooap::CT_RUN | r[2]));
        bool ok = true;
        std::string why;
        const auto fail = [&](const std::string &what) {
            ok = false;
            if (why.empty())
                why = what;
        };
        for (const Handle &h : hs)
        {
            if (call(c, dp::MEM_ALLOC, cat({le(h.name, 2), le(h.bytes, 4), le(0, 2)})).status)
                fail("MEM_ALLOC");
            if (call(c, dp::MEM_WRITE, cat({le(h.name, 2), le(0, 4), le(h.bytes, 4)})).status)
                fail("MEM_WRITE");
            for (uint32_t i = 0; i < h.bytes; i += 2)
                c.dack_write_word(static_cast<uint16_t>(h.before[i] | h.before[i + 1] << 8), i + 2 == h.bytes);
            c.host_events(); // XFERDONE
        }
        c.write(Ooap::FMT, MBF40);
        for (unsigned i = 0; i < 8; ++i)
        {
            uint8_t b[8] = {};
            std::memcpy(b, r + 56 + 5 * i, 5);
            c.operand(b);
            c.write(Ooap::REGSEL, static_cast<uint8_t>(i << 4));
            c.command(FLD);
        }

        const DpCard::Event reply = call(c, Ooap::JOB, std::vector<uint8_t>(r + 8, r + 52));
        char got[64];
        std::snprintf(got, sizeof got, "REPLY %02x %u %04x, want %02x %u %04x", reply.status,
                      reply.data.size() >= 4 ? u16(&reply.data[0]) : 0u, reply.data.size() >= 4 ? u16(&reply.data[2]) : 0u,
                      r[136], u16(r + 138), u16(r + 140));
        if (reply.status != r[136] || reply.data.size() != 4 || u16(&reply.data[0]) != u16(r + 138) ||
            u16(&reply.data[2]) != u16(r + 140))
            fail(got);

        for (unsigned i = 0; i < 8; ++i)
        {
            c.write(Ooap::REGSEL, static_cast<uint8_t>(i));
            c.command(FST);
            uint8_t b[5];
            for (unsigned k = 0; k < 5; ++k)
                b[k] = c.peek(Ooap::OPBUF + k);
            if (std::memcmp(b, r + 96 + 5 * i, 5))
                fail("R" + std::to_string(i) + " " + hex(b, 5) + ", want " + hex(r + 96 + 5 * i, 5));
        }
        c.write(dp::CTRL, dp::CTRL_DRQ);
        for (const Handle &h : hs)
        {
            if (call(c, dp::MEM_READ, cat({le(h.name, 2), le(0, 4), le(h.bytes, 4)})).status)
                fail("MEM_READ");
            std::vector<uint8_t> b;
            for (uint32_t i = 0; i < h.bytes; i += 2)
            {
                const uint16_t w = c.dack_read_word(i + 2 == h.bytes);
                b.push_back(static_cast<uint8_t>(w));
                b.push_back(static_cast<uint8_t>(w >> 8));
            }
            c.host_events(); // XFERDONE
            if (std::memcmp(b.data(), h.after, h.bytes))
                for (uint32_t i = 0; i < h.bytes; i += 8)
                    if (std::memcmp(b.data() + i, h.after + i, 8))
                    {
                        fail("handle " + std::to_string(h.name) + " slot " + std::to_string(i / 8) + ": " +
                             hex(b.data() + i, 8) + ", want " + hex(h.after + i, 8));
                        break;
                    }
            call(c, dp::MEM_FREE, le(h.name, 2));
        }
        static int shown = 0;
        if (!ok && shown++ < 20)
            std::printf("  %s: job %s: %s\n", where.c_str(), hex(r + 8, 44).c_str(), why.c_str());
        return ok;
    }
} // namespace

TEST(every_job_record_gives_its_reply_its_registers_and_its_memory)
{
    Card c;
    c.write(dp::CTRL, dp::CTRL_DRQ);
    size_t ran = 0, wrong = 0, files = 0;
    for (const auto &e : std::filesystem::directory_iterator(EMU_OOAP_DIR "/vectors/job"))
    {
        size_t count = 0;
        const std::vector<uint8_t> f = read_jobs(e.path(), count);
        const std::string name = "job/" + e.path().filename().string();
        size_t at = 0;
        for (size_t i = 0; i < count; ++i, ++ran)
        {
            const uint32_t len = at + 8 <= f.size() ? u32(&f[at + 4]) : 0;
            CHECK(len >= 152 && at + len <= f.size());
            if (len < 152 || at + len > f.size())
                break;
            wrong += !run_job(c, &f[at], name + " #" + std::to_string(i));
            at += len;
        }
        CHECK_EQ(at, f.size());
        ++files;
    }
    std::printf("  %zu records in %zu files, %zu wrong\n", ran, files, wrong);
    CHECK(ran > 0);
    CHECK_EQ(wrong, 0u);
}

int main() { return ooe::test::run_all(); }
