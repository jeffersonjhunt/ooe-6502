/**
 * @file test_ooap_direct.cpp
 * @brief The OO-AP's direct mode (host 0.4) through its registers and the ring: the vector registers, DIN, DSEEK,
 *        DWIN, DOP, PROG_DEF and DRUN, beside the ring's jobs; and PRECMD.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's contracts/host.md ("The direct mode", "PROG_DEF and PROG_FREE", the errors and the resets) and docs/spec.md
 * (section 7) are what each case holds the model to (ooe-6502 issue 159). The ring's side runs an overlay's
 * operation on the engine where a job must be under way while the direct mode works: example.mc's BSEARCH ($80),
 * assembled at the pin beside the traces (test/host/ooap_traces, tools/ooap_traces.py).
 */

#include "ooap_vectors.h"

#define OOAP 0 // the registers' names as offsets in the card's block
#include "../../ooap/0.7/ooap.h"

#include <functional>
#include <optional>

using namespace ooapvec;

namespace
{
    constexpr uint8_t TAG = 0x44;
    constexpr uint8_t FXMUL_CMD = 0x20;

    std::vector<uint8_t> read_file(const std::string &path)
    {
        std::ifstream f(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    }
    std::vector<uint8_t> overlay_file(const char *name) { return read_file(std::string(EMU_OOAP_TRACES) + "/" + name); }

    std::vector<uint8_t> le(uint32_t v, unsigned n)
    {
        std::vector<uint8_t> out;
        for (unsigned i = 0; i < n; ++i)
            out.push_back(static_cast<uint8_t>(v >> (8 * i)));
        return out;
    }
    void put(std::vector<uint8_t> &d, size_t at, uint32_t v, unsigned n)
    {
        for (unsigned i = 0; i < n; ++i)
            d[at + i] = static_cast<uint8_t>(v >> (8 * i));
    }

    struct Seen
    {
        std::vector<DpCard::Event> all;
        size_t used = 0;
        void take(Card &c)
        {
            for (auto &e : c.host_events())
                all.push_back(e);
        }
        std::optional<DpCard::Event> next(uint8_t kind, uint8_t tag = TAG)
        {
            for (size_t i = used; i < all.size(); ++i)
                if (all[i].kind == kind && all[i].tag == tag)
                {
                    std::swap(all[i], all[used]);
                    return all[used++];
                }
            return std::nullopt;
        }
    };

    /// The card's time run on to its next events until `done` holds or nothing is due. @return whether it holds
    bool run_until(Card &c, Seen &seen, const std::function<bool()> &done)
    {
        for (int i = 0; i < 1 << 22; ++i)
        {
            seen.take(c);
            if (done())
                return true;
            const timebase::Tick next = c.next_event();
            if (next == Device::NO_EVENT)
                break;
            c.advance_to(next);
        }
        seen.take(c);
        return done();
    }

    DpCard::Event call(Card &c, Seen &seen, uint8_t op, const std::vector<uint8_t> &args, uint8_t tag = TAG)
    {
        CHECK(c.host_command(op, tag, args));
        std::optional<DpCard::Event> r;
        run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY, tag)).has_value(); });
        CHECK(r.has_value());
        return r ? *r : DpCard::Event{0, 0, 0xFF, 0, {}};
    }

    void alloc(Card &c, Seen &seen, uint16_t h, uint32_t bytes)
    {
        auto a = le(h, 2);
        const auto s = le(bytes, 4);
        a.insert(a.end(), s.begin(), s.end());
        a.push_back(0);
        a.push_back(0);
        CHECK_EQ(call(c, seen, dp::MEM_ALLOC, a).status, 0);
    }

    /// INT32 elements a slot each, as BSEARCH takes them.
    std::vector<uint8_t> slots32(const std::vector<int32_t> &xs)
    {
        std::vector<uint8_t> out;
        for (int32_t x : xs)
        {
            const auto b = le(static_cast<uint32_t>(x), 4);
            out.insert(out.end(), b.begin(), b.end());
            out.insert(out.end(), 4, 0);
        }
        return out;
    }

    /// A JOB record: OP, FMT, COUNT, WIDTHS, FLAGS, and A, B and D's handle, first element and stride.
    struct Opd
    {
        uint16_t handle{0};
        uint32_t first{0};
        int16_t stride{1};
    };
    std::vector<uint8_t> job(uint8_t op, uint8_t fmt, uint16_t count, uint8_t widths, uint8_t flags, Opd a, Opd b,
                             Opd d)
    {
        std::vector<uint8_t> j(OOAP_J_LEN, 0);
        j[OOAP_J_OP] = op;
        j[OOAP_J_FLAGS] = flags;
        j[OOAP_J_WIDTHS] = widths;
        j[OOAP_J_FMT] = fmt;
        put(j, OOAP_J_COUNT, count, 2);
        const Opd o[3] = {a, b, d};
        const unsigned at[3] = {OOAP_J_A, OOAP_J_B, OOAP_J_D};
        for (unsigned k = 0; k < 3; ++k)
        {
            put(j, at[k] + OOAP_JO_HANDLE, o[k].handle, 2);
            put(j, at[k] + OOAP_JO_OFF, o[k].first, 3);
            put(j, at[k] + OOAP_JO_STRIDE, static_cast<uint16_t>(o[k].stride), 2);
        }
        return j;
    }
    /// BSEARCH (example.mc's $80): A the keys, B the table (its length, then its values; stride 0), D the indices.
    std::vector<uint8_t> bsearch(uint16_t count, Opd a, Opd b, Opd d)
    {
        b.stride = 0;
        return job(0x80, OOAP_FMT_INT32, count, 0, 0, a, b, d);
    }

    std::vector<uint8_t> dop(uint8_t op, uint8_t mode, unsigned dst, unsigned src, uint8_t src2)
    {
        return {op, mode, static_cast<uint8_t>(dst << 4 | src), src2};
    }
    void issue(Card &c, const std::vector<uint8_t> &d)
    {
        for (unsigned i = 0; i < 4; ++i)
            c.write(OOAP_DOP + i, d[i]);
    }

    /// PROG_DEF's record: the program, its registers, its flags, and its steps (each a DOP's 4 bytes or a JOB's 44).
    std::vector<uint8_t> prog(uint8_t n, uint8_t in, uint8_t out, uint8_t flags,
                              const std::vector<std::vector<uint8_t>> &steps)
    {
        std::vector<uint8_t> r = {n, in, out, flags};
        for (const auto &s : steps)
        {
            r.push_back(s.size() == OOAP_DOP_LEN ? OOAP_PS_DOP : OOAP_PS_JOB);
            r.insert(r.end(), s.begin(), s.end());
        }
        return r;
    }

    void pointer(Card &c, uint32_t reg, uint8_t byte, uint8_t vreg)
    {
        c.write(reg, byte);
        c.write(reg + 1, vreg);
    }
    /// DIN's writes of `bytes` from register `vreg`'s byte `at` on.
    void din(Card &c, unsigned vreg, unsigned at, const std::vector<uint8_t> &bytes)
    {
        pointer(c, OOAP_DWPTR, static_cast<uint8_t>(at), static_cast<uint8_t>(vreg));
        for (size_t i = 0; i < bytes.size(); ++i)
            c.write(OOAP_DIN + (i & 1), bytes[i]);
    }
    /// A register's 64 bytes through DWIN, DRPTR left at `vreg`'s byte 0.
    std::vector<uint8_t> vreg(Card &c, unsigned v)
    {
        std::vector<uint8_t> out;
        for (unsigned w = 0; w < 4; ++w)
        {
            pointer(c, OOAP_DRPTR, static_cast<uint8_t>(16 * w), static_cast<uint8_t>(v));
            for (unsigned i = 0; i < 16; ++i)
                out.push_back(c.peek(OOAP_DWIN + i));
        }
        pointer(c, OOAP_DRPTR, 0, static_cast<uint8_t>(v));
        return out;
    }
    uint8_t dstat(const Card &c) { return c.peek(OOAP_DSTAT); }
    /// The direct mode's time run on until its run ends (BUSY clear).
    void finish(Card &c, Seen &seen)
    {
        CHECK(run_until(c, seen, [&] { return !(dstat(c) & OOAP_DS_BUSY); }));
    }
    uint16_t delem(const Card &c) { return static_cast<uint16_t>(c.peek(OOAP_DELEM) | c.peek(OOAP_DELEM + 1) << 8); }

    /// A lone DOP that changes nothing anyone reads (V15 to itself): its issue clears DSTAT's DONE, ERR and DERR.
    void clear(Card &c, Seen &seen)
    {
        issue(c, dop(OOAP_OP_VCOPY, OOAP_DM_W8, 15, 15, 0));
        finish(c, seen);
        CHECK_EQ(dstat(c) & (OOAP_DS_ERR | OOAP_DS_BUSY), 0);
        c.write(OOAP_DCTL, OOAP_DC_IACK);
    }

    /// The example overlay, loaded by UCLOAD.
    void load_example(Card &c, Seen &seen)
    {
        const auto f = overlay_file("example.mc");
        std::vector<uint8_t> a = {1, 0, 0, 0};
        const auto l = le(static_cast<uint32_t>(f.size()), 4);
        a.insert(a.end(), l.begin(), l.end());
        CHECK_EQ(call(c, seen, OOAP_UCLOAD, a).status, 0);
        c.write(dp::CTRL, dp::CTRL_DRQ);
        for (size_t i = 0; i < f.size(); ++i)
            c.dack_write(f[i], i + 1 == f.size());
        std::optional<DpCard::Event> x;
        run_until(c, seen, [&] { return (x = seen.next(dp::EV_XFERDONE)).has_value(); });
        CHECK(x.has_value() && x->status == 0);
    }

    const std::vector<int32_t> TABLE = {6, -90, -4, 3, 17, 250, 4000}, KEYS = {17, -90, 5, 4000, 3, -4, 9, 250};
    const std::vector<int32_t> FOUND = {3, 0, -1, 5, 2, 1, -1, 4};
    /// Handles 1 (the keys), 2 (the table) and 3 (D) for BSEARCH.
    void bsearch_handles(Card &c, Seen &seen)
    {
        alloc(c, seen, 1, static_cast<uint32_t>(8 * KEYS.size()));
        alloc(c, seen, 2, static_cast<uint32_t>(8 * TABLE.size()));
        alloc(c, seen, 3, static_cast<uint32_t>(8 * KEYS.size()));
        CHECK(c.handle_write(1, 0, slots32(KEYS)));
        CHECK(c.handle_write(2, 0, slots32(TABLE)));
    }
    std::vector<uint8_t> found_bytes() { return slots32(FOUND); }
} // namespace

TEST(direct_program_answers)
{
    // The failure it guards: a program's steps giving another answer than the same work sent as ring jobs (the two
    // front-end paths set up the address units apart). Ring: D3 = A1 + A2 (SAT), D4 = D3 x A2 (SAT), INT16. The
    // program: V0 = A1 + A2 by a JOB step, V1 = A2 by another, V2 = V0 x V1 by a DOP, and V2 to handle 5.
    Card c;
    Seen seen;
    std::vector<uint8_t> a(64), b(64);
    for (unsigned i = 0; i < 32; ++i)
    {
        const int16_t x = static_cast<int16_t>(i * 1931 - 30000), y = static_cast<int16_t>(i % 5 == 0 ? 32000 : i * 37 - 400);
        put(a, 2 * i, static_cast<uint16_t>(x), 2);
        put(b, 2 * i, static_cast<uint16_t>(y), 2);
    }
    for (uint16_t h = 1; h <= 5; ++h)
        alloc(c, seen, h, 64);
    CHECK(c.handle_write(1, 0, a));
    CHECK(c.handle_write(2, 0, b));
    const uint8_t w16 = OOAP_JW_2 << OOAP_JW_A | OOAP_JW_2 << OOAP_JW_B | OOAP_JW_2 << OOAP_JW_D;
    const auto r1 = call(c, seen, OOAP_JOB, job(OOAP_OP_VADD, OOAP_FMT_INT16, 32, w16, OOAP_JF_SAT, {1}, {2}, {3}));
    const auto r2 = call(c, seen, OOAP_JOB, job(OOAP_OP_VMUL, OOAP_FMT_INT16, 32, w16, OOAP_JF_SAT, {3}, {2}, {4}));
    CHECK_EQ(r1.status, OOAP_E_OVF); // the sum saturates: the direct run's first exception must be the same one
    const std::vector<uint8_t> want = c.handle_read(4, 0, 64);

    const uint16_t V = OOAP_VREG_HANDLE;
    const auto def = prog(1, 0, 2, 0,
                          {job(OOAP_OP_VADD, OOAP_FMT_INT16, 32, w16, OOAP_JF_SAT, {1}, {2}, {V, 0}),
                           job(OOAP_OP_VCOPY, OOAP_FMT_INT16, 32, w16, 0, {2}, {}, {V, 32}),
                           dop(OOAP_OP_VMUL, OOAP_DM_W16 | OOAP_DM_SAT, 2, 0, 1),
                           job(OOAP_OP_VCOPY, OOAP_FMT_INT16, 32, w16, 0, {V, 64}, {}, {5})});
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF, def).status, 0);
    c.write(OOAP_VL, 32);
    c.write(OOAP_DRUN, 1);
    CHECK(dstat(c) & OOAP_DS_BUSY); // set by the write
    finish(c, seen);
    CHECK_EQ(c.peek(OOAP_DRPTR + 1), 2); // the program's end: DRPTR at its output register
    CHECK(c.handle_read(5, 0, 64) == want);
    CHECK(vreg(c, 2) == want);
    CHECK_EQ(dstat(c) & ~OOAP_DS_IRQ, OOAP_DS_DONE | OOAP_DS_ERR | OOAP_EC_OVF);
    CHECK_EQ(c.peek(OOAP_DERR), r1.status);
    CHECK_EQ(delem(c), r1.data[2] | r1.data[3] << 8);
    CHECK_EQ(c.peek(OOAP_DPSTEP), 0);
    CHECK_EQ(r2.data[0] | r2.data[1] << 8, 32);
}

TEST(direct_window_read_no_side_effect)
{
    // The failure it guards: DWIN built as a port, so a read moves DRPTR or what the next read or instruction sees.
    Card c;
    Seen seen;
    std::vector<uint8_t> v(64);
    for (unsigned i = 0; i < 64; ++i)
        v[i] = static_cast<uint8_t>(i * 7 + 1);
    din(c, 3, 0, v);
    pointer(c, OOAP_DRPTR, 8, 3);
    for (int pass = 0; pass < 3; ++pass)
        for (unsigned i = 0; i < 16; ++i)
            CHECK_EQ(c.peek(OOAP_DWIN + i), v[8 + i]);
    for (unsigned i = 15; i < 16; --i) // the other way round, too
        CHECK_EQ(c.read(OOAP_DWIN + i), v[8 + i]);
    CHECK_EQ(c.peek(OOAP_DRPTR), 8);
    CHECK_EQ(c.peek(OOAP_DRPTR + 1), 3);
    pointer(c, OOAP_DRPTR, 56, 3); // past the register's last byte, $FF
    for (unsigned i = 0; i < 16; ++i)
        CHECK_EQ(c.read(OOAP_DWIN + i), i < 8 ? v[56 + i] : 0xFF);
    c.write(OOAP_VL, 64);
    issue(c, dop(OOAP_OP_VADD, OOAP_DM_W8, 4, 3, 3));
    finish(c, seen);
    std::vector<uint8_t> twice(64);
    for (unsigned i = 0; i < 64; ++i)
        twice[i] = static_cast<uint8_t>(2 * v[i]);
    CHECK(vreg(c, 4) == twice);
    CHECK(vreg(c, 4) == twice);
    CHECK(vreg(c, 3) == v);
}

TEST(direct_sees_seek_writes)
{
    // The failure it guards: an instruction not seeing a DSEEK made before it (the seek and the instruction take
    // different paths), including a seek made while a ring job runs.
    Card c;
    Seen seen;
    load_example(c, seen);
    bsearch_handles(c, seen);
    alloc(c, seen, 4, 32);
    std::vector<uint8_t> m(32);
    for (unsigned i = 0; i < 32; ++i)
        m[i] = static_cast<uint8_t>(0xC0 ^ (i * 13));
    CHECK(c.handle_write(4, 0, m));
    const auto seek = [&c](uint16_t h, uint32_t at) {
        const auto b = le(h, 2), o = le(at, 3);
        c.write(OOAP_DSEEK + 0, b[0]);
        c.write(OOAP_DSEEK + 1, b[1]);
        for (unsigned i = 0; i < 3; ++i)
            c.write(OOAP_DSEEK + 2 + i, o[i]);
    };

    seek(4, 8);
    CHECK_EQ(c.peek(OOAP_DSEEK + 2), 8);
    c.write(OOAP_VL, 8);
    issue(c, dop(OOAP_OP_VLD, OOAP_DM_W8, 0, 0, 0));
    finish(c, seen);
    CHECK_EQ(c.peek(OOAP_DERR), 0);
    const auto v0 = vreg(c, 0);
    CHECK(std::vector<uint8_t>(v0.begin(), v0.begin() + 8) ==
          std::vector<uint8_t>(m.begin() + 8, m.begin() + 16));
    CHECK_EQ(c.peek(OOAP_DSEEK), 0); // off at the run's end

    // DIN's writes go to the seek, and step it; the VLD after them reads from where they left it
    seek(4, 16);
    for (const uint8_t x : {uint8_t{0xAA}, uint8_t{0xBB}, uint8_t{0xCC}, uint8_t{0xDD}})
        c.write(OOAP_DIN, x);
    c.write(OOAP_VL, 4);
    issue(c, dop(OOAP_OP_VLD, OOAP_DM_W8, 1, 0, 0));
    finish(c, seen);
    const auto after = c.handle_read(4, 0, 32);
    CHECK(std::vector<uint8_t>(after.begin() + 16, after.begin() + 20) == (std::vector<uint8_t>{0xAA, 0xBB, 0xCC, 0xDD}));
    const auto v1 = vreg(c, 1);
    CHECK(std::vector<uint8_t>(v1.begin(), v1.begin() + 4) ==
          std::vector<uint8_t>(m.begin() + 20, m.begin() + 24));

    // while a ring job runs: the seek lands, and the instruction sees it, without waiting for the job
    CHECK(c.host_command(OOAP_JOB, 1, bsearch(8, {1}, {2}, {3})));
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
    seek(4, 24);
    c.write(OOAP_VL, 8);
    issue(c, dop(OOAP_OP_VLD, OOAP_DM_W8, 5, 0, 0));
    CHECK(run_until(c, seen, [&] { return !(dstat(c) & OOAP_DS_BUSY); }));
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_JOBS); // done before the ring's job
    const auto v5 = vreg(c, 5);
    CHECK(std::vector<uint8_t>(v5.begin(), v5.begin() + 8) ==
          std::vector<uint8_t>(m.begin() + 24, m.begin() + 32));
    std::optional<DpCard::Event> r;
    CHECK(run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY, 1)).has_value(); }));
    CHECK(r && r->status == 0);
    CHECK(c.handle_read(3, 0, 64) == found_bytes());
}

TEST(direct_job_waits_for_ring_job)
{
    // The failure it guards: a program's JOB step starting inside a ring job (both are "a job pending"), so the two
    // share the address units. The step waits for the ring's job to end, then goes before the next ring JOB.
    Card c;
    Seen seen;
    load_example(c, seen);
    bsearch_handles(c, seen);
    alloc(c, seen, 5, 64); // the step's D
    alloc(c, seen, 6, 64); // the next ring JOB's D: a copy of 5
    std::vector<uint8_t> v(64);
    for (unsigned i = 0; i < 64; ++i)
        v[i] = static_cast<uint8_t>(0x30 + i);
    din(c, 0, 0, v);
    const uint16_t V = OOAP_VREG_HANDLE;
    const uint8_t w4 = OOAP_JW_4 << OOAP_JW_A | OOAP_JW_4 << OOAP_JW_D; // 4-byte elements: every byte copied
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF,
                  prog(4, 0, OOAP_PD_NOOUT, 0, {job(OOAP_OP_VCOPY, OOAP_FMT_INT32, 16, w4, 0, {V, 0}, {}, {5})}))
                 .status,
             0);
    CHECK(c.host_command(OOAP_JOB, 1, bsearch(8, {1}, {2}, {3})));
    CHECK(c.host_command(OOAP_JOB, 2, job(OOAP_OP_VCOPY, OOAP_FMT_INT32, 16, w4, 0, {5}, {}, {6})));
    REQUIRE(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
    c.write(OOAP_DRUN, 4);
    std::optional<DpCard::Event> r1, r2;
    bool early = false;
    CHECK(run_until(c, seen, [&] {
        if (c.peek(OOAP_STATUS) & OOAP_ST_JOBS)
        {
            early = early || c.handle_read(5, 0, 64) != std::vector<uint8_t>(64, 0) ||
                    !(dstat(c) & OOAP_DS_BUSY);
            return false;
        }
        r1 = r1 ? r1 : seen.next(dp::EV_REPLY, 1);
        r2 = r2 ? r2 : seen.next(dp::EV_REPLY, 2);
        return r1 && r2 && !(dstat(c) & OOAP_DS_BUSY);
    }));
    CHECK(!early); // nothing of the step while the ring's job ran
    CHECK(r1 && r1->status == 0);
    CHECK(r2 && r2->status == 0);
    CHECK(c.handle_read(3, 0, 64) == found_bytes()); // the ring's job, undisturbed
    CHECK(c.handle_read(5, 0, 64) == v);
    CHECK(c.handle_read(6, 0, 64) == v); // the direct job went before the ring JOB behind it
    CHECK_EQ(dstat(c) & ~OOAP_DS_IRQ, OOAP_DS_DONE);
}

TEST(direct_job_waits_for_ucload)
{
    // The failure it guards: a program's JOB step reached while a UCLOAD transfer is open never running after the
    // load ends (R161-1), so the run stays BUSY and the ring JOB behind the load never replies.
    Card c;
    Seen seen;
    alloc(c, seen, 5, 64);
    alloc(c, seen, 6, 64);
    std::vector<uint8_t> v(64);
    for (unsigned i = 0; i < 64; ++i)
        v[i] = static_cast<uint8_t>(0x80 + i);
    din(c, 0, 0, v);
    const uint16_t V = OOAP_VREG_HANDLE;
    const uint8_t w4 = OOAP_JW_4 << OOAP_JW_A | OOAP_JW_4 << OOAP_JW_D;
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF,
                  prog(4, 0, OOAP_PD_NOOUT, 0, {job(OOAP_OP_VCOPY, OOAP_FMT_INT32, 16, w4, 0, {V, 0}, {}, {5})}))
                 .status,
             0);
    const auto f = overlay_file("example.mc");
    std::vector<uint8_t> a = {1, 0, 0, 0};
    const auto l = le(static_cast<uint32_t>(f.size()), 4);
    a.insert(a.end(), l.begin(), l.end());
    CHECK_EQ(call(c, seen, OOAP_UCLOAD, a, 1).status, 0); // the transfer is open
    c.write(OOAP_DRUN, 4);
    CHECK(c.host_command(OOAP_JOB, 2, job(OOAP_OP_VCOPY, OOAP_FMT_INT32, 16, w4, 0, {5}, {}, {6})));
    for (int i = 0; i < 64 && c.next_event() != Device::NO_EVENT; ++i)
        c.advance_to(c.next_event());
    seen.take(c);
    CHECK(dstat(c) & OOAP_DS_BUSY); // the step waits for the load
    CHECK(c.handle_read(5, 0, 64) == std::vector<uint8_t>(64, 0));
    c.write(dp::CTRL, dp::CTRL_DRQ);
    for (size_t i = 0; i < f.size(); ++i)
        c.dack_write(f[i], i + 1 == f.size());
    std::optional<DpCard::Event> x, r;
    CHECK(run_until(c, seen, [&] {
        x = x ? x : seen.next(dp::EV_XFERDONE, 1);
        r = r ? r : seen.next(dp::EV_REPLY, 2);
        return x && r && !(dstat(c) & OOAP_DS_BUSY);
    }));
    CHECK(x && x->status == 0);
    CHECK(r && r->status == 0);
    CHECK_EQ(dstat(c) & ~OOAP_DS_IRQ, OOAP_DS_DONE);
    CHECK(c.handle_read(5, 0, 64) == v);
    CHECK(c.handle_read(6, 0, 64) == v); // the direct job went before the ring JOB that waited behind the load
}

TEST(lane_op_beside_ring_job)
{
    // The failure it guards: a lane instruction on the vector registers changing a running ring job's results (they
    // share the lane unit). A card that issues instructions while BSEARCH runs, and one that doesn't: the job's REPLY
    // and its D the same, and the instructions done before the job ends.
    std::vector<uint8_t> d_quiet, d_busy;
    DpCard::Event r_quiet{}, r_busy{};
    for (const bool busy : {false, true})
    {
        Card c;
        Seen seen;
        load_example(c, seen);
        bsearch_handles(c, seen);
        std::vector<uint8_t> v(64);
        for (unsigned i = 0; i < 64; ++i)
            v[i] = static_cast<uint8_t>(i ^ 0x5A);
        din(c, 0, 0, v);
        din(c, 1, 0, v);
        CHECK(c.host_command(OOAP_JOB, 1, bsearch(8, {1}, {2}, {3})));
        REQUIRE(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
        if (busy)
        {
            c.write(OOAP_VL, 64);
            for (unsigned k = 0; k < 4; ++k)
            {
                issue(c, dop(OOAP_OP_VADD, OOAP_DM_W8 | OOAP_DM_SAT | OOAP_DM_UNSIGNED, k + 2, 0, 1));
                CHECK(run_until(c, seen, [&] { return !(dstat(c) & OOAP_DS_BUSY); }));
                CHECK(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
            }
            std::vector<uint8_t> want(64);
            for (unsigned i = 0; i < 64; ++i)
                want[i] = static_cast<uint8_t>(std::min(255, 2 * v[i]));
            CHECK(vreg(c, 3) == want);
        }
        std::optional<DpCard::Event> r;
        CHECK(run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY, 1)).has_value(); }));
        (busy ? r_busy : r_quiet) = r ? *r : DpCard::Event{};
        (busy ? d_busy : d_quiet) = c.handle_read(3, 0, 64);
    }
    CHECK(d_quiet == found_bytes());
    CHECK(d_busy == d_quiet);
    CHECK_EQ(r_busy.status, r_quiet.status);
    CHECK(r_busy.data == r_quiet.data);
}

namespace
{
    /// The state each row of the reset table names: V5 written, program 3 defined, the pointers, VL, DCTL and a seek
    /// set; then program 7 (64 steps) issued, so a run is under way.
    void reset_state(Card &c, Seen &seen)
    {
        alloc(c, seen, 1, 64);
        din(c, 5, 0, std::vector<uint8_t>(64, 0x5A));
        CHECK_EQ(call(c, seen, OOAP_PROG_DEF, prog(3, 0, OOAP_PD_NOOUT, 0, {dop(OOAP_OP_VCOPY, OOAP_DM_W8, 6, 5, 0)}))
                     .status,
                 0);
        CHECK_EQ(call(c, seen, OOAP_PROG_DEF,
                      prog(7, 2, 4, 0,
                           std::vector<std::vector<uint8_t>>(40, dop(OOAP_OP_VADD, OOAP_DM_W8, 8, 8, 9))))
                     .status,
                 0);
        pointer(c, OOAP_DWPTR, 7, 2);
        pointer(c, OOAP_DRPTR, 9, 4);
        c.write(OOAP_VL, 8);
        c.write(OOAP_DCTL, OOAP_DC_IEN);
        for (unsigned i = 0; i < 5; ++i)
            c.write(OOAP_DSEEK + i, static_cast<uint8_t>(i == 0 ? 1 : 0));
        c.write(OOAP_DRUN, 7);
        CHECK(dstat(c) & OOAP_DS_BUSY);
    }
    bool pointers_reset(const Card &c)
    {
        bool seek_off = true;
        for (unsigned i = 0; i < 5; ++i)
            seek_off = seek_off && c.peek(OOAP_DSEEK + i) == 0;
        return c.peek(OOAP_DWPTR) == 0 && c.peek(OOAP_DWPTR + 1) == 0 && c.peek(OOAP_DRPTR) == 0 &&
               c.peek(OOAP_DRPTR + 1) == 0 && c.peek(OOAP_VL) == OOAP_VL_INIT && c.peek(OOAP_DCTL) == 0 && seek_off;
    }
    /// Program 3 defined: DRUN of it runs (and V6 becomes V5).
    bool defined(Card &c, Seen &seen)
    {
        c.write(OOAP_DRUN, 3);
        finish(c, seen);
        return c.peek(OOAP_DERR) == 0;
    }
} // namespace

TEST(direct_reset_table)
{
    // The failure it guards: a reset leaving a run, a register, a program or the pointers other than host.md's
    // reset table says: six events, four kinds of state.
    const std::vector<uint8_t> v5(64, 0x5A), zero(64, 0);
    {
        // CONTROL's RESET (the scalar unit's): the run goes on; everything kept
        Card c;
        Seen seen;
        reset_state(c, seen);
        c.write(OOAP_CONTROL, OOAP_CT_RESET | OOAP_CT_RUN);
        CHECK(dstat(c) & OOAP_DS_BUSY);
        CHECK_EQ(c.peek(OOAP_DWPTR), 7);
        CHECK_EQ(c.peek(OOAP_VL), 8);
        CHECK_EQ(c.peek(OOAP_DCTL), OOAP_DC_IEN);
        CHECK_EQ(c.peek(OOAP_DSEEK), 1);
        finish(c, seen);
        CHECK_EQ(c.peek(OOAP_DERR), 0);
        CHECK(vreg(c, 5) == v5);
        CHECK(defined(c, seen));
    }
    {
        // STOP: the run stops (E_ABORTED); the registers and programs kept; the pointers reset
        Card c;
        Seen seen;
        reset_state(c, seen);
        CHECK_EQ(call(c, seen, dp::STOP, {}).status, 0);
        CHECK_EQ(dstat(c) & (OOAP_DS_BUSY | OOAP_DS_ERR), OOAP_DS_ERR);
        CHECK_EQ(c.peek(OOAP_DERR), dp::E_ABORTED);
        CHECK(pointers_reset(c));
        CHECK(vreg(c, 5) == v5);
        CHECK(defined(c, seen));
    }
    {
        // DP_CTRL's RESET: stops at once; the registers kept, as vector memory is, and the programs, as handles are
        Card c;
        Seen seen;
        reset_state(c, seen);
        c.write(dp::CTRL, dp::CTRL_RESET);
        CHECK_EQ(dstat(c) & (OOAP_DS_BUSY | OOAP_DS_ERR), OOAP_DS_ERR);
        CHECK_EQ(c.peek(OOAP_DERR), dp::E_ABORTED);
        CHECK(pointers_reset(c));
        REQUIRE(up(c));
        CHECK(vreg(c, 5) == v5);
        CHECK(defined(c, seen));
    }
    {
        // FREEALL: stops as STOP does; the programs freed, then the handles (no E_BUSY); the registers 0
        Card c;
        Seen seen;
        reset_state(c, seen);
        CHECK_EQ(call(c, seen, dp::FREEALL, {}).status, 0);
        CHECK_EQ(dstat(c) & OOAP_DS_BUSY, 0);
        CHECK_EQ(c.peek(OOAP_DERR), dp::E_ABORTED);
        CHECK(pointers_reset(c));
        CHECK(vreg(c, 5) == zero);
        CHECK(c.handle(1) == nullptr);
        clear(c, seen);
        CHECK(!defined(c, seen));
        CHECK_EQ(c.peek(OOAP_DERR), OOAP_E_BADJOB);
    }
    {
        // FWRESTART: the run gone, the registers 0, the programs freed, the pointers reset and DSTAT 0
        Card c;
        Seen seen;
        reset_state(c, seen);
        c.write(dp::CTRL, dp::CTRL_FWRESTART);
        CHECK_EQ(dstat(c), 0);
        CHECK(pointers_reset(c));
        REQUIRE(up(c));
        CHECK_EQ(dstat(c), 0);
        CHECK(vreg(c, 5) == zero);
        CHECK(!defined(c, seen));
    }
    {
        // AP_CLOSE, PROG_FREE of all with CLEAR: it waits for the run; then the registers 0, all freed, the pointers
        // reset, and DSTAT, DERR and DELEM 0
        Card c;
        Seen seen;
        reset_state(c, seen);
        CHECK_EQ(call(c, seen, OOAP_PROG_FREE, {0, OOAP_PF_CLEAR}).status, 0);
        CHECK_EQ(dstat(c), 0);
        CHECK_EQ(c.peek(OOAP_DERR), 0);
        CHECK_EQ(delem(c), 0);
        CHECK(pointers_reset(c));
        CHECK(vreg(c, 5) == zero);
        CHECK(!defined(c, seen));
    }
}

TEST(free_all_during_overlay_step)
{
    // The failure it guards: FREEALL freeing the registers, the programs and the handles while a program's microcode
    // step still runs and writes to them (R161-2). FREEALL's REPLY comes once the step has stopped, and then the
    // registers are 0, as the reset table says, the step's results included.
    Card c;
    Seen seen;
    load_example(c, seen);
    bsearch_handles(c, seen);
    din(c, 2, 0, slots32(KEYS));
    const uint16_t V = OOAP_VREG_HANDLE;
    const unsigned per = OOAP_VREG_SIZE / OOAP_SLOT;
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF, prog(5, 0, 3, 0, {bsearch(8, {V, 2 * per}, {2}, {V, 3 * per})})).status, 0);
    c.write(OOAP_DRUN, 5);
    CHECK(run_until(c, seen, [&] { return (c.peek(OOAP_STATUS) & OOAP_ST_JOBS) != 0; }));
    CHECK(c.host_command(dp::FREEALL, 9, {}));
    std::optional<DpCard::Event> r;
    bool early = false;
    CHECK(run_until(c, seen, [&] {
        r = r ? r : seen.next(dp::EV_REPLY, 9);
        early = early || (r && (dstat(c) & OOAP_DS_BUSY));
        return r.has_value();
    }));
    CHECK(!early); // not while the step ran
    CHECK(r && r->status == 0);
    CHECK_EQ(dstat(c) & OOAP_DS_BUSY, 0);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_ABORTED);
    for (unsigned v = 0; v < 16; ++v)
        CHECK(vreg(c, v) == std::vector<uint8_t>(64, 0));
    CHECK(c.handle(1) == nullptr && c.handle(2) == nullptr && c.handle(3) == nullptr);
    clear(c, seen);
    c.write(OOAP_DRUN, 5);
    CHECK_EQ(c.peek(OOAP_DERR), OOAP_E_BADJOB); // the program freed
}

TEST(direct_errors)
{
    // The failure it guards: a write while BUSY, DIN past a register's end, or a bad DSEEK changing anything, or not
    // setting ERR and DERR as host.md's "What goes wrong" says; the first error since the issue kept.
    Card c;
    Seen seen;
    alloc(c, seen, 1, 32);
    const std::vector<uint8_t> m(32, 0x11);
    CHECK(c.handle_write(1, 0, m));
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF,
                  prog(7, 2, 4, 0,
                       std::vector<std::vector<uint8_t>>(40, dop(OOAP_OP_VADD, OOAP_DM_W8, 8, 8, 9))))
                 .status,
             0);

    // a write while BUSY: ignored, ERR and E_BUSY at once (with IRQ), the run goes on; its end doesn't replace it
    c.write(OOAP_DRUN, 7);
    pointer(c, OOAP_DWPTR, 5, 5);
    CHECK_EQ(dstat(c) & (OOAP_DS_BUSY | OOAP_DS_ERR | OOAP_DS_IRQ), OOAP_DS_BUSY | OOAP_DS_ERR | OOAP_DS_IRQ);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_BUSY);
    CHECK_EQ(c.peek(OOAP_DWPTR), 0);
    c.write(OOAP_DCTL, OOAP_DC_IACK); // DCTL isn't refused
    CHECK_EQ(dstat(c) & OOAP_DS_IRQ, 0);
    finish(c, seen);
    CHECK_EQ(dstat(c) & (OOAP_DS_DONE | OOAP_DS_ERR), OOAP_DS_DONE | OOAP_DS_ERR);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_BUSY);
    CHECK_EQ(c.peek(OOAP_DWPTR + 1), 2); // the program's end, not the refused write

    // DIN past a register's last byte: dropped, E_RANGE; DWPTR stays at 63
    clear(c, seen);
    din(c, 1, 60, {1, 2, 3, 4});
    CHECK_EQ(c.peek(OOAP_DWPTR), 63);
    CHECK_EQ(c.peek(OOAP_DERR), 0);
    c.write(OOAP_DIN, 0xEE);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_RANGE);
    CHECK(dstat(c) & OOAP_DS_ERR);
    CHECK_EQ(c.peek(OOAP_DWPTR), 63);
    const auto v1 = vreg(c, 1);
    CHECK(std::vector<uint8_t>(v1.begin() + 60, v1.end()) == (std::vector<uint8_t>{1, 2, 3, 4}));

    // a DSEEK naming no handle: E_HANDLE, and DIN's writes dropped (neither memory nor a register written)
    clear(c, seen);
    const auto regs_before = vreg(c, 0);
    pointer(c, OOAP_DWPTR, 0, 0);
    for (unsigned i = 0; i < 5; ++i)
        c.write(OOAP_DSEEK + i, static_cast<uint8_t>(i == 0 ? 9 : 0));
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_HANDLE);
    c.write(OOAP_DIN, 0x77);
    c.write(OOAP_DIN + 1, 0x78);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_HANDLE); // the first error kept
    CHECK(vreg(c, 0) == regs_before);
    CHECK(c.handle_read(1, 0, 32) == m);

    // a DSEEK past its handle's end: E_RANGE, and DIN's writes dropped
    clear(c, seen);
    for (unsigned i = 0; i < 5; ++i)
        c.write(OOAP_DSEEK + i, static_cast<uint8_t>(i == 0 ? 1 : i == 2 ? 64 : 0));
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_RANGE);
    c.write(OOAP_DIN, 0x77);
    CHECK(vreg(c, 0) == regs_before);
    CHECK(c.handle_read(1, 0, 32) == m);

    // a pointer outside its register, VL outside 1-64: E_PARAM, unchanged
    clear(c, seen);
    pointer(c, OOAP_DWPTR, 3, 4);
    c.write(OOAP_DWPTR, 64);
    c.write(OOAP_DWPTR + 1, 16);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_PARAM);
    CHECK_EQ(c.peek(OOAP_DWPTR), 3);
    CHECK_EQ(c.peek(OOAP_DWPTR + 1), 4);
    c.write(OOAP_VL, 0);
    c.write(OOAP_VL, 65);
    CHECK_EQ(c.peek(OOAP_VL), OOAP_VL_INIT);

    // DRUN of no program, a DOP with bad bits: E_BADJOB, nothing run
    clear(c, seen);
    const auto v2 = vreg(c, 2);
    c.write(OOAP_DRUN, 9);
    CHECK_EQ(c.peek(OOAP_DERR), OOAP_E_BADJOB);
    CHECK_EQ(dstat(c) & OOAP_DS_BUSY, 0);
    clear(c, seen);
    issue(c, dop(OOAP_OP_VADD, 0x03, 2, 0, 1)); // lane width 3
    CHECK_EQ(c.peek(OOAP_DERR), OOAP_E_BADJOB);
    issue(c, dop(OOAP_OP_VADD, OOAP_DM_W16 | OOAP_DM_FIXED, 2, 0, 1)); // FIXED on 16-bit lanes
    CHECK_EQ(dstat(c) & OOAP_DS_BUSY, 0);
    CHECK(vreg(c, 2) == v2);
}

TEST(vgather_bounds_after_realloc)
{
    // The failure it guards: a vector lookup reading outside its block after the block is freed and allocated again
    // smaller than the seek's offset (R161-3): the table's size taken from the old block, or sums that wrap.
    Card c;
    Seen seen;
    alloc(c, seen, 1, 128);
    alloc(c, seen, 2, 64);
    CHECK(c.handle_write(2, 0, std::vector<uint8_t>(64, 0xAB)));
    const auto seek = [&c](uint16_t h, uint32_t at) {
        const auto b = le(h, 2), o = le(at, 3);
        c.write(OOAP_DSEEK + 0, b[0]);
        c.write(OOAP_DSEEK + 1, b[1]);
        for (unsigned i = 0; i < 3; ++i)
            c.write(OOAP_DSEEK + 2 + i, o[i]);
    };
    std::vector<uint8_t> idx(64, 0);
    const uint32_t lanes[4] = {0, 7, 4096, 0x7FFFFFF0};
    for (unsigned i = 0; i < 4; ++i)
        put(idx, 4 * i, lanes[i], 4);
    din(c, 1, 0, idx);
    const auto before = vreg(c, 4);

    seek(1, 100);
    CHECK_EQ(c.peek(OOAP_DERR), 0);
    CHECK_EQ(call(c, seen, dp::MEM_FREE, le(1, 2)).status, 0);
    alloc(c, seen, 1, 8);
    c.write(OOAP_VL, 4);
    issue(c, dop(OOAP_OP_VGATHER, OOAP_DM_W32 | OOAP_DM_UNSIGNED, 4, 1, 0));
    finish(c, seen);
    CHECK_EQ(c.peek(OOAP_DERR), dp::E_RANGE); // the seek is no longer inside its handle
    CHECK(vreg(c, 4) == before);              // nothing read

    // a seek inside the smaller handle: its two words, and an index past them reads 0 with OPERR
    CHECK(c.handle_write(1, 0, {1, 0, 0, 0, 2, 0, 0, 0}));
    clear(c, seen);
    put(idx, 0, 0, 4);
    put(idx, 4, 1, 4);
    put(idx, 8, 2, 4);
    put(idx, 12, 0xFFFFFFFF, 4);
    din(c, 1, 0, idx); // before the seek: after it, DIN writes go to the seek's handle
    seek(1, 0);
    issue(c, dop(OOAP_OP_VGATHER, OOAP_DM_W32 | OOAP_DM_UNSIGNED, 4, 1, 0));
    finish(c, seen);
    const auto got = vreg(c, 4);
    CHECK(std::vector<uint8_t>(got.begin(), got.begin() + 16) ==
          (std::vector<uint8_t>{1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
    CHECK_EQ(c.peek(OOAP_DERR), OOAP_E_OPERR);
    CHECK_EQ(delem(c), 2);
}

TEST(prog_handle_free_refused)
{
    // The failure it guards: MEM_FREE of a handle a defined program names succeeding, so the program's step runs on
    // memory that has gone. The reserved handle is the step's alone: a ring JOB and MEM_ALLOC refuse it.
    Card c;
    Seen seen;
    alloc(c, seen, 1, 64);
    const uint16_t V = OOAP_VREG_HANDLE;
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF,
                  prog(2, 0, OOAP_PD_NOOUT, 0, {job(OOAP_OP_VCOPY, OOAP_FMT_INT32, 8, 0, 0, {1}, {}, {V, 8})}))
                 .status,
             0);
    CHECK_EQ(call(c, seen, dp::MEM_FREE, le(1, 2)).status, dp::E_BUSY);
    CHECK(c.handle(1) != nullptr);
    c.write(OOAP_DRUN, 2);
    finish(c, seen);
    CHECK_EQ(c.peek(OOAP_DERR), 0);
    CHECK_EQ(call(c, seen, OOAP_PROG_FREE, {2, 0}).status, 0);
    CHECK_EQ(call(c, seen, dp::MEM_FREE, le(1, 2)).status, 0);
    CHECK(c.handle(1) == nullptr);

    CHECK_EQ(call(c, seen, dp::MEM_ALLOC, {0xFF, 0xFF, 64, 0, 0, 0, 0, 0}).status, dp::E_HANDLE);
    alloc(c, seen, 1, 64);
    CHECK_EQ(call(c, seen, OOAP_JOB, job(OOAP_OP_VCOPY, OOAP_FMT_INT32, 8, 0, 0, {V}, {}, {1})).status, dp::E_HANDLE);
}

TEST(precmd_starts_on_last_byte)
{
    // The failure it guards: PRECMD starting on another byte than OPBUF's last, or on a 16-bit store's first (its
    // low byte, $0E, is written first), so the command runs on half its operand. FixedMul 2.0 x 3.0 is 6.0.
    Card c;
    CHECK_EQ(c.peek(OOAP_PRECMD), 0);
    c.write(OOAP_OPBUF + 7, 0x7F); // PRECMD 0: no start
    CHECK_EQ(c.peek(OOAP_STATUS) & OOAP_ST_BUSY, 0);
    c.write(OOAP_PRECMD, FXMUL_CMD);
    CHECK_EQ(c.peek(OOAP_PRECMD), FXMUL_CMD);
    const std::vector<uint8_t> b = {0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00};
    for (unsigned i = 0; i < 7; ++i)
    {
        c.write(OOAP_OPBUF + i, b[i]);
        CHECK_EQ(c.peek(OOAP_STATUS) & OOAP_ST_BUSY, 0);
    }
    c.write(OOAP_OPBUF + 7, b[7]); // the 16-bit store's second byte
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_BUSY);
    c.advance_to(c.next_event());
    CHECK_EQ(c.peek(OOAP_STATUS) & (OOAP_ST_BUSY | OOAP_ST_DONE), OOAP_ST_DONE);
    const uint32_t got = static_cast<uint32_t>(c.peek(OOAP_OPBUF) | c.peek(OOAP_OPBUF + 1) << 8 |
                                               c.peek(OOAP_OPBUF + 2) << 16 | c.peek(OOAP_OPBUF + 3) << 24);
    CHECK_EQ(got, 0x00060000u);
    c.write(OOAP_CONTROL, OOAP_CT_RESET | OOAP_CT_RUN);
    CHECK_EQ(c.peek(OOAP_PRECMD), 0); // 0 after any reset
}

TEST(engine_direct_overlay_op)
{
    // The failure it guards: an overlay's operation run from a program reading another vector register than it
    // names, or answering otherwise than the same operation from the ring (the reserved handle is new). BSEARCH's
    // keys in V2 and its D in V3, against the ring's run on handles.
    Card c;
    Seen seen;
    load_example(c, seen);
    bsearch_handles(c, seen);
    CHECK_EQ(call(c, seen, OOAP_JOB, bsearch(8, {1}, {2}, {3})).status, 0);
    const auto ring = c.handle_read(3, 0, 64);
    CHECK(ring == found_bytes());

    din(c, 1, 0, std::vector<uint8_t>(64, 0xEE)); // the registers around the ones named
    din(c, 2, 0, slots32(KEYS));
    din(c, 4, 0, std::vector<uint8_t>(64, 0xEE));
    const uint16_t V = OOAP_VREG_HANDLE;
    const unsigned per = OOAP_VREG_SIZE / OOAP_SLOT; // a register's slots
    CHECK_EQ(call(c, seen, OOAP_PROG_DEF, prog(5, 0, 3, 0, {bsearch(8, {V, 2 * per}, {2}, {V, 3 * per})})).status, 0);
    c.write(OOAP_DRUN, 5);
    finish(c, seen);
    CHECK_EQ(c.peek(OOAP_DERR), 0);
    CHECK(vreg(c, 3) == ring);
    CHECK(vreg(c, 2) == slots32(KEYS));
    CHECK(vreg(c, 1) == std::vector<uint8_t>(64, 0xEE));
    CHECK(vreg(c, 4) == std::vector<uint8_t>(64, 0xEE));
}

int main() { return ooe::test::run_all(); }
