/**
 * @file test_ooap_overlays.cpp
 * @brief The OO-AP's microcode overlays (ooap.h): UCLOAD, OVINFO and an overlay's operations on the engine.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooe-6502 issue 139 (APE4b; ooap issue 29's design, D3-D5 and D9), held to ooap's vendored host contract
 * (ooap/0.7/ooap.h). The overlays are the trace runs' (test/host/ooap_traces, made by tools/ooap_traces.py with
 * ooap's uasm.py): example.mc (BSEARCH at $80, IADD at $81), deep.mc ($80 a copy through fldv and fstv) and
 * scratch.mc ($80 a copy that wrongly keeps each element in R9 across its jnext), mid.mc (a copy with words between
 * its read and its store) and acc.mc ($80 a sum kept in R2 across its jnext). Every transfer goes a byte at a
 * time through the card's DMA side, with CTRL's DRQ. Time is the card's own: each case runs it on to the card's next
 * events, never by a clock of its own; the one case about when a REPLY comes compares the card with a second engine
 * running the same job, a count of microcycles that is content, not a figure.
 */

#include "ooap_vectors.h"

#define OOAP 0 // the registers' names as offsets in the card's block
#include "../../ooap/0.7/ooap.h"

#include <array>
#include <cstddef>
#include <functional>
#include <optional>

using namespace ooapvec;
namespace eng = ooe::emu::ooap;

namespace
{
    constexpr uint8_t TAG = 0x33;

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
    uint16_t u16(const std::vector<uint8_t> &d, size_t at) { return static_cast<uint16_t>(d[at] | d[at + 1] << 8); }
    uint32_t u32(const std::vector<uint8_t> &d, size_t at) { return u16(d, at) | uint32_t{u16(d, at + 2)} << 16; }
    void put16(std::vector<uint8_t> &d, size_t at, unsigned v)
    {
        d[at] = static_cast<uint8_t>(v);
        d[at + 1] = static_cast<uint8_t>(v >> 8);
    }
    /// A file's CRC-32 made right again after a change, so the check after it is the one met.
    void recrc(std::vector<uint8_t> &f)
    {
        const uint32_t c = eng::crc32(f.data(), f.size() - 4);
        for (unsigned i = 0; i < 4; ++i)
            f[f.size() - 4 + i] = static_cast<uint8_t>(c >> (8 * i));
    }

    /// The events the card has posted so far, gathered as the case runs.
    struct Seen
    {
        std::vector<DpCard::Event> all;
        void take(Card &c)
        {
            for (auto &e : c.host_events())
                all.push_back(e);
        }
        /// The first event of `kind` with tag `tag` not yet used, or none; it is used. A copy: the list grows.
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
        size_t used = 0;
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

    /// A command's REPLY: its status and results, after the card's time has run on to it.
    DpCard::Event call(Card &c, Seen &seen, uint8_t op, const std::vector<uint8_t> &args, uint8_t tag = TAG)
    {
        CHECK(c.host_command(op, tag, args));
        std::optional<DpCard::Event> r;
        run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY, tag)).has_value(); });
        CHECK(r.has_value());
        return r ? *r : DpCard::Event{0, 0, 0xFF, 0, {}};
    }

    std::vector<uint8_t> ucload_args(uint32_t length, uint8_t flags = 0, uint8_t bank = 1)
    {
        std::vector<uint8_t> a = {bank, flags, 0, 0};
        const auto l = le(length, 4);
        a.insert(a.end(), l.begin(), l.end());
        return a;
    }

    /// UCLOAD of `file`: its REPLY's status, and with the transfer open, `n` of its bytes by DMA (all by default).
    uint8_t ucload_open(Card &c, Seen &seen, const std::vector<uint8_t> &file, size_t n = SIZE_MAX)
    {
        const uint8_t st = call(c, seen, OOAP_UCLOAD, ucload_args(static_cast<uint32_t>(file.size()))).status;
        c.write(dp::CTRL, dp::CTRL_DRQ);
        for (size_t i = 0; i < std::min(n, file.size()); ++i)
            c.dack_write(file[i], i + 1 == file.size());
        return st;
    }

    /// A whole UCLOAD: its XFERDONE (status, the bytes moved, the reason at +4).
    DpCard::Event ucload(Card &c, Seen &seen, const std::vector<uint8_t> &file)
    {
        CHECK_EQ(ucload_open(c, seen, file), 0);
        std::optional<DpCard::Event> x;
        run_until(c, seen, [&] { return (x = seen.next(dp::EV_XFERDONE)).has_value(); });
        CHECK(x.has_value());
        return x ? *x : DpCard::Event{0, 0, 0xFF, 0, {}};
    }

    void alloc(Card &c, Seen &seen, uint16_t h, uint32_t slots)
    {
        CHECK_EQ(call(c, seen, dp::MEM_ALLOC, [&] {
                     auto a = le(h, 2);
                     const auto s = le(slots * OOAP_SLOT, 4);
                     a.insert(a.end(), s.begin(), s.end());
                     a.push_back(0);
                     a.push_back(0);
                     return a;
                 }())
                     .status,
                 0);
    }

    /// INT32 elements, one a slot (JOB's FMT 4).
    std::vector<uint8_t> i32(const std::vector<int32_t> &xs)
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
    std::vector<int32_t> from_i32(const std::vector<uint8_t> &b)
    {
        std::vector<int32_t> out;
        for (size_t i = 0; i + 8 <= b.size(); i += 8)
            out.push_back(static_cast<int32_t>(u32(b, i)));
        return out;
    }

    /// JOB's 44 bytes: the op, COUNT, A, B and D (handle, first element 0, stride), FMT 4 (INT32), slot widths.
    std::vector<uint8_t> job(uint8_t op, uint16_t count, uint16_t a, uint16_t b, uint16_t d, int8_t strb = 1)
    {
        std::vector<uint8_t> j(OOAP_J_LEN, 0);
        j[OOAP_J_OP] = op;
        j[OOAP_J_FMT] = OOAP_FMT_INT32;
        put16(j, OOAP_J_COUNT, count);
        const int8_t strides[3] = {1, strb, 1};
        const uint16_t handles[3] = {a, b, d};
        const unsigned at[3] = {OOAP_J_A, OOAP_J_B, OOAP_J_D};
        for (unsigned k = 0; k < 3; ++k)
        {
            put16(j, at[k] + OOAP_JO_HANDLE, handles[k]);
            put16(j, at[k] + OOAP_JO_STRIDE, static_cast<uint16_t>(static_cast<int16_t>(strides[k])));
        }
        return j;
    }

    bool loaded(const Card &c) { return c.peek(OOAP_OVSTAT) & OOAP_OV_LOADED; }
    std::string ovname(const Card &c)
    {
        std::string s;
        for (unsigned i = 0; i < 8; ++i)
            s += static_cast<char>(c.peek(OOAP_OVNAME + i));
        return s;
    }
    uint32_t ovcrc(const Card &c)
    {
        uint32_t v = 0;
        for (unsigned i = 0; i < 4; ++i)
            v |= uint32_t{c.peek(OOAP_OVCRC + i)} << (8 * i);
        return v;
    }
    /// OVINFO reads none: all 0 and the name spaces.
    bool none(const Card &c)
    {
        for (unsigned i = 0; i < 8; ++i)
            if (c.peek(OOAP_OVSTAT + i))
                return false;
        return ovname(c) == "        ";
    }
    /// Bank 1 empty: its words 0 and the overlay's entries the trap.
    bool bank1_empty(const Card &c)
    {
        for (unsigned a = 0; a < eng::BANK_WORDS; ++a)
            if (!(c.engine().word(static_cast<uint16_t>(eng::BANK_WORDS + a)) == eng::Microword{}))
                return false;
        for (unsigned i = 0x180; i < 0x1C0; ++i)
            if (c.engine().entry(i) != eng::NO_ROUTINE || c.engine().named(i))
                return false;
        return true;
    }

    eng::McFile parsed(const std::vector<uint8_t> &f, int bank)
    {
        eng::McFile m;
        CHECK(eng::McFile::parse(f, bank, m));
        return m;
    }

    /// The handles' contents a copy test reads and writes: A (1) the values, D (2) zeros.
    void copy_operands(Card &c, Seen &seen, const std::vector<int32_t> &xs)
    {
        alloc(c, seen, 1, static_cast<uint32_t>(xs.size()));
        alloc(c, seen, 2, static_cast<uint32_t>(xs.size()));
        CHECK(c.handle_write(1, 0, i32(xs)));
    }
} // namespace

TEST(ucload_by_dma_gives_the_state_a_file_gives)
{
    // The failure it guards: the transfer path and the loader disagreeing (ooap's spec, section 9's rule).
    Card c;
    const auto ap = read_file(std::string(EMU_OOAP_DIR) + "/ap.mc");
    CHECK(Ooap::firmware_image() == ap); // the card's bank 0 is the vendored image
    eng::Engine file;
    CHECK(file.boot(parsed(ap, 0)));
    Seen seen;
    for (const char *name : {"example.mc", "deep.mc"}) // a load, then another over it
    {
        const auto f = overlay_file(name);
        const DpCard::Event x = ucload(c, seen, f);
        CHECK_EQ(x.status, 0);
        CHECK_EQ(x.data.size(), 5u);
        if (x.data.size() == 5)
        {
            CHECK_EQ(u32(x.data, 0), f.size());
            CHECK_EQ(x.data[OOAP_UX_REASON], 0);
        }
        const eng::McFile m = parsed(f, 1);
        CHECK(file.load_overlay(m));
        bool words = true, entries = true;
        for (unsigned a = 0; a < eng::CSTORE_WORDS; ++a)
            words = words && c.engine().word(static_cast<uint16_t>(a)) == file.word(static_cast<uint16_t>(a));
        for (unsigned i = 0; i < eng::MAP_ENTRIES; ++i)
            entries = entries && c.engine().entry(i) == file.entry(i) && c.engine().named(i) == file.named(i);
        CHECK(words);
        CHECK(entries);
        CHECK(loaded(c));
        CHECK_EQ(unsigned{c.peek(OOAP_OVREV)}, m.revision);
        CHECK_EQ(static_cast<unsigned>(c.peek(OOAP_OVCALLS) | c.peek(OOAP_OVCALLS + 1) << 8), m.calls);
        CHECK_EQ(ovcrc(c), m.crc);
        CHECK_EQ(ovname(c), m.name);
    }
}

TEST(ucload_refuses_as_ooap_does)
{
    // The failure it guards: the emulator taking a file the card refuses, or the reverse (ooap issue 29, D3's
    // table, in its order: XFERDONE's status and the reason at +4; every refusal leaves bank 1 empty).
    const auto good = overlay_file("example.mc");
    const auto deep = overlay_file("deep.mc");
    const unsigned h = good[9], n = u16(good, 10);
    const size_t entries = 4 * h + 9 * n; // the first mapping entry
    struct Case
    {
        const char *what;
        std::function<void(std::vector<uint8_t> &)> change;
        uint8_t status, reason;
        bool crc = true; ///< the CRC made right after the change
    };
    const unsigned calls = Card().engine().calls();
    const std::vector<Case> cases = {
        {"the magic", [](auto &f) { f[0] = 'X'; }, dp::E_DATA, OOAP_UR_MAGIC},
        {"the version", [](auto &f) { f[6] = 1; }, dp::E_DATA, OOAP_UR_VERSION},
        {"the bank", [](auto &f) { f[7] = 0; }, dp::E_DATA, OOAP_UR_BANK},
        {"h under 12", [](auto &f) { f[9] = 11; }, dp::E_DATA, OOAP_UR_LENGTHS},
        {"n 0", [](auto &f) { put16(f, 10, 0); }, dp::E_DATA, OOAP_UR_LENGTHS},
        {"m 0", [](auto &f) { put16(f, 12, 0); }, dp::E_DATA, OOAP_UR_LENGTHS},
        {"c not 0", [](auto &f) { put16(f, 14, 5); }, dp::E_DATA, OOAP_UR_LENGTHS},
        {"a byte more than h, n, m and c give", [](auto &f) { f.insert(f.end() - 4, 0); }, dp::E_DATA,
         OOAP_UR_LENGTHS},
        {"the CRC", [](auto &f) { f[60] ^= 0x01; }, dp::E_DATA, OOAP_UR_CRC, false},
        {"an entry below $180", [&](auto &f) { put16(f, entries, 0x17F); }, dp::E_DATA, OOAP_UR_ENTRIES},
        {"an entry past $1BF", [&](auto &f) { put16(f, entries + 8, 0x1C0); }, dp::E_DATA, OOAP_UR_ENTRIES},
        {"an entry repeated", [&](auto &f) { put16(f, entries + 8, u16(f, entries)); }, dp::E_DATA,
         OOAP_UR_ENTRIES},
        {"a microaddress outside bank 1", [&](auto &f) { put16(f, entries + 2, 0x0005); }, dp::E_DATA,
         OOAP_UR_ENTRIES},
        {"a microaddress at word n", [&](auto &f) { put16(f, entries + 2, 0x1000 + n); }, dp::E_DATA,
         OOAP_UR_ENTRIES},
        {"a needs bit this firmware doesn't know", [](auto &f) { f[28] |= 0x02; }, OOAP_E_UCNEED, OOAP_UR_NEEDS},
        {"k past bank 0's call table", [&](auto &f) { put16(f, 24, calls + 1); }, OOAP_E_UCNEED, OOAP_UR_CALLS},
        {"a reserved field set: ignored", [](auto &f) { put16(f, 26, 0xBEEF); }, 0, 0},
    };
    CHECK(good.size() >= 64 && u16(good, 12) >= 2); // the cases change two of its entries

    for (const Case &k : cases)
    {
        Card c;
        Seen seen;
        CHECK_EQ(ucload(c, seen, deep).status, 0); // an old overlay first: a refusal mustn't leave it
        auto f = good;
        k.change(f);
        if (k.crc)
            recrc(f);
        const DpCard::Event x = ucload(c, seen, f);
        const uint8_t reason = x.data.size() > OOAP_UX_REASON ? x.data[OOAP_UX_REASON] : 0xFF;
        if (x.status != k.status || reason != k.reason)
            std::printf("  %s: XFERDONE %02X reason %u, want %02X reason %u\n", k.what, x.status, reason, k.status,
                        k.reason);
        CHECK_EQ(x.status, k.status);
        CHECK_EQ(reason, k.reason);
        CHECK_EQ(loaded(c), k.status == 0);
        if (k.status)
        {
            CHECK(none(c));
            CHECK(bank1_empty(c));
            alloc(c, seen, 1, 1);
            CHECK_EQ(call(c, seen, OOAP_JOB, job(0x80, 1, 1, 0, 1)).status, OOAP_E_NOUCODE);
        }
    }

    // UCLOAD's own checks: E_PARAM, no transfer opened, nothing changed
    Card c;
    Seen seen;
    CHECK_EQ(ucload(c, seen, deep).status, 0);
    const uint32_t crc = ovcrc(c);
    const std::vector<std::vector<uint8_t>> refused = {
        ucload_args(100, 0, 0),         // +0 isn't 1
        ucload_args(100, 0, 2),         //
        ucload_args(100, 0x02),         // a reserved bit of +1
        {1, 0, 1, 0, 100, 0, 0, 0},     // +2-3 reserved
        ucload_args(OOAP_U_MIN - 1),    // under the shortest overlay
        ucload_args(OOAP_U_MAX + 1),    // over the cap
        ucload_args(1, OOAP_U_EMPTY),   // EMPTY with a length
    };
    for (const auto &args : refused)
    {
        CHECK_EQ(call(c, seen, OOAP_UCLOAD, args).status, dp::E_PARAM);
        CHECK(loaded(c));
        CHECK_EQ(ovcrc(c), crc);
    }
    CHECK_EQ(c.peek(dp::STATUS) & dp::ST_XFER, 0); // no transfer opened
    CHECK_EQ(call(c, seen, OOAP_UCLOAD, ucload_args(OOAP_U_MAX)).status, 0); // the cap itself is taken
    c.write(dp::CTRL, dp::CTRL_XABORT);
    CHECK_EQ(call(c, seen, OOAP_UCLOAD, ucload_args(0, OOAP_U_EMPTY)).status, 0); // EMPTY: bank 1 and OVINFO
    CHECK(none(c));
    CHECK(bank1_empty(c));
}

TEST(a_job_behind_ucload_sees_the_new_overlay)
{
    // The failure it guards: the ring's order broken across a load. One op number, $80, is BSEARCH in example.mc
    // and a copy in deep.mc: the JOB before the UCLOAD runs the first, the one after it the second.
    Card c;
    Seen seen;
    CHECK_EQ(ucload(c, seen, overlay_file("example.mc")).status, 0);
    const std::vector<int32_t> table = {3, -50, 7, 40}, keys = {7, -50, 5, 40};
    alloc(c, seen, 1, 4); // the keys
    alloc(c, seen, 2, 4); // the table: its length, then its values
    alloc(c, seen, 3, 4); // D
    CHECK(c.handle_write(1, 0, i32(keys)));
    CHECK(c.handle_write(2, 0, i32(table)));
    const auto deep = overlay_file("deep.mc");

    CHECK(c.host_command(OOAP_JOB, 1, job(0x80, 4, 1, 2, 3, 0))); // BSEARCH: B's stride 0
    CHECK(c.host_command(OOAP_UCLOAD, 2, ucload_args(static_cast<uint32_t>(deep.size()))));
    CHECK(c.host_command(OOAP_JOB, 3, job(0x80, 4, 1, 0, 3))); // the copy, once deep.mc is in
    std::optional<DpCard::Event> first, load;
    run_until(c, seen, [&] {
        first = first ? first : seen.next(dp::EV_REPLY, 1);
        load = load ? load : seen.next(dp::EV_REPLY, 2);
        return first && load;
    });
    CHECK(first && load);
    if (!first || !load)
        return;
    CHECK_EQ(first->status, 0);
    CHECK_EQ(load->status, 0);
    CHECK(from_i32(c.handle_read(3, 0, 32)) == (std::vector<int32_t>{1, 0, -1, 2})); // the indices BSEARCH found
    c.write(dp::CTRL, dp::CTRL_DRQ);
    for (size_t i = 0; i < deep.size(); ++i)
        c.dack_write(deep[i], i + 1 == deep.size());
    std::optional<DpCard::Event> x, second;
    run_until(c, seen, [&] {
        x = x ? x : seen.next(dp::EV_XFERDONE, 2);
        second = second ? second : seen.next(dp::EV_REPLY, 3);
        return x && second;
    });
    CHECK(x && second);
    if (x && second)
    {
        CHECK_EQ(x->status, 0);
        CHECK_EQ(second->status, 0);
    }
    CHECK(from_i32(c.handle_read(3, 0, 32)) == keys); // deep.mc's copy of A
}

TEST(a_job_behind_ucload_waits_for_its_xferdone)
{
    // The failure it guards: a JOB taken while the UCLOAD transfer is still open (ooap issue 29, RD29-1), so it runs
    // on half-loaded words. Any JOB waits: an overlay's and a built-in (SYNC).
    Card c;
    Seen seen;
    const std::vector<int32_t> xs = {11, -22, 33};
    copy_operands(c, seen, xs);
    const auto deep = overlay_file("deep.mc");
    CHECK_EQ(ucload_open(c, seen, deep, deep.size() / 2), 0);
    CHECK(c.host_command(OOAP_JOB, 1, job(OOAP_OP_SYNC, 1, 0, 0, 0)));
    CHECK(c.host_command(OOAP_JOB, 2, job(0x80, 3, 1, 0, 2)));
    run_until(c, seen, [] { return false; }); // all the time the card has, with the transfer open
    CHECK(!seen.next(dp::EV_REPLY, 1).has_value());
    CHECK(!seen.next(dp::EV_REPLY, 2).has_value());
    CHECK(from_i32(c.handle_read(2, 0, 24)) == (std::vector<int32_t>{0, 0, 0}));
    for (size_t i = deep.size() / 2; i < deep.size(); ++i)
        c.dack_write(deep[i], i + 1 == deep.size());
    std::optional<DpCard::Event> x, sync, copy;
    run_until(c, seen, [&] {
        x = x ? x : seen.next(dp::EV_XFERDONE);
        sync = sync ? sync : seen.next(dp::EV_REPLY, 1);
        copy = copy ? copy : seen.next(dp::EV_REPLY, 2);
        return x && sync && copy;
    });
    CHECK(x && sync && copy);
    if (x && sync && copy)
    {
        CHECK_EQ(x->status, 0);
        CHECK_EQ(sync->status, 0);
        CHECK_EQ(copy->status, 0);
    }
    CHECK(from_i32(c.handle_read(2, 0, 24)) == xs);
}

TEST(ucload_aborted_or_reset_mid_transfer_leaves_bank_1_empty)
{
    // The failure it guards: the old overlay, or half of the new one, left running after XABORT or a reset during
    // the load (ooap issue 29, RD29-2).
    const std::vector<std::pair<const char *, std::function<void(Card &)>>> ends = {
        {"XABORT", [](Card &c) { c.write(dp::CTRL, dp::CTRL_XABORT); }},
        {"DP_CTRL's RESET", [](Card &c) { c.write(dp::CTRL, dp::CTRL_RESET); }},
        {"/RESET", [](Card &c) { c.bus_reset(); }},
    };
    const auto example = overlay_file("example.mc"), deep = overlay_file("deep.mc");
    for (const auto &[what, end] : ends)
    {
        Card c;
        Seen seen;
        CHECK_EQ(ucload(c, seen, example).status, 0);
        CHECK_EQ(ucload_open(c, seen, deep, deep.size() / 2), 0);
        end(c);
        seen.take(c);
        if (std::string(what) == "XABORT")
        {
            const std::optional<DpCard::Event> x = seen.next(dp::EV_XFERDONE);
            CHECK(x.has_value());
            if (x)
            {
                CHECK_EQ(x->status, dp::E_ABORTED);
                CHECK(x->data.size() > OOAP_UX_REASON && x->data[OOAP_UX_REASON] == 0);
            }
        }
        const bool empty = none(c) && bank1_empty(c);
        if (!empty)
            std::printf("  %s left bank 1 or OVINFO\n", what);
        CHECK(empty);
        alloc(c, seen, 1, 1);
        CHECK_EQ(call(c, seen, OOAP_JOB, job(0x80, 1, 1, 0, 1)).status, OOAP_E_NOUCODE);
    }
}

TEST(an_overlay_jobs_reply_comes_at_its_last_microcycle)
{
    // The failure it guards: an overlay timed as an HLE job (at once), so programs tuned on the emulator are wrong
    // on the card. A second engine runs the same job on a copy of the card's memory and counts its microcycles;
    // the card's REPLY must come at that cycle's tick from the card's next clock edge, not one before.
    Card c;
    Seen seen;
    const auto example = overlay_file("example.mc");
    CHECK_EQ(ucload(c, seen, example).status, 0);
    const std::vector<int32_t> keys = {19, -3, 1000, 5}, table = {5, -3, 0, 7, 19, 1000};
    alloc(c, seen, 1, 4);
    alloc(c, seen, 2, 6);
    alloc(c, seen, 3, 4);
    CHECK(c.handle_write(1, 0, i32(keys)));
    CHECK(c.handle_write(2, 0, i32(table)));

    std::vector<uint8_t> mem(c.memory(), c.memory() + c.memory_size());
    eng::Engine twin;
    CHECK(twin.boot(parsed(Ooap::firmware_image(), 0)));
    CHECK(twin.load_overlay(parsed(example, 1)));
    twin.attach_memory(mem.data(), mem.size());
    twin.set_control(c.peek(OOAP_CONTROL));
    eng::Engine::JobStart js;
    js.op = 0x80, js.count = 4, js.fmt = OOAP_FMT_INT32;
    for (unsigned k = 0; k < 3; ++k)
    {
        const DpCard::Handle *hd = c.handle(static_cast<uint16_t>(k + 1));
        auto &u = js.units[k];
        u.index = u.start = u.lo = hd->addr / OOAP_SLOT;
        u.size = hd->size / OOAP_SLOT;
        u.stride = k == 1 ? 0 : 1;
        u.outside = false;
    }
    CHECK(twin.submit_job(js));
    twin.run([](const eng::Engine &e) { return !e.job_ends().empty(); }, 1 << 20);
    CHECK_EQ(twin.job_ends().size(), 1u);
    const uint64_t n = twin.cycle();

    const auto clock = *timebase::ClockDomain::rational({Ooap::HZ, 1});
    const timebase::Tick t0 = c.now();
    timebase::Cycles edge = clock.cycles_at(t0);
    if (clock.time_of(edge) < t0)
        ++edge;
    CHECK(c.host_command(OOAP_JOB, TAG, job(0x80, 4, 1, 2, 3, 0)));
    c.advance_to(clock.time_of(edge + n) - 1);
    seen.take(c);
    CHECK(!seen.next(dp::EV_REPLY).has_value()); // not yet: a tick before its last microcycle's
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
    c.advance_to(clock.time_of(edge + n));
    seen.take(c);
    const std::optional<DpCard::Event> r = seen.next(dp::EV_REPLY);
    CHECK(r.has_value());
    if (r && !twin.job_ends().empty())
    {
        const auto &e = twin.job_ends()[0];
        CHECK_EQ(r->status, e.status);
        CHECK_EQ(u16(r->data, 0), e.done);
        CHECK_EQ(u16(r->data, 2), e.first);
    }
    const auto d = mem.begin() + static_cast<std::ptrdiff_t>(c.handle(3)->addr);
    CHECK(c.handle_read(3, 0, 32) == std::vector<uint8_t>(d, d + 32));
    CHECK_EQ(c.peek(OOAP_STATUS) & OOAP_ST_JOBS, 0);
}

TEST(the_debugger_shows_the_loaded_overlay)
{
    // The failure it guards: the debugger naming none, or a stale one. Its view is the card's own registers
    // (ooap's spec, section 10), read by peek: OVINFO, and UPC with its bank, at a breakpoint in the overlay.
    Card c;
    Seen seen;
    CHECK(none(c));
    const auto example = overlay_file("example.mc"), deep = overlay_file("deep.mc");
    for (const auto *f : {&example, &deep})
    {
        CHECK_EQ(ucload(c, seen, *f).status, 0);
        const eng::McFile m = parsed(*f, 1);
        CHECK(loaded(c));
        CHECK_EQ(ovname(c), m.name);
        CHECK_EQ(ovcrc(c), m.crc);
        CHECK_EQ(unsigned{c.peek(OOAP_OVREV)}, m.revision);
        CHECK_EQ(static_cast<unsigned>(c.peek(OOAP_OVCALLS) | c.peek(OOAP_OVCALLS + 1) << 8), m.calls);
    }
    CHECK_EQ(ucload_open(c, seen, example, 10), 0);
    CHECK(none(c)); // none from the transfer's open until its checks pass
    for (size_t i = 10; i < example.size(); ++i)
        c.dack_write(example[i], i + 1 == example.size());
    run_until(c, seen, [&] { return seen.next(dp::EV_XFERDONE).has_value(); });
    CHECK_EQ(ovname(c), parsed(example, 1).name);

    // the engine's UPC, its bank in bit 12, at a breakpoint on the op's first word in bank 1
    const uint16_t at = c.engine().entry(0x180);
    CHECK_EQ(at & 0x1000, 0x1000);
    c.write(OOAP_UBRK, static_cast<uint8_t>(at));
    c.write(OOAP_UBRK + 1, static_cast<uint8_t>(0x80 | at >> 8));
    const std::vector<int32_t> keys = {1}, table = {1, 1};
    alloc(c, seen, 1, 1);
    alloc(c, seen, 2, 2);
    alloc(c, seen, 3, 1);
    CHECK(c.handle_write(1, 0, i32(keys)));
    CHECK(c.handle_write(2, 0, i32(table)));
    CHECK(c.host_command(OOAP_JOB, TAG, job(0x80, 1, 1, 2, 3, 0)));
    run_until(c, seen, [&] { return c.peek(OOAP_STATUS) & OOAP_ST_HALTED; });
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_HALTED);
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
    CHECK_EQ(c.peek(OOAP_UPC) | c.peek(OOAP_UPC + 1) << 8, at);
    c.write(OOAP_UBRK + 1, 0);
    c.write(OOAP_CONTROL, OOAP_CT_RUN); // RUN goes on
    std::optional<DpCard::Event> r;
    run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY)).has_value(); });
    CHECK(r && r->status == 0);
    CHECK(from_i32(c.handle_read(3, 0, 8)) == std::vector<int32_t>{0});

    CHECK_EQ(call(c, seen, OOAP_UCLOAD, ucload_args(0, OOAP_U_EMPTY)).status, 0);
    CHECK(none(c));
}

TEST(an_overlay_keeping_state_in_scalar_scratch_across_jnext_fails)
{
    // The failure it guards: an overlay that relies on R8-R11 or the latches across jnext passing on the emulator
    // and failing on the card (ooap issue 29, RD29-14). scratch.mc copies A to D through R9, kept across its jnext.
    // With no command served it copies; with one served at a jnext, by the HLE, the element across that jnext is
    // the fixed pattern's, not A's, as a card's scalar routine would have changed R9; and the command did its work.
    Card c;
    Seen seen;
    CHECK_EQ(ucload(c, seen, overlay_file("scratch.mc")).status, 0);
    const std::vector<int32_t> xs = {1, 2, 3, 4, 5, 6, 7, 8};
    copy_operands(c, seen, xs);
    CHECK_EQ(call(c, seen, OOAP_JOB, job(0x80, 8, 1, 0, 2)).status, 0);
    CHECK(from_i32(c.handle_read(2, 0, 64)) == xs);

    CHECK(c.handle_write(2, 0, i32(std::vector<int32_t>(8, 0))));
    CHECK(c.host_command(OOAP_JOB, TAG, job(0x80, 8, 1, 0, 2)));
    run_until(c, seen, [&] { return c.engine().job_done() >= 3; });
    c.write(OOAP_FMT, OOAP_FMT_INT32); // FLD R3 = 1234, written mid-job
    const auto v = le(1234, 4);
    for (unsigned i = 0; i < 4; ++i)
        c.write(OOAP_OPBUF + i, v[i]);
    c.write(OOAP_REGSEL, 0x30);
    c.write(OOAP_CMD, OOAP_C_FLD);
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_BUSY); // BUSY at its write
    std::optional<DpCard::Event> r;
    run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY)).has_value(); });
    CHECK(r && r->status == 0);
    CHECK_EQ(c.peek(OOAP_STATUS) & (OOAP_ST_BUSY | OOAP_ST_DONE), OOAP_ST_DONE);
    CHECK_EQ(c.peek(OOAP_ERRCODE), 0);

    const std::vector<int32_t> d = from_i32(c.handle_read(2, 0, 64));
    unsigned wrong = 0;
    for (size_t i = 0; i < xs.size(); ++i)
        wrong += d[i] != xs[i];
    CHECK_EQ(wrong, 1u); // the one element across the jnext that served the command
    c.write(OOAP_REGSEL, 0x03);
    CHECK_EQ(c.command(OOAP_C_FST), 0);
    CHECK_EQ(c.peek(OOAP_OPBUF) | c.peek(OOAP_OPBUF + 1) << 8, 1234);
}

TEST(a_command_written_mid_element_leaves_the_jobs_format_latch)
{
    // The failure it guards: the engine taking a command's format into a job part-way through an element (ooap
    // issue 37, R142-2). mid.mc copies A to D in INT32 with words between each element's read and its store; FLD R3
    // in MBF40 is written between them, and must change nothing of the job's until its jnext serves it.
    Card c;
    Seen seen;
    CHECK_EQ(ucload(c, seen, overlay_file("mid.mc")).status, 0);
    const std::vector<int32_t> xs = {100, -200, 300, -400};
    copy_operands(c, seen, xs);
    const uint16_t between = static_cast<uint16_t>(c.engine().entry(0x180) + 3); // after the read, before the store
    CHECK(c.host_command(OOAP_JOB, TAG, job(0x80, 4, 1, 0, 2)));
    CHECK(run_until(c, seen, [&] { return c.engine().job_done() >= 1 && c.engine().upc() == between; }));
    c.write(OOAP_FMT, OOAP_FMT_MBF40);
    const uint8_t two[5] = {0x82, 0x00, 0x00, 0x00, 0x00}; // 2.0
    for (unsigned i = 0; i < 5; ++i)
        c.write(OOAP_OPBUF + i, two[i]);
    c.write(OOAP_REGSEL, 0x30);
    c.write(OOAP_CMD, OOAP_C_FLD);
    std::optional<DpCard::Event> r;
    run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY)).has_value(); });
    CHECK(r && r->status == 0);
    CHECK(from_i32(c.handle_read(2, 0, 32)) == xs); // every element in the job's INT32
    CHECK_EQ(c.peek(OOAP_STATUS) & (OOAP_ST_BUSY | OOAP_ST_DONE), OOAP_ST_DONE);
    c.write(OOAP_REGSEL, 0x03);
    c.write(OOAP_FMT, OOAP_FMT_INT32);
    CHECK_EQ(c.command(OOAP_C_FST), 0);
    CHECK_EQ(c.peek(OOAP_OPBUF), 2); // the command's own work, in its own format
}

TEST(control_reset_keeps_a_running_overlay_job)
{
    // The failure it guards: a scalar-unit reset killing a running job, against host contract 0.3 (CONTROL's RESET is
    // the scalar unit's; only DP_CTRL's RESET stops a job; R142-7). deep.mc's copy runs, CONTROL's RESET is written
    // part-way, and the job still ends with its REPLY and all of D written.
    Card c;
    Seen seen;
    CHECK_EQ(ucload(c, seen, overlay_file("deep.mc")).status, 0);
    const std::vector<int32_t> xs = {1, -2, 3, -4, 5, -6, 7, -8};
    copy_operands(c, seen, xs);
    CHECK(c.host_command(OOAP_JOB, TAG, job(0x80, 8, 1, 0, 2)));
    CHECK(run_until(c, seen, [&] { return c.engine().job_done() >= 3; }));
    c.write(OOAP_CONTROL, OOAP_CT_RUN | OOAP_CT_RESET);
    CHECK(c.peek(OOAP_STATUS) & OOAP_ST_JOBS);
    std::optional<DpCard::Event> r;
    run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY)).has_value(); });
    CHECK(r && r->status == 0);
    CHECK(from_i32(c.handle_read(2, 0, 64)) == xs);
}

namespace
{
    struct AccEnd
    {
        std::array<uint64_t, 3> r2;   ///< the engine's R2: mantissa, exponent, sign
        std::vector<uint8_t> fst;     ///< FST R2's OPBUF, in MBF40, after the job
        std::vector<uint8_t> fst3;    ///< FST R3's OPBUF, in MBF40, after the job
    };
    void scalar(Card &c, uint8_t regsel, uint8_t cmd, const uint8_t (&mbf40)[5])
    {
        c.write(OOAP_FMT, OOAP_FMT_MBF40);
        for (unsigned i = 0; i < 5; ++i)
            c.write(OOAP_OPBUF + i, mbf40[i]);
        c.write(OOAP_REGSEL, regsel);
        c.write(OOAP_CMD, cmd);
    }
    std::vector<uint8_t> fst(Card &c, uint8_t s)
    {
        c.write(OOAP_FMT, OOAP_FMT_MBF40);
        c.write(OOAP_REGSEL, s);
        CHECK_EQ(c.command(OOAP_C_FST), 0);
        std::vector<uint8_t> b;
        for (unsigned i = 0; i < 5; ++i)
            b.push_back(c.peek(OOAP_OPBUF + i));
        return b;
    }
    /// acc.mc's sum in R2 from 1.0 over 8 elements; with `served`, FLD R3 = 2.0 is written part-way through.
    AccEnd acc_run(bool served)
    {
        Card c;
        Seen seen;
        CHECK_EQ(ucload(c, seen, overlay_file("acc.mc")).status, 0);
        copy_operands(c, seen, {0, 0, 0, 0, 0, 0, 0, 0});
        const uint8_t one[5] = {0x81, 0x00, 0x00, 0x00, 0x00}, two[5] = {0x82, 0x00, 0x00, 0x00, 0x00};
        c.write(OOAP_FMT, OOAP_FMT_MBF40);
        for (unsigned i = 0; i < 5; ++i)
            c.write(OOAP_OPBUF + i, one[i]);
        c.write(OOAP_REGSEL, 0x20);
        CHECK_EQ(c.command(OOAP_C_FLD), 0); // R2 = 1.0
        CHECK(c.host_command(OOAP_JOB, TAG, job(0x80, 8, 1, 0, 2)));
        if (served)
        {
            CHECK(run_until(c, seen, [&] { return c.engine().job_done() >= 3; }));
            scalar(c, 0x30, OOAP_C_FLD, two); // R3 = 2.0, served at the overlay's next jnext
        }
        std::optional<DpCard::Event> r;
        run_until(c, seen, [&] { return (r = seen.next(dp::EV_REPLY)).has_value(); });
        CHECK(r && r->status == 0);
        CHECK_EQ(c.peek(OOAP_STATUS) & OOAP_ST_BUSY, 0);
        AccEnd e{{c.engine().mantissa().reg(2), c.engine().exponent().reg(2), c.engine().sign(2)}, fst(c, 0x02),
                 fst(c, 0x03)};
        return e;
    }
} // namespace

TEST(a_command_served_at_jnext_keeps_the_overlays_registers)
{
    // The failure it guards: a host command served during an overlay job wiping the overlay's registers, or reading
    // them stale (R150-1). acc.mc adds 1 to R2's exponent each element, so R2 = 1.0 ends as 256; FLD R3, which has
    // nothing to do with R2, is served part-way. R2 and FST R2 must be what a run with no command gives.
    const AccEnd quiet = acc_run(false), served = acc_run(true);
    CHECK(served.r2 == quiet.r2);
    CHECK(served.fst == quiet.fst);
    CHECK(quiet.fst == (std::vector<uint8_t>{0x89, 0x00, 0x00, 0x00, 0x00})); // 256: the sum itself
    CHECK(served.fst3 == (std::vector<uint8_t>{0x82, 0x00, 0x00, 0x00, 0x00})); // the command's own work
}

int main() { return ooe::test::run_all(); }
