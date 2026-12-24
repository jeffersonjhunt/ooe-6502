/**
 * @file test_dp_base.cpp
 * @brief The device protocol's base (dp_card.h): its registers, rings, replies, events, transfers, handles, the
 * aperture's contract, the interrupt, the resets and the firmware's slots.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * A small class on the base (TestCard) with one command of its own, EMIT, that posts class events, so the
 * overflow rules can be driven. The card is driven by its registers as the host would (write(), read()), and by
 * host_send() and host_events() where only the records matter; time by advance_to().
 */

#include "harness.h"

#include "crc32.h"
#include "dp_card.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint8_t EMIT = 0x20, EV_PING = 0x20, EV_OTHER = 0x30;

    class TestCard : public DpCard
    {
    public:
        static Identity ident(bool aperture)
        {
            Identity i;
            i.id = 0x9A;
            i.cls = dp::CLASS_MATH;
            i.device = 0x0123;
            i.memsize = 16; // 1 MB
            i.features[0] = dp::F_FWUPDATE | dp::F_READ | dp::F_WIDE | dp::F_SELFTEST | (aperture ? dp::F_APERTURE : 0);
            i.name = "test card";
            i.fw_major = 1;
            i.fw_minor = 2;
            i.fw_build = 77;
            if (aperture)
            {
                i.run_base = 0;
                i.run_size = 0x10000; // 64 KB
                i.aperture_at = 0xF00000;
            }
            return i;
        }
        explicit TestCard(bool aperture = false) : DpCard(ident(aperture)) {}
        bool own = false;
        unsigned stops = 0, resets = 0;

    protected:
        bool own_irq() const override { return own; }
        int class_args(uint8_t op) const override { return op == EMIT ? 3 : -1; }
        void class_names(const Command &, std::vector<uint16_t> &) const override {}
        Outcome class_command(const Command &c, Reply &r) override
        {
            if (c.op != EMIT)
            {
                r.status = dp::E_UNKNOWN;
                return Outcome::Done;
            }
            for (unsigned i = 0; i < c.u16(0); ++i)
                post_class_event(c.args[2] ? c.args[2] : EV_PING, c.tag, 0, std::vector<uint8_t>(16, uint8_t(i)));
            return Outcome::Done;
        }
        uint32_t class_selftest(uint32_t asked) override { return asked & 0x7; }
        void class_stop() override { ++stops; }
        void class_reset() override { ++resets; }
    };

    void run_ms(DpCard &c, uint32_t ms) { c.advance_to(DpCard::MS.time_of(c.ms() + ms)); }
    /// The card run a millisecond at a time until `done()` holds: a wait on the card's state, where its timing isn't
    /// the subject. Not by `max_ms`: a failure, said, naming `what`.
    template <typename P>
    bool run_until(DpCard &c, P done, const char *what, uint32_t max_ms)
    {
        for (uint32_t n = 0; !done(); ++n)
        {
            if (n == max_ms)
            {
                std::printf("  run_until: no %s in %u ms\n", what, max_ms);
                return false;
            }
            run_ms(c, 1);
        }
        return true;
    }
    /// Up: READY, from power-on or a restart (STARTUP_MS on this card; the spec's limit, 250 ms, is the bound).
    bool up(DpCard &c) { return run_until(c, [&] { return c.ready(); }, "READY", 250); }
    /// A firmware write over: FWBUSY clear (FLASH_MS on this card).
    bool flashed(DpCard &c)
    {
        return run_until(c, [&] { return (c.peek(dp::STATUS) & dp::ST_FWBUSY) == 0; }, "end of FWBUSY",
                         10 * DpCard::FLASH_MS);
    }

    std::vector<uint8_t> le16(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8)}; }
    std::vector<uint8_t> le32(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; }
    std::vector<uint8_t> cat(std::initializer_list<std::vector<uint8_t>> parts)
    {
        std::vector<uint8_t> out;
        for (const auto &p : parts)
            out.insert(out.end(), p.begin(), p.end());
        return out;
    }
    uint32_t u32(const std::vector<uint8_t> &d, size_t at)
    {
        return uint32_t(d[at] | d[at + 1] << 8 | d[at + 2] << 16) | uint32_t(d[at + 3]) << 24;
    }

    /// One command and its one event: the REPLY.
    DpCard::Event call(DpCard &c, uint8_t op, const std::vector<uint8_t> &args = {}, uint8_t tag = 7)
    {
        CHECK(c.host_command(op, tag, args));
        auto ev = c.host_events();
        CHECK_EQ(ev.size(), 1u);
        if (ev.empty())
            return {};
        CHECK_EQ(ev[0].kind, dp::EV_REPLY);
        CHECK_EQ(ev[0].tag, tag);
        return ev[0];
    }
    uint8_t alloc(DpCard &c, uint16_t h, uint32_t size, uint8_t flags = 0)
    {
        return call(c, dp::MEM_ALLOC, cat({le16(h), le32(size), {flags, 0}})).status;
    }
    std::vector<uint8_t> image(uint16_t device, uint8_t major, uint8_t minor, uint16_t build, size_t body_len)
    {
        std::vector<uint8_t> body(body_len);
        for (size_t i = 0; i < body_len; ++i)
            body[i] = uint8_t(i * 7 + 3);
        std::vector<uint8_t> h = cat({{'O', 'O', 'F', 'W'}, le16(dp::VENDOR_OO), le16(device), {1, 0, major, minor},
                                      le16(build), {0, 0}, le32(uint32_t(body_len)),
                                      le32(Crc32::of(body.data(), body.size())), le32(0)});
        const auto hc = le32(Crc32::of(h.data(), h.size()));
        h.insert(h.end(), hc.begin(), hc.end());
        h.insert(h.end(), body.begin(), body.end());
        return h;
    }
    void put_data(DpCard &c, const std::vector<uint8_t> &bytes)
    {
        for (uint8_t b : bytes)
            c.write(dp::DATA, b);
    }
} // namespace

TEST(the_registers_name_the_protocol_and_the_card)
{
    TestCard c;
    CHECK_EQ(c.peek(dp::MAGIC), 0x44);
    CHECK_EQ(c.peek(dp::MAGIC + 1), 0x50);
    CHECK_EQ(c.peek(dp::VERSION), 1);
    CHECK_EQ(c.peek(dp::CLASS), dp::CLASS_MATH);
    CHECK_EQ(c.peek(dp::VENDOR) | c.peek(dp::VENDOR + 1) << 8, 0x4F4F);
    CHECK_EQ(c.peek(dp::DEVICE) | c.peek(dp::DEVICE + 1) << 8, 0x0123);
    CHECK_EQ(c.peek(dp::QUEUES), 1);
    CHECK_EQ(c.peek(dp::MEMSIZE), 16);
    CHECK_EQ(c.peek(dp::FWVER), 1);
    CHECK_EQ(c.peek(dp::FWVER + 1), 2);
    CHECK_EQ(c.peek(dp::FWBUILD), 77);
    CHECK_EQ(c.peek(dp::FWSLOT), 0);
    CHECK_EQ(c.peek(dp::FEATURES), dp::F_FWUPDATE | dp::F_READ | dp::F_WIDE | dp::F_SELFTEST);
    CHECK_EQ(c.peek(0x07F), 0x9A);   // the ID byte, the class's own registers'
    CHECK_EQ(c.peek(0x0C0), 0);      // reserved
    CHECK_EQ(c.peek(0x3FF), 0);
}

TEST(ready_comes_after_startup_and_a_command_before_it_is_not_ready)
{
    TestCard c;
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, 0);
    CHECK_EQ(call(c, dp::NOP).status, dp::E_NOTREADY);
    REQUIRE(up(c));
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, dp::ST_READY);
    CHECK_EQ(c.read(dp::ISR) & dp::IRQ_READY, dp::IRQ_READY);
    c.write(dp::ISR, dp::IRQ_READY);
    CHECK_EQ(c.read(dp::ISR) & dp::IRQ_READY, 0);
    CHECK_EQ(call(c, dp::NOP).status, 0);
    CHECK(DpCard::STARTUP_MS <= 250); // the spec's limit
}

TEST(every_command_gets_one_reply_in_order_and_quiet_only_on_an_error)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK(c.host_command(dp::NOP, 1, {}));
    CHECK(c.host_command(dp::NOP, 2, {}, dp::CF_QUIET));
    CHECK(c.host_command(dp::MEM_FREE, 3, le16(9), dp::CF_QUIET)); // no such handle: replies
    CHECK(c.host_command(dp::NOP, 4, {}));
    auto ev = c.host_events();
    CHECK_EQ(ev.size(), 3u);
    if (ev.size() == 3)
    {
        CHECK_EQ(ev[0].tag, 1);
        CHECK_EQ(ev[1].tag, 3);
        CHECK_EQ(ev[1].status, dp::E_HANDLE);
        CHECK_EQ(ev[2].tag, 4);
    }
    CHECK_EQ(c.read(dp::CMDTAIL), c.peek(dp::CMDHEAD)); // all taken
}

TEST(identify_gives_its_64_bytes)
{
    TestCard c;
    REQUIRE(up(c));
    auto e = call(c, dp::IDENTIFY);
    CHECK_EQ(e.data.size(), 64u);
    if (e.data.size() != 64)
        return;
    CHECK_EQ(e.data[0] | e.data[1] << 8, 0x4F4F);
    CHECK_EQ(e.data[2] | e.data[3] << 8, 0x0123);
    CHECK_EQ(e.data[4], dp::CLASS_MATH);
    CHECK_EQ(e.data[6], 1);
    CHECK_EQ(e.data[7], 1);
    CHECK_EQ(e.data[8], 1);
    CHECK_EQ(e.data[9], 2);
    CHECK_EQ(e.data[10], 77);
    CHECK_EQ(e.data[12], 0);
    CHECK_EQ(e.data[13], DpCard::SLOT_NONE);
    CHECK_EQ(e.data[16], 16);
    CHECK_EQ(e.data[20], c.peek(dp::FEATURES));
    CHECK_EQ(u32(e.data, 28), 0x100000u);
    CHECK_EQ(std::string(reinterpret_cast<const char *>(&e.data[32])), std::string("test card"));
}

TEST(unknown_commands_and_long_arguments_are_refused_and_short_ones_read_zero)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(call(c, 0x07).status, dp::E_UNKNOWN);  // kept for later
    CHECK_EQ(call(c, 0x55).status, dp::E_UNKNOWN);  // a class number the class doesn't have
    CHECK_EQ(call(c, 0xF3).status, dp::E_UNKNOWN);
    CHECK_EQ(call(c, dp::MEM_FREE, {1, 0, 0}).status, dp::E_LENGTH);
    CHECK_EQ(call(c, dp::MEM_FREE, {}).status, dp::E_HANDLE); // handle 0, read as zeros
    CHECK_EQ(call(c, dp::NOP).status, 0);                     // the ring goes on
}

TEST(a_ring_error_stops_the_ring_until_reset)
{
    TestCard c;
    REQUIRE(up(c));
    c.write(dp::CMDHEAD, 2); // not 4-aligned
    c.write(dp::CMDHEAD + 1, 0);
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_CMDERR, dp::ST_CMDERR);
    CHECK_EQ(c.read(dp::ERROR), dp::E_RING);
    CHECK_EQ(c.read(dp::ISR) & dp::IRQ_CMDERR, dp::IRQ_CMDERR);
    CHECK(c.host_command(dp::NOP, 1, {}));
    CHECK_EQ(c.host_events().size(), 0u); // nothing taken
    c.write(dp::CTRL, dp::CTRL_RESET);
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_CMDERR, 0);
    CHECK_EQ(call(c, dp::NOP).status, 0);

    // A record that runs past the head: LEN 8, the head moved past only its header.
    c.write(dp::CMDRING + 0, dp::NOP);
    c.write(dp::CMDRING + 1, 8);
    c.write(dp::CMDRING + 2, 1);
    c.write(dp::CMDRING + 3, 0);
    c.write(dp::CTRL, dp::CTRL_RESET); // the rings at 0
    c.write(dp::CMDRING + 0, dp::NOP);
    c.write(dp::CMDRING + 1, 8);
    c.write(dp::CMDHEAD, 4);
    c.write(dp::CMDHEAD + 1, 0);
    CHECK_EQ(c.read(dp::ERROR), dp::E_RING);
}

TEST(both_rings_wrap_with_a_marker)
{
    TestCard c;
    REQUIRE(up(c));
    // 200 commands of 16 bytes pass the 1 KB command ring's end three times; each reply of 72 bytes (IDENTIFY's)
    // passes the 2 KB event ring's.
    unsigned replies = 0;
    for (unsigned i = 0; i < 200; ++i)
    {
        CHECK(c.host_command(dp::NOP, uint8_t(i), std::vector<uint8_t>(0)));
        CHECK(c.host_command(dp::IDENTIFY, uint8_t(i), {}));
        for (const auto &e : c.host_events())
        {
            ++replies;
            CHECK_EQ(e.kind, dp::EV_REPLY);
            CHECK_EQ(e.tag, uint8_t(i));
        }
    }
    CHECK_EQ(replies, 400u);
}

TEST(a_full_event_ring_stops_commands_not_replies)
{
    TestCard c;
    REQUIRE(up(c));
    unsigned sent = 0;
    while (c.host_command(dp::IDENTIFY, uint8_t(sent), {}))
        ++sent;
    CHECK(sent > 28); // the 2 KB ring holds 28 replies of 72 bytes; the rest wait in the command ring
    CHECK(c.read(dp::CMDTAIL) != c.peek(dp::CMDHEAD));
    auto ev = c.host_events(); // room back: the card takes what waited
    for (size_t more = ev.size(); more && ev.size() <= sent;) // until a call brings nothing more
    {
        auto next = c.host_events();
        more = next.size();
        ev.insert(ev.end(), next.begin(), next.end());
    }
    CHECK_EQ(ev.size(), sent);
    for (size_t i = 0; i < ev.size(); ++i)
        CHECK_EQ(ev[i].tag, uint8_t(i));
}

TEST(class_events_dropped_when_full_are_counted_by_a_lost_event)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK(c.host_command(EMIT, 1, {200, 0, 0})); // 200 of 24 bytes: the ring takes 85
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_EVLOST, dp::ST_EVLOST);
    auto ev = c.host_events();
    // The LOST comes when there is room again, where the loss happened.
    auto more = c.host_events();
    ev.insert(ev.end(), more.begin(), more.end());
    unsigned pings = 0, lost = 0, replies = 0;
    for (const auto &e : ev)
    {
        if (e.kind == EV_PING)
            ++pings;
        else if (e.kind == dp::EV_LOST)
        {
            ++lost;
            CHECK_EQ(e.tag, 0);
            CHECK_EQ(pings + (e.data[0] | e.data[1] << 8), 200u);
        }
        else if (e.kind == dp::EV_REPLY)
        {
            ++replies;
            CHECK_EQ(pings, 0u); // the command's reply, then what it caused
        }
    }
    CHECK_EQ(lost, 1u);
    CHECK_EQ(replies, 1u);
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_EVLOST, 0);
}

TEST(events_masks_the_class_groups_but_never_the_protocol_kinds)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(call(c, dp::EVENTS, le16(0x0000)).status, 0); // even the protocol's groups off
    CHECK(c.host_command(EMIT, 2, {3, 0, EV_PING}));
    CHECK(c.host_command(EMIT, 3, {2, 0, EV_OTHER}));
    auto ev = c.host_events();
    CHECK_EQ(ev.size(), 2u); // the two replies only
    CHECK_EQ(call(c, dp::EVENTS, le16(1u << 3)).status, 0);
    CHECK(c.host_command(EMIT, 4, {3, 0, EV_PING}));
    CHECK(c.host_command(EMIT, 5, {2, 0, EV_OTHER}));
    ev = c.host_events();
    CHECK_EQ(ev.size(), 4u); // two replies and the two of group 3
}

TEST(handles_are_allocated_freed_and_counted)
{
    TestCard c;
    REQUIRE(up(c));
    auto e = call(c, dp::MEM_ALLOC, cat({le16(5), le32(1000), {dp::MA_CLEAR, 0}}));
    CHECK_EQ(e.status, 0);
    CHECK_EQ(u32(e.data, 0), 1024u); // rounded up to the 256-byte unit
    CHECK_EQ(alloc(c, 5, 16), dp::E_HANDLE); // in use
    CHECK_EQ(alloc(c, 0, 16), dp::E_HANDLE);
    CHECK_EQ(alloc(c, 6, 0), dp::E_PARAM);
    CHECK_EQ(alloc(c, 6, 0x200000), dp::E_PARAM); // more than the card has
    CHECK_EQ(alloc(c, 6, 0xFFF00), dp::E_MEMORY); // no run that large is left
    CHECK_EQ(alloc(c, 7, 16, dp::MA_MAPPABLE), dp::E_PARAM); // no aperture
    auto info = call(c, dp::MEM_INFO);
    CHECK_EQ(info.data.size(), 16u);
    CHECK_EQ(u32(info.data, 0), 0x100000u);
    CHECK_EQ(u32(info.data, 4), 0x100000u - 1024);
    CHECK_EQ(info.data[12], 1);
    CHECK_EQ(call(c, dp::MEM_FREE, le16(5)).status, 0);
    CHECK_EQ(call(c, dp::MEM_FREE, le16(5)).status, dp::E_HANDLE);
    CHECK_EQ(c.handles(), 0u);
    CHECK_EQ(alloc(c, 6, 0xFFF00), 0); // the whole card's room again
}

TEST(mem_write_and_mem_read_move_bytes_through_data)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(alloc(c, 1, 256), 0);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(10), le32(4)}), 9).status, 0);
    CHECK_EQ(c.read(dp::STATUS) & (dp::ST_XFER | dp::ST_DATA), dp::ST_XFER | dp::ST_DATA);
    CHECK_EQ(c.read(dp::XDIR), dp::X_IN);
    CHECK_EQ(c.read(dp::XTAG), 9);
    CHECK_EQ(c.read(dp::XLEFT), 4);
    put_data(c, {0xDE, 0xAD});
    CHECK_EQ(c.read(dp::XLEFT), 2);
    put_data(c, {0xBE, 0xEF, 0x55}); // the last byte has no transfer: dropped
    CHECK_EQ(c.read(dp::XDIR), dp::X_NONE);
    CHECK_EQ(c.read(dp::ISR) & dp::IRQ_XDONE, dp::IRQ_XDONE);
    auto ev = c.host_events();
    CHECK_EQ(ev.size(), 1u);
    if (!ev.empty())
    {
        CHECK_EQ(ev[0].kind, dp::EV_XFERDONE);
        CHECK_EQ(ev[0].tag, 9);
        CHECK_EQ(ev[0].status, 0);
        CHECK_EQ(u32(ev[0].data, 0), 4u);
    }
    CHECK(c.handle_read(1, 10, 4) == std::vector<uint8_t>({0xDE, 0xAD, 0xBE, 0xEF}));
    CHECK_EQ(call(c, dp::MEM_READ, cat({le16(1), le32(10), le32(4)}), 8).status, 0);
    CHECK_EQ(c.read(dp::XDIR), dp::X_OUT);
    CHECK_EQ(c.read(dp::DATA), 0xDE);
    CHECK_EQ(c.read(dp::DATA + 1), 0xAD);
    CHECK_EQ(c.read(dp::DATA), 0xBE);
    CHECK_EQ(c.read(dp::DATA), 0xEF);
    CHECK_EQ(c.read(dp::DATA), 0xFF); // nothing to give
    CHECK_EQ(c.host_events().size(), 1u);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(250), le32(7)})).status, dp::E_RANGE);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(2), le32(0), le32(1)})).status, dp::E_HANDLE);
}

TEST(one_transfer_at_a_time_and_what_names_it_waits)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(alloc(c, 1, 256), 0);
    CHECK_EQ(alloc(c, 2, 256), 0);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(0), le32(2)}), 1).status, 0);
    CHECK(c.host_command(dp::MEM_FILL, 2, cat({le16(2), le32(0), le32(4), {1, 0x77, 0}}))); // another handle: runs
    CHECK(c.host_command(dp::MEM_WRITE, 3, cat({le16(2), le32(0), le32(1)})));            // a second transfer: waits
    CHECK(c.host_command(dp::NOP, 4, {}));                                                 // behind it
    auto ev = c.host_events();
    CHECK_EQ(ev.size(), 1u);
    if (!ev.empty())
        CHECK_EQ(ev[0].tag, 2);
    put_data(c, {1, 2});
    ev = c.host_events(); // XFERDONE 1, then 3's reply, then 4's
    CHECK_EQ(ev.size(), 3u);
    if (ev.size() == 3)
    {
        CHECK_EQ(ev[0].kind, dp::EV_XFERDONE);
        CHECK_EQ(ev[1].tag, 3);
        CHECK_EQ(ev[2].tag, 4);
    }
    // Naming the open transfer's handle waits; so does FENCE.
    CHECK(c.host_command(dp::CHECKSUM, 5, cat({le16(2), le32(0), le32(0)})));
    CHECK_EQ(c.host_events().size(), 0u);
    c.write(dp::DATA, 9);
    ev = c.host_events();
    CHECK_EQ(ev.size(), 2u);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(0), le32(1)}), 6).status, 0);
    CHECK(c.host_command(dp::NOP, 7, {}, dp::CF_FENCE));
    CHECK_EQ(c.host_events().size(), 0u);
    c.write(dp::CTRL, dp::CTRL_XABORT);
    ev = c.host_events();
    CHECK_EQ(ev.size(), 2u);
    if (ev.size() == 2)
    {
        CHECK_EQ(ev[0].kind, dp::EV_XFERDONE);
        CHECK_EQ(ev[0].status, dp::E_ABORTED);
        CHECK_EQ(u32(ev[0].data, 0), 0u);
        CHECK_EQ(ev[1].tag, 7);
    }
}

TEST(dma_moves_data_only_while_asked_and_words_with_wide)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(alloc(c, 1, 256), 0);
    CHECK(!c.drq());
    c.write(dp::CTRL, dp::CTRL_DRQ);
    CHECK(!c.drq()); // no transfer open
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(0), le32(4)})).status, 0);
    CHECK(c.drq());
    c.dack_write_word(0x2211, false);
    c.dack_write_word(0x4433, true);
    CHECK(!c.drq());
    CHECK(c.handle_read(1, 0, 4) == std::vector<uint8_t>({0x11, 0x22, 0x33, 0x44}));
    c.host_events();
    CHECK_EQ(call(c, dp::MEM_READ, cat({le16(1), le32(1), le32(2)})).status, 0);
    CHECK_EQ(c.dack_read_word(true), 0x3322);
    c.host_events();
    c.write(dp::CTRL, 0);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(0), le32(4)})).status, 0);
    CHECK(!c.drq()); // DRQ off
}

TEST(copy_fill_and_checksum)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(alloc(c, 1, 256), 0);
    CHECK(c.handle_write(1, 0, {'1', '2', '3', '4', '5', '6', '7', '8', '9'}));
    auto e = call(c, dp::CHECKSUM, cat({le16(1), le32(0), le32(9)}));
    CHECK_EQ(u32(e.data, 0), 0xCBF43926u);
    CHECK_EQ(u32(e.data, 4), 9u);
    e = call(c, dp::CHECKSUM, cat({le16(1), le32(250), le32(0)})); // 0: to the end
    CHECK_EQ(u32(e.data, 4), 6u);
    CHECK_EQ(call(c, dp::MEM_COPY, cat({le16(1), le32(0), le16(1), le32(2), le32(5)})).status, 0); // overlapping
    CHECK(c.handle_read(1, 0, 7) == std::vector<uint8_t>({'1', '2', '1', '2', '3', '4', '5'}));
    CHECK_EQ(call(c, dp::MEM_FILL, cat({le16(1), le32(16), le32(4), {2, 0xAB, 0xCD}})).status, 0);
    CHECK(c.handle_read(1, 16, 4) == std::vector<uint8_t>({0xAB, 0xCD, 0xAB, 0xCD}));
    CHECK_EQ(call(c, dp::MEM_FILL, cat({le16(1), le32(16), le32(3), {2, 0, 0}})).status, dp::E_PARAM);
    CHECK_EQ(call(c, dp::MEM_FILL, cat({le16(1), le32(16), le32(4), {3, 0, 0}})).status, dp::E_PARAM);
    CHECK_EQ(call(c, dp::MEM_COPY, cat({le16(1), le32(250), le16(1), le32(0), le32(7)})).status, dp::E_RANGE);
}

TEST(the_aperture_contract_mem_host_and_mem_unmap)
{
    TestCard none;
    REQUIRE(up(none));
    CHECK_EQ(alloc(none, 1, 256), 0);
    CHECK_EQ(call(none, dp::MEM_HOST, le16(1)).status, dp::E_UNKNOWN);

    TestCard c(true); // a 64 KB run
    REQUIRE(up(c));
    CHECK_EQ(alloc(c, 1, 0x8000, dp::MA_MAPPABLE), 0);
    CHECK_EQ(alloc(c, 2, 0x8000), 0); // plain: outside the run
    CHECK(c.handle(2)->addr >= 0x10000);
    CHECK(c.handle_write(2, 0, {1, 2, 3}));
    auto e = call(c, dp::MEM_HOST, le16(1));
    CHECK_EQ(e.status, 0);
    CHECK_EQ(e.data.size(), 7u);
    const uint32_t at = e.data[0] | e.data[1] << 8 | e.data[2] << 16;
    CHECK(at >= 0xF00000 && at + 0x8000 <= 0xF10000);
    CHECK_EQ(u32(e.data, 3), 0x8000u);
    CHECK(c.handle(1)->held);
    e = call(c, dp::MEM_HOST, le16(2)); // moved into the run, its bytes with it
    CHECK_EQ(e.status, 0);
    CHECK(c.handle(2)->addr < 0x10000);
    CHECK(c.handle_read(2, 0, 3) == std::vector<uint8_t>({1, 2, 3}));
    CHECK_EQ(alloc(c, 3, 0x100, dp::MA_MAPPABLE), 0); // no room in the run: allocated outside
    CHECK_EQ(call(c, dp::MEM_HOST, le16(3)).status, dp::E_APERTURE);
    CHECK_EQ(call(c, dp::MEM_UNMAP, le16(1)).status, 0);
    CHECK(!c.handle(1)->held);
    CHECK_EQ(call(c, dp::MEM_HOST, le16(3)).status, 0);
    // Naming a held handle hands it back.
    CHECK(c.handle(3)->held);
    CHECK_EQ(call(c, dp::CHECKSUM, cat({le16(3), le32(0), le32(0)})).status, 0);
    CHECK(!c.handle(3)->held);
}

TEST(the_interrupt_follows_isr_and_ien_and_own)
{
    TestCard c;
    REQUIRE(up(c));
    c.write(dp::ISR, 0x1E);
    CHECK(!c.irq());
    c.write(dp::IEN, dp::IRQ_EVT);
    CHECK(!c.irq());
    CHECK(c.host_command(dp::NOP, 1, {}));
    CHECK(c.irq()); // EVT, a level
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_IRQ, dp::ST_IRQ);
    c.host_events();
    CHECK(!c.irq());
    c.own = true;
    CHECK(c.irq());
    CHECK_EQ(c.read(dp::ISR) & dp::IRQ_OWN, dp::IRQ_OWN);
    c.set_irq_dead(true);
    CHECK(!c.irq());
    c.set_irq_dead(false);
    c.own = false;
    c.write(dp::IEN, dp::IRQ_XDONE);
    CHECK_EQ(alloc(c, 1, 16), 0);
    CHECK_EQ(call(c, dp::MEM_WRITE, cat({le16(1), le32(0), le32(1)})).status, 0);
    c.write(dp::DATA, 0);
    CHECK(c.irq());
    c.write(dp::ISR, dp::IRQ_XDONE);
    CHECK(!c.irq());
}

TEST(time_counts_milliseconds_and_latches)
{
    TestCard c;
    run_ms(c, 300);
    const uint8_t lo = c.read(dp::TIME);
    const uint32_t t = lo | c.read(dp::TIME + 1) << 8;
    CHECK_EQ(t, 300u);
    run_ms(c, 0x100);
    CHECK_EQ(c.read(dp::TIME + 1), 1); // still the latched byte
    const uint8_t lo2 = c.read(dp::TIME); // the low byte first: it latches the rest
    CHECK_EQ(lo2 | c.read(dp::TIME + 1) << 8, 300 + 0x100);
}

TEST(reset_keeps_memory_and_handles_and_fwrestart_empties_them)
{
    TestCard c;
    REQUIRE(up(c));
    CHECK_EQ(alloc(c, 1, 256), 0);
    CHECK(c.handle_write(1, 0, {0x42}));
    c.write(dp::IEN, 0xFF);
    c.write(dp::CTRL, dp::CTRL_DRQ);
    CHECK(c.host_command(dp::NOP, 1, {}));
    const unsigned stops = c.stops;
    c.bus_reset();
    CHECK_EQ(c.read(dp::IEN), 0);
    CHECK_EQ(c.read(dp::CTRL), 0);
    CHECK_EQ(c.read(dp::EVTHEAD), 0);
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, dp::ST_READY);
    CHECK(c.stops > stops);
    CHECK(c.handle_read(1, 0, 1) == std::vector<uint8_t>({0x42}));
    c.write(dp::CTRL, dp::CTRL_FWRESTART);
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, 0);
    CHECK_EQ(c.handles(), 0u);
    CHECK_EQ(c.memory()[0], 0);
    REQUIRE(up(c));
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, dp::ST_READY);
    CHECK_EQ(c.read(dp::ISR) & dp::IRQ_READY, dp::IRQ_READY);
}

TEST(selftest_answers_its_bits_and_the_faults_hook)
{
    TestCard c;
    REQUIRE(up(c));
    auto e = call(c, dp::SELFTEST, le32(0xFF));
    CHECK_EQ(u32(e.data, 0), 7u);
    CHECK_EQ(u32(e.data, 4), 0u);
    c.set_faults(2);
    e = call(c, dp::SELFTEST, le32(0xFF));
    CHECK_EQ(u32(e.data, 4), 2u);
}

TEST(a_firmware_update_boots_on_trial_and_is_kept)
{
    TestCard c;
    REQUIRE(up(c));
    const auto img = image(0x0123, 2, 0, 900, 1000);
    CHECK_EQ(call(c, dp::FW_COMMIT).status, dp::E_STATE); // nothing came
    CHECK_EQ(call(c, dp::FW_BEGIN, le32(uint32_t(img.size())), 3).status, 0);
    put_data(c, img);
    auto ev = c.host_events();
    CHECK_EQ(ev.size(), 1u); // XFERDONE
    CHECK_EQ(call(c, dp::FW_COMMIT, {}, 4).status, 0);
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_FWBUSY, dp::ST_FWBUSY);
    CHECK_EQ(call(c, dp::FW_BEGIN, le32(64)).status, dp::E_BUSY);
    CHECK_EQ(call(c, dp::NOP).status, 0); // everything else is served
    REQUIRE(flashed(c));
    ev = c.host_events();
    CHECK_EQ(ev.size(), 1u);
    if (!ev.empty())
    {
        CHECK_EQ(ev[0].kind, dp::EV_FWRESULT);
        CHECK_EQ(ev[0].tag, 4);
        CHECK_EQ(ev[0].status, 0);
        CHECK(ev[0].data == std::vector<uint8_t>({2, 0, 0x84, 0x03}));
    }
    CHECK_EQ(c.read(dp::FWSLOT), dp::FW_PENDING); // A running, B marked
    auto id = call(c, dp::IDENTIFY);
    CHECK_EQ(id.data[13], DpCard::SLOT_TRIAL);
    CHECK_EQ(id.data[14], 2);
    // The power cycle: a new card, the flash's record carried over.
    TestCard d;
    d.set_firmware(c.firmware());
    REQUIRE(up(d));
    CHECK_EQ(d.read(dp::FWSLOT), dp::FW_B);
    CHECK_EQ(d.read(dp::FWVER), 2);
    CHECK_EQ(d.read(dp::FWBUILD) | d.read(dp::FWBUILD + 1) << 8, 900);
    CHECK_EQ(d.firmware().slots[1].state, DpCard::SLOT_GOOD);
}

TEST(an_image_that_fails_to_come_up_falls_back)
{
    TestCard c;
    REQUIRE(up(c));
    const auto img = image(0x0123, 3, 1, 5, 64);
    CHECK_EQ(call(c, dp::FW_BEGIN, le32(uint32_t(img.size()))).status, 0);
    put_data(c, img);
    c.host_events();
    CHECK_EQ(call(c, dp::FW_COMMIT).status, 0);
    REQUIRE(flashed(c));
    c.host_events();
    auto f = c.firmware();
    f.slots[1].comes_up = false; // the watchdog's case
    c.set_firmware(f);
    c.write(dp::CTRL, dp::CTRL_FWRESTART);
    REQUIRE(up(c));
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, dp::ST_READY);
    CHECK_EQ(c.read(dp::FWSLOT), dp::FW_FELLBACK); // A again
    CHECK_EQ(c.firmware().slots[1].state, DpCard::SLOT_BAD);
    CHECK_EQ(c.read(dp::FWVER), 1);
}

TEST(a_bad_image_is_refused_and_a_restart_drops_an_unwritten_one)
{
    TestCard c;
    REQUIRE(up(c));
    for (int bad = 0; bad < 3; ++bad)
    {
        auto img = image(bad == 2 ? 0x0999 : 0x0123, 2, 0, 1, 100);
        if (bad == 0)
            img[40] ^= 1; // the body's CRC
        if (bad == 1)
            img[29] ^= 1; // the header's
        CHECK_EQ(call(c, dp::FW_BEGIN, le32(uint32_t(img.size()))).status, 0);
        put_data(c, img);
        c.host_events();
        CHECK(c.host_command(dp::FW_COMMIT, 5, {}));
        auto ev = c.host_events(); // the reply, then the result
        CHECK_EQ(ev.size(), 2u);
        if (ev.size() == 2)
        {
            CHECK_EQ(ev[0].kind, dp::EV_REPLY);
            CHECK_EQ(ev[0].status, 0);
            CHECK_EQ(ev[1].kind, dp::EV_FWRESULT);
            CHECK_EQ(ev[1].tag, 5);
            CHECK_EQ(ev[1].status, dp::E_FIRMWARE);
        }
    }
    const auto img = image(0x0123, 2, 0, 1, 100);
    CHECK_EQ(call(c, dp::FW_BEGIN, le32(uint32_t(img.size()))).status, 0);
    put_data(c, img);
    c.host_events();
    CHECK_EQ(call(c, dp::FW_COMMIT).status, 0);
    c.write(dp::CTRL, dp::CTRL_FWRESTART); // before FWRESULT
    REQUIRE(up(c));
    CHECK_EQ(c.read(dp::FWSLOT), 0);
    CHECK_EQ(c.firmware().slots[1].state, DpCard::SLOT_NONE);
}

TEST(never_ready_hook_keeps_ready_clear)
{
    TestCard c;
    c.set_never_ready(true);
    run_ms(c, 300); // a wait for nothing: past the spec's 250 ms limit for READY, the window a host waits
    CHECK_EQ(c.read(dp::STATUS) & dp::ST_READY, 0);
}

int main() { return run_all(); }
