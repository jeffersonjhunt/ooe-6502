/**
 * @file test_dpvideo.cpp
 * @brief The OO-2's video card on the device protocol (dp_video.h): its identity and registers, surfaces and their
 * formats, each class command, the latch at vertical blank and SURFBAD, the text layer's cells, the screen modes (800 x 600
 * and back, and the modes' limits), the text cursor and the mouse pointer, the splash, the interrupt, the aperture on
 * the machine (the CPU's and DMA's wait states), the machine file's lines, and the Session's frame and firmware;
 * firmware 1.1's bitmap 256 WIDE and BANK surfaces; firmware 1.2's SCOLS, the scaled-column list.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The card alone is driven as test_dp_base drives the base: host_command() and host_events() for the records,
 * its registers by write() and peek(), time by advance_to(). The machine's cases use the proof machine
 * (machines/oo2-proof), the bus driven by hand with no CPU, or the test API's Rig.
 */

#include "harness.h"

#include "dma_controller.h"
#include "dp_video.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    const std::string MACHINE = EMU_OO2_PROOF;
    using V = DpVideo;
    /// A layer's register: its base (LAYER0, LAYER1) plus the register within it. C++20 deprecates adding the two
    /// enums straight (ooe-6502 issue 123).
    constexpr uint32_t layer(V::Reg base, V::LayerReg r) { return uint32_t{base} + uint32_t{r}; }

    /// Up: the card run a millisecond at a time until READY, from power-on or a restart (STARTUP_MS on this card).
    /// The spec's limit for READY, 250 ms, is the bound: a card not up by then is a failure, said.
    bool up(DpCard &c)
    {
        for (unsigned n = 0; !c.ready(); ++n)
        {
            if (n == 250)
            {
                std::printf("  up: no READY in 250 ms\n");
                return false;
            }
            c.advance_to(c.now() + DpCard::MS.time_of(1));
        }
        return true;
    }
    /// On to the start of the next vertical blank (line 480): the latch, and the frame done.
    void vblank(V &c)
    {
        const uint64_t f = c.frames();
        while (c.frames() == f)
            c.advance_to(c.now() + V::DOT.time_of(800));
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
    std::vector<uint8_t> words(std::initializer_list<uint32_t> ws)
    {
        std::vector<uint8_t> out;
        for (uint32_t w : ws)
        {
            out.push_back(uint8_t(w));
            out.push_back(uint8_t(w >> 8));
        }
        return out;
    }
    uint32_t u16(const std::vector<uint8_t> &d, size_t at) { return uint32_t(d[at] | d[at + 1] << 8); }
    uint32_t u32(const std::vector<uint8_t> &d, size_t at) { return u16(d, at) | u16(d, at + 2) << 16; }

    /// One command and its REPLY.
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
    uint8_t surf(V &c, uint16_t h, unsigned w, unsigned hgt, uint8_t fmt, uint8_t flags = dp::MA_CLEAR)
    {
        return call(c, V::SURF_ALLOC, cat({words({h, w, hgt}), {fmt, flags}})).status;
    }
    void reg16(V &c, uint32_t at, uint16_t v)
    {
        c.write(at, uint8_t(v));
        c.write(at + 1, uint8_t(v >> 8));
    }
    /// A card up, with firmware `fw` (1.0, the kits' before oo2/0.15, unless a case says).
    struct Card
    {
        V c;
        explicit Card(V::Firmware fw = V::FW_1_0) : c(fw)
        {
            if (!up(c))
                fail(__FILE__, __LINE__, "the card never came up");
        }
        uint8_t px(uint16_t h, unsigned x, unsigned y) const
        {
            const auto *s = c.handle(h);
            return c.memory()[s->addr + y * s->pitch + x];
        }
    };
} // namespace

// --- the card ------------------------------------------------------------------------------------------------

TEST(the_identity_and_features)
{
    V c;
    CHECK_EQ(c.peek(V::ID_REG), 0x93);
    CHECK_EQ(c.peek(dp::MAGIC), 0x44);
    CHECK_EQ(c.peek(dp::MAGIC + 1), 0x50);
    CHECK_EQ(c.peek(dp::CLASS), dp::CLASS_VIDEO);
    CHECK_EQ(c.peek(dp::DEVICE) | c.peek(dp::DEVICE + 1) << 8, 0x0093);
    CHECK_EQ(c.peek(dp::HWREV), 1);
    CHECK_EQ(c.peek(dp::MEMSIZE), 128);
    CHECK_EQ(c.peek(dp::FEATURES), 0x1F);
    CHECK_EQ(c.peek(dp::FEATURES + 1), 0);
    // APPLE since Apple IIe mode (0.2.0); MODES since the screen modes (0.3.0, oo-2 issue 17); CURSOR and POINTER
    // since the text cursor and the mouse pointer (0.4.0, oo-2 issues 23 and 29): byte 2 bits 4 and 5
    CHECK_EQ(c.peek(dp::FEATURES + 2), V::F_DRAW | V::F_APPLE | V::F_MODES | V::F_CURSOR | V::F_POINTER);
    CHECK_EQ(V::F_CURSOR, 0x10);
    CHECK_EQ(V::F_POINTER, 0x20);
    CHECK_EQ(c.peek(V::APBASE) | c.peek(V::APBASE + 1), 0);
    REQUIRE(up(c));
    const auto id = call(c, dp::IDENTIFY);
    CHECK_EQ(id.status, 0);
    REQUIRE(id.data.size() == dp::IDENT_LEN);
    CHECK_EQ(std::string(reinterpret_cast<const char *>(&id.data[32])), std::string("OO-2 video"));
    CHECK_EQ(call(c, 0x22).status, dp::E_UNKNOWN); // a kept number
    const auto st = call(c, dp::SELFTEST, le32(0xFF));
    CHECK_EQ(st.status, 0);
}

TEST(apple_chars_takes_a_character_set_into_the_cards_own_memory)
{
    Card k;
    CHECK(k.c.apple_chars().empty());
    CHECK_EQ(call(k.c, V::APPLE_CHARS, le32(2047)).status, dp::E_PARAM);
    CHECK_EQ(call(k.c, V::APPLE_CHARS, le32(8193)).status, dp::E_PARAM);
    CHECK_EQ(call(k.c, V::APPLE_CHARS, le32(2048), 5).status, 0);
    CHECK_EQ(k.c.read(dp::XDIR), dp::X_IN);
    for (unsigned i = 0; i < 2048; ++i)
        k.c.write(dp::DATA, uint8_t(i * 7));
    CHECK_EQ(k.c.read(dp::XDIR), dp::X_NONE);
    const auto done = k.c.host_events();
    REQUIRE(done.size() == 1u);
    CHECK_EQ(done[0].kind, dp::EV_XFERDONE);
    CHECK_EQ(done[0].status, 0);
    REQUIRE(k.c.apple_chars().size() == 2048u);
    CHECK_EQ(k.c.apple_chars()[100], uint8_t(700));
    // Not card memory and no handle: FREEALL leaves it.
    CHECK_EQ(call(k.c, dp::FREEALL).status, 0);
    CHECK_EQ(k.c.apple_chars().size(), 2048u);
    // An aborted transfer leaves the set it had.
    CHECK_EQ(call(k.c, V::APPLE_CHARS, le32(4096)).status, 0);
    k.c.write(dp::DATA, 0x55);
    k.c.write(dp::CTRL, dp::CTRL_XABORT);
    k.c.host_events();
    CHECK_EQ(k.c.read(dp::XDIR), dp::X_NONE);
    CHECK_EQ(k.c.apple_chars().size(), 2048u);
    CHECK_EQ(k.c.apple_chars()[0], 0);
    // FWRESTART empties it, as it does card memory.
    k.c.write(dp::CTRL, dp::CTRL_FWRESTART);
    REQUIRE(up(k.c));
    CHECK(k.c.apple_chars().empty());
}

TEST(the_registers_take_16_bits_at_the_high_byte_and_reset_to_0)
{
    V c;
    c.write(V::PAL, 0x34);
    CHECK_EQ(c.peek(V::PAL), 0);   // not yet
    c.write(V::PAL + 1, 0x12);
    CHECK_EQ(c.peek(V::PAL), 0x34);
    CHECK_EQ(c.peek(V::PAL + 1), 0x12);
    reg16(c, layer(V::LAYER1, V::HSCROLL), 0xFFFF);
    // 16 bits since oo-2 issue 17 (10 until then)
    CHECK_EQ(c.peek(layer(V::LAYER1, V::HSCROLL)) | c.peek(layer(V::LAYER1, V::HSCROLL) + 1) << 8, 0xFFFF);
    c.write(V::VMODE, 1); // the SNES mode, reserved: ignored
    CHECK_EQ(c.peek(V::VMODE), 0);
    c.write(V::CTRL, 0xFF);
    CHECK_EQ(c.peek(V::CTRL), 0x0F);
    c.write(layer(V::LAYER0, V::PALOFS), 0xFF);
    CHECK_EQ(c.peek(layer(V::LAYER0, V::PALOFS)), 0x0F);
    c.write(V::ID_REG, 0); // read-only
    CHECK_EQ(c.peek(V::ID_REG), 0x93);
    c.write(dp::CTRL, dp::CTRL_RESET);
    CHECK_EQ(c.peek(V::CTRL), 0);
    CHECK_EQ(c.peek(V::PAL) | c.peek(V::PAL + 1), 0);
    CHECK_EQ(c.peek(layer(V::LAYER1, V::HSCROLL)), 0);
    CHECK_EQ(c.peek(V::ID_REG), 0x93);
    // LINE reads the beam: line 0 at power-on, and on through the frame (100 lines on, here).
    c.advance_to(c.now() + V::DOT.time_of(800 * 100));
    const unsigned line = c.peek(V::LINE) | c.peek(V::LINE + 1) << 8;
    CHECK_EQ(line, c.beam_line());
    CHECK(line < V::LINES);
}

TEST(surf_alloc_pitches_and_formats)
{
    Card k;
    auto alloc = [&](uint16_t h, unsigned w, unsigned hgt, uint8_t fmt) {
        return call(k.c, V::SURF_ALLOC, cat({words({h, w, hgt}), {fmt, 0}}));
    };
    struct
    {
        unsigned w;
        uint8_t fmt;
        uint32_t pitch;
    } cases[] = {{9, V::FMT_I1, 2}, {17, V::FMT_I1, 4}, {5, V::FMT_I4, 4}, {640, V::FMT_I8, 640},
                 {3, V::FMT_I8, 4}, {3, V::FMT_RGB444, 6}};
    uint16_t h = 1;
    for (const auto &t : cases)
    {
        const auto r = alloc(h, t.w, 3, t.fmt);
        CHECK_EQ(r.status, 0);
        CHECK_EQ(u16(r.data, 0), t.pitch);
        CHECK_EQ(u32(r.data, 2), t.pitch * 3);
        CHECK_EQ(V::pitch_of(t.w, t.fmt), t.pitch);
        ++h;
    }
    CHECK_EQ(alloc(20, 8, 8, 0).status, dp::E_PARAM);
    CHECK_EQ(alloc(20, 8, 8, 5).status, dp::E_PARAM);
    CHECK_EQ(alloc(20, 0, 8, V::FMT_I8).status, dp::E_PARAM);
    CHECK_EQ(alloc(20, 8, 0, V::FMT_I8).status, dp::E_PARAM);
    // 1-65,535 each way since oo-2 issue 17 (1-4,096 until then), as card memory allows.
    CHECK_EQ(alloc(21, 4097, 1, V::FMT_I8).status, 0);
    CHECK_EQ(alloc(20, 4096, 4096, V::FMT_RGB444).status, dp::E_MEMORY); // 32 MB: past the card
    CHECK_EQ(alloc(1, 8, 8, V::FMT_I8).status, dp::E_HANDLE);           // in use
}

TEST(surf_info_and_the_held_bit)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 100, 20, V::FMT_RGB444, dp::MA_MAPPABLE), 0);
    auto info = call(k.c, V::SURF_INFO, le16(1));
    REQUIRE(info.data.size() == 15u);
    CHECK_EQ(u16(info.data, 0), 100u);
    CHECK_EQ(u16(info.data, 2), 20u);
    CHECK_EQ(info.data[4], V::FMT_RGB444);
    CHECK_EQ(info.data[5], 0x01); // mappable, not held
    CHECK_EQ(u16(info.data, 6), 200u);
    CHECK_EQ(u32(info.data, 8), 4000u);
    CHECK_EQ(info.data[12] | info.data[13] << 8 | info.data[14] << 16, 0);
    const auto host = call(k.c, dp::MEM_HOST, le16(1));
    CHECK_EQ(host.status, 0);
    REQUIRE(host.data.size() == 7u);
    const uint32_t at = host.data[0] | host.data[1] << 8 | host.data[2] << 16;
    CHECK(at >= V::APERTURE && at < V::APERTURE + V::APERTURE_SIZE);
    info = call(k.c, V::SURF_INFO, le16(1));
    CHECK_EQ(info.data[5], 0x03); // held: SURF_INFO doesn't take it back
    CHECK_EQ(uint32_t(info.data[12] | info.data[13] << 8 | info.data[14] << 16), at);
    CHECK_EQ(call(k.c, V::FILL, words({1, 0, 0, 1, 1, 0})).status, 0); // a draw names it: the host's no longer
    CHECK_EQ(call(k.c, V::SURF_INFO, le16(1)).data[5], 0x01);
    CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(2), le32(300), {0, 0}})).status, 0); // a plain handle
    info = call(k.c, V::SURF_INFO, le16(2));
    CHECK_EQ(u16(info.data, 0), 512u); // its size, as the width (256-byte units)
    CHECK_EQ(u16(info.data, 2), 1u);
    CHECK_EQ(info.data[4], 0);
    CHECK_EQ(u16(info.data, 6), 0u);
    CHECK_EQ(call(k.c, V::SURF_INFO, le16(3)).status, dp::E_HANDLE);
}

TEST(rect_write_and_rect_read_move_rows_through_data)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 10, 6, V::FMT_I8), 0);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({1, 2, 3, 3, 2}), 5).status, 0);
    CHECK_EQ(k.c.read(dp::XDIR), dp::X_IN);
    CHECK_EQ(k.c.read(dp::XLEFT), 6);
    for (int b = 1; b <= 6; ++b)
        k.c.write(dp::DATA, uint8_t(b));
    CHECK_EQ(k.c.read(dp::XDIR), dp::X_NONE);
    CHECK_EQ(k.c.host_events().size(), 1u); // XFERDONE
    CHECK_EQ(k.px(1, 2, 3), 1);
    CHECK_EQ(k.px(1, 4, 3), 3);
    CHECK_EQ(k.px(1, 2, 4), 4); // the next row, at the pitch
    CHECK_EQ(k.px(1, 4, 4), 6);
    CHECK_EQ(k.px(1, 5, 3), 0);
    CHECK_EQ(call(k.c, V::RECT_READ, words({1, 2, 3, 2, 2}), 6).status, 0);
    CHECK_EQ(k.c.read(dp::XDIR), dp::X_OUT);
    std::vector<uint8_t> got;
    for (int i = 0; i < 4; ++i)
        got.push_back(k.c.read(dp::DATA));
    CHECK(got == std::vector<uint8_t>({1, 2, 4, 5}));
    k.c.host_events();
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({1, 8, 0, 3, 1})).status, dp::E_RANGE);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({1, 0, 5, 1, 2})).status, dp::E_RANGE);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({1, 0, 0, 0, 1})).status, dp::E_PARAM);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({9, 0, 0, 1, 1})).status, dp::E_HANDLE);
    // I1 and I4: whole bytes only.
    CHECK_EQ(surf(k.c, 2, 32, 4, V::FMT_I1), 0);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({2, 4, 0, 8, 1})).status, dp::E_PARAM);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({2, 8, 0, 12, 1})).status, dp::E_PARAM);
    CHECK_EQ(surf(k.c, 3, 32, 4, V::FMT_I4), 0);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({3, 1, 0, 2, 1})).status, dp::E_PARAM);
    CHECK_EQ(call(k.c, V::RECT_WRITE, words({3, 2, 1, 4, 1}), 8).status, 0); // 2 bytes
    k.c.write(dp::DATA, 0xAB);
    k.c.write(dp::DATA, 0xCD);
    k.c.host_events();
    const auto *s3 = k.c.handle(3);
    CHECK_EQ(k.c.memory()[s3->addr + s3->pitch + 1], 0xAB);
    CHECK_EQ(k.c.memory()[s3->addr + s3->pitch + 2], 0xCD);
    // A plain handle has no rows.
    CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(4), le32(256), {0, 0}})).status, 0);
    CHECK_EQ(call(k.c, V::RECT_READ, words({4, 0, 0, 1, 1})).status, V::E_FORMAT);
}

TEST(fill_clips_and_writes_each_format)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 10, 10, V::FMT_I8), 0);
    CHECK_EQ(call(k.c, V::FILL, words({1, 8, 8, 5, 5, 0x1E7})).status, 0); // past the edges: clipped
    CHECK_EQ(k.px(1, 9, 9), 0xE7);
    CHECK_EQ(k.px(1, 7, 9), 0);
    CHECK_EQ(k.px(1, 9, 7), 0);
    CHECK_EQ(call(k.c, V::FILL, words({1, 20, 20, 5, 5, 1})).status, 0); // nothing drawn: still 0
    CHECK_EQ(surf(k.c, 2, 9, 1, V::FMT_I1), 0);
    CHECK_EQ(call(k.c, V::FILL, words({2, 1, 0, 8, 1, 1})).status, 0);
    const auto *s2 = k.c.handle(2);
    CHECK_EQ(k.c.memory()[s2->addr], 0x7F);
    CHECK_EQ(k.c.memory()[s2->addr + 1], 0x80);
    CHECK_EQ(surf(k.c, 3, 4, 1, V::FMT_I4), 0);
    CHECK_EQ(call(k.c, V::FILL, words({3, 1, 0, 2, 1, 0xA})).status, 0);
    const auto *s3 = k.c.handle(3);
    CHECK_EQ(k.c.memory()[s3->addr], 0x0A);
    CHECK_EQ(k.c.memory()[s3->addr + 1], 0xA0);
    CHECK_EQ(surf(k.c, 4, 2, 1, V::FMT_RGB444), 0);
    CHECK_EQ(call(k.c, V::FILL, words({4, 1, 0, 1, 1, 0xFABC})).status, 0);
    const auto *s4 = k.c.handle(4);
    CHECK_EQ(k.c.memory()[s4->addr + 2], 0xBC);
    CHECK_EQ(k.c.memory()[s4->addr + 3], 0x8A); // bits 14-12 written 0, bit 15 kept
    CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(5), le32(256), {0, 0}})).status, 0);
    CHECK_EQ(call(k.c, V::FILL, words({5, 0, 0, 1, 1, 0})).status, V::E_FORMAT);
}

TEST(copy_overlaps_as_if_through_a_buffer_and_needs_one_format)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 8, 1, V::FMT_I8), 0);
    const auto *s = k.c.handle(1);
    for (unsigned i = 0; i < 8; ++i)
        k.c.memory()[s->addr + i] = uint8_t(i + 1);
    CHECK_EQ(call(k.c, V::COPY, words({1, 0, 0, 1, 2, 0, 5, 1})).status, 0); // right by 2, overlapping
    std::vector<uint8_t> row(k.c.memory() + s->addr, k.c.memory() + s->addr + 8);
    CHECK(row == std::vector<uint8_t>({1, 2, 1, 2, 3, 4, 5, 8}));
    CHECK_EQ(call(k.c, V::COPY, words({1, 2, 0, 1, 0, 0, 6, 1})).status, 0); // left by 2
    row.assign(k.c.memory() + s->addr, k.c.memory() + s->addr + 8);
    CHECK(row == std::vector<uint8_t>({1, 2, 3, 4, 5, 8, 5, 8}));
    CHECK_EQ(surf(k.c, 2, 8, 8, V::FMT_I8), 0);
    CHECK_EQ(call(k.c, V::COPY, words({1, 4, 0, 2, 6, 7, 8, 8})).status, 0); // clipped to both
    CHECK_EQ(k.px(2, 6, 7), 5);
    CHECK_EQ(k.px(2, 7, 7), 8);
    CHECK_EQ(surf(k.c, 3, 8, 8, V::FMT_I4), 0);
    CHECK_EQ(call(k.c, V::COPY, words({1, 0, 0, 3, 0, 0, 1, 1})).status, V::E_FORMAT);
}

TEST(blit_ops_key_and_expand)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 4, 1, V::FMT_I8), 0);
    CHECK_EQ(surf(k.c, 2, 4, 1, V::FMT_I8), 0);
    const auto *s = k.c.handle(1), *d = k.c.handle(2);
    for (unsigned i = 0; i < 4; ++i)
    {
        k.c.memory()[s->addr + i] = uint8_t(0x0F * i); // 00 0F 1E 2D
        k.c.memory()[d->addr + i] = 0x33;
    }
    auto blit = [&](uint16_t src, uint16_t dst, uint8_t flags, uint16_t key, uint16_t fg = 0, uint16_t bg = 0) {
        return call(k.c, V::BLIT, cat({words({src, 0, 0, dst, 0, 0, 4, 1}), {flags, 0}, words({key, fg, bg})})).status;
    };
    CHECK_EQ(blit(1, 2, V::BL_XOR, 0), 0);
    CHECK_EQ(k.px(2, 1, 0), 0x33 ^ 0x0F);
    CHECK_EQ(blit(1, 2, V::BL_KEY, 0x1E), 0); // copy, but where the source is the key
    CHECK_EQ(k.px(2, 0, 0), 0x00);
    CHECK_EQ(k.px(2, 2, 0), 0x33 ^ 0x1E); // left alone
    CHECK_EQ(k.px(2, 3, 0), 0x2D);
    // EXPAND: an I1 source into I8, 1s the foreground, 0s the background (or nothing with KEY).
    CHECK_EQ(surf(k.c, 3, 8, 1, V::FMT_I1), 0);
    k.c.memory()[k.c.handle(3)->addr] = 0xA0; // 1 0 1 0
    CHECK_EQ(blit(3, 2, V::BL_EXPAND, 0, 7, 9), 0);
    CHECK_EQ(k.px(2, 0, 0), 7);
    CHECK_EQ(k.px(2, 1, 0), 9);
    CHECK_EQ(k.px(2, 2, 0), 7);
    for (unsigned i = 0; i < 4; ++i)
        k.c.memory()[d->addr + i] = 0x44;
    CHECK_EQ(blit(3, 2, V::BL_EXPAND | V::BL_KEY, 0, 7, 9), 0);
    CHECK_EQ(k.px(2, 0, 0), 7);
    CHECK_EQ(k.px(2, 1, 0), 0x44);
    CHECK_EQ(blit(1, 3, 0, 0), V::E_FORMAT); // without EXPAND: one format
    CHECK_EQ(blit(1, 2, V::BL_EXPAND, 0), V::E_FORMAT); // EXPAND needs I1
}

TEST(drawline_draws_and_clips)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 8, 8, V::FMT_I8), 0);
    CHECK_EQ(call(k.c, V::DRAWLINE, words({1, 0xFFFE, 0xFFFE, 9, 9, 5})).status, 0); // (-2,-2) to (9,9)
    for (unsigned i = 0; i < 8; ++i)
        CHECK_EQ(k.px(1, i, i), 5);
    CHECK_EQ(k.px(1, 1, 0), 0);
    CHECK_EQ(call(k.c, V::DRAWLINE, words({1, 7, 0, 0, 0, 6})).status, 0); // right to left
    for (unsigned i = 0; i < 8; ++i)
        CHECK_EQ(k.px(1, i, 0), 6);
}

TEST(drawtext_draws_glyphs_from_a_font)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 20, 20, V::FMT_I8), 0);
    CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(2), le32(4096), {dp::MA_CLEAR, 0}})).status, 0);
    std::vector<uint8_t> glyph(16, 0);
    glyph[0] = 0x81;
    glyph[1] = 0xFF;
    CHECK(k.c.handle_write(2, 'A' * 16, glyph));
    for (unsigned x = 0; x < 20; ++x)
        k.c.memory()[k.c.handle(1)->addr + x] = 0x55;
    auto text = [&](int16_t x, int16_t y, uint8_t height, uint8_t flags, const std::string &s) {
        std::vector<uint8_t> a = cat({words({1, uint16_t(x), uint16_t(y), 2}), {height, flags}, words({3, 4}),
                                      {uint8_t(s.size())}});
        a.insert(a.end(), s.begin(), s.end());
        return call(k.c, V::DRAWTEXT, a).status;
    };
    CHECK_EQ(text(0, 0, 2, V::TX_TRANSP, "AA"), 0);
    CHECK_EQ(k.px(1, 0, 0), 3);
    CHECK_EQ(k.px(1, 1, 0), 0x55); // transparent: left alone
    CHECK_EQ(k.px(1, 7, 0), 3);
    CHECK_EQ(k.px(1, 8, 0), 3);    // the second glyph, 8 to the right
    CHECK_EQ(k.px(1, 3, 1), 3);
    CHECK_EQ(k.px(1, 3, 2), 0);    // 2 rows high
    CHECK_EQ(text(-4, 10, 0, 0, "A"), 0); // clipped at the left; the background drawn
    CHECK_EQ(k.px(1, 0, 10), 4);
    CHECK_EQ(k.px(1, 3, 10), 3);
    CHECK_EQ(k.px(1, 2, 12), 4);   // 16 rows: rows 2-15 the background
    CHECK_EQ(k.px(1, 4, 10), 0);   // past the glyph: nothing
    // Heights of 17-32 are new (the configurable text layer, oo-2 issue 16): over 32 is refused.
    CHECK_EQ(text(0, 0, 33, 0, "A"), dp::E_PARAM);
    // A count past the codes sent.
    std::vector<uint8_t> a = cat({words({1, 0, 0, 2}), {0, 0}, words({1, 0}), {5, 'A'}});
    CHECK_EQ(call(k.c, V::DRAWTEXT, a).status, dp::E_LENGTH);
    CHECK_EQ(call(k.c, V::DRAWTEXT, cat({words({1, 0, 0, 9}), {0, 0}, words({1, 0}), {1, 'A'}})).status,
             dp::E_HANDLE);
}

TEST(vsync_replies_at_the_next_vertical_blank_and_holds_what_follows)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 4, 4, V::FMT_I8), 0);
    vblank(k.c);
    k.c.advance_to(k.c.now() + V::DOT.time_of(800 * 10)); // into the frame
    CHECK(k.c.host_command(V::VSYNC, 1, {}));
    CHECK(k.c.host_command(V::FILL, 2, words({1, 0, 0, 1, 1, 9})));
    CHECK(k.c.host_events().empty());
    CHECK_EQ(k.px(1, 0, 0), 0); // behind VSYNC: not yet
    const uint64_t f = k.c.frames();
    vblank(k.c);
    CHECK_EQ(k.c.frames(), f + 1);
    const auto ev = k.c.host_events();
    REQUIRE(ev.size() == 2u);
    CHECK_EQ(ev[0].tag, 1);
    CHECK_EQ(ev[0].status, 0);
    CHECK_EQ(ev[1].tag, 2);
    CHECK_EQ(k.px(1, 0, 0), 9);
    // A reset empties the ring: a VSYNC waiting there never replies.
    CHECK(k.c.host_command(V::VSYNC, 3, {}));
    k.c.write(dp::CTRL, dp::CTRL_RESET);
    vblank(k.c);
    CHECK(k.c.host_events().empty());
}

// --- the display ---------------------------------------------------------------------------------------------

namespace
{
    /// A card showing surface 4 (I8 640 x 480) on layer 0 in bitmap 640, palette 1.
    struct Shown : Card
    {
        Shown()
        {
            CHECK_EQ(surf(c, 1, 256, 1, V::FMT_RGB444), 0);
            CHECK(c.handle_write(1, 2, {0xFF, 0x0F})); // entry 1 white
            CHECK(c.handle_write(1, 4, {0x00, 0x0F})); // entry 2 red
            CHECK_EQ(surf(c, 4, 640, 480, V::FMT_I8), 0);
            reg16(c, V::PAL, 1);
            c.write(layer(V::LAYER0, V::CONFIG), V::BITMAP640);
            reg16(c, layer(V::LAYER0, V::MAP), 4);
            c.write(V::CTRL, V::DISPLAY | V::LAYER0_ON);
        }
        uint32_t pixel(unsigned x, unsigned y) const { return c.frame()[y * V::WIDTH + x]; }
    };
} // namespace

TEST(a_surface_shows_from_the_vertical_blank_after_its_registers)
{
    Shown s;
    CHECK_EQ(call(s.c, V::FILL, words({4, 10, 20, 1, 1, 1})).status, 0);
    vblank(s.c); // the handles latched
    vblank(s.c); // a frame drawn with them
    CHECK_EQ(s.pixel(10, 20), raster::rgba(0xFFF));
    CHECK_EQ(s.pixel(11, 20), raster::rgba(0x000));
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, 0);
    // A scroll wraps at the surface's width: HSCROLL 1,014 is 374 into a 640-wide surface, so its column 10
    // shows at x 640 - 374 + 10.
    reg16(s.c, layer(V::LAYER0, V::HSCROLL), 1014);
    vblank(s.c);
    vblank(s.c);
    CHECK_EQ(s.pixel(10 + 640 - 374, 20), raster::rgba(0xFFF));
}

TEST(the_latch_surfbad_and_handle_0)
{
    Shown s;
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, 0);
    reg16(s.c, layer(V::LAYER0, V::MAP), 9); // no such handle
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, 0); // not until the latch
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, V::ST_SURFBAD);
    reg16(s.c, layer(V::LAYER0, V::MAP), 1); // the palette: not an I8 640 x 480 surface
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, V::ST_SURFBAD);
    reg16(s.c, layer(V::LAYER0, V::MAP), 0); // none: nothing shows, nothing wrong
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, 0);
    vblank(s.c);
    CHECK_EQ(s.pixel(0, 0), raster::rgba(0x000));
    reg16(s.c, layer(V::LAYER0, V::MAP), 9);
    s.c.write(V::CTRL, V::DISPLAY); // the layer off: its handle isn't in use
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, 0);
    reg16(s.c, V::PAL, 7); // a palette that isn't
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, V::ST_SURFBAD);
}

TEST(a_shown_surface_freed_keeps_its_memory_until_the_next_vertical_blank)
{
    Shown s;
    CHECK_EQ(call(s.c, V::FILL, words({4, 0, 0, 640, 480, 2})).status, 0);
    vblank(s.c);
    const uint32_t addr = s.c.handle(4)->addr;
    CHECK_EQ(call(s.c, dp::MEM_FREE, le16(4)).status, 0);
    // Its memory isn't another's yet: a new allocation of the same size goes elsewhere.
    CHECK_EQ(surf(s.c, 5, 640, 480, V::FMT_I8), 0);
    CHECK(s.c.handle(5)->addr != addr);
    vblank(s.c); // the latch: handle 4 is gone, and SURFBAD
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, V::ST_SURFBAD);
    CHECK_EQ(call(s.c, dp::MEM_FREE, le16(5)).status, 0);
    CHECK_EQ(surf(s.c, 6, 640, 480, V::FMT_I8), 0);
    CHECK_EQ(s.c.handle(6)->addr, addr); // let go: the room again
}

// --- the text layer's cells (oo-2's hw/design.md, "The text layer's cells"; ooe-6502 issue 28) ----------------

namespace
{
    const uint32_t WHITE = raster::rgba(0xFFF), RED = raster::rgba(0xF00), BLUE = raster::rgba(0x00F),
                   BLACK = raster::rgba(0x000);

    /// A card showing a text layer on layer 0: palette 1 (entry 1 white, 2 red, 3 blue, the border), the cells
    /// in plain handle 2 and the font in plain handle 3. Glyph 1 is solid; glyph 2 has, in row r, only the pixel
    /// r mod the cell's width lit. Every other cell is code 0, attribute 0: transparent, so entry 0 (black) shows.
    struct TextShown : Card
    {
        unsigned cw, ch, cols, rows;
        TextShown(uint8_t type, unsigned cell_w, unsigned cell_h, unsigned n_cols, unsigned n_rows,
                  uint32_t map_size = 0)
            : cw(cell_w), ch(cell_h), cols(n_cols), rows(n_rows)
        {
            CHECK_EQ(surf(this->c, 1, 256, 1, V::FMT_RGB444), 0);
            CHECK(c.handle_write(1, 2, {0xFF, 0x0F, 0x00, 0x0F, 0x0F, 0x00}));
            const unsigned row_bytes = cw > 8 ? 2 : 1, stride = row_bytes * (ch > 16 ? 32 : 16);
            alloc(2, map_size ? map_size : cols * rows * 2);
            alloc(3, 256 * stride);
            std::vector<uint8_t> solid(stride, 0), diag(stride, 0);
            for (unsigned y = 0; y < ch; ++y)
                for (unsigned x = 0; x < cw; ++x)
                {
                    solid[y * row_bytes + x / 8] |= uint8_t(0x80 >> (x % 8));
                    if (x == y % cw)
                        diag[y * row_bytes + x / 8] |= uint8_t(0x80 >> (x % 8));
                }
            CHECK(c.handle_write(3, 1 * stride, solid));
            CHECK(c.handle_write(3, 2 * stride, diag));
            reg16(this->c, V::PAL, 1);
            c.write(V::BORDER, 3);
            c.write(layer(V::LAYER0, V::CONFIG), type);
            reg16(this->c, layer(V::LAYER0, V::MAP), 2);
            reg16(this->c, layer(V::LAYER0, V::TILE), 3);
            c.write(V::CTRL, V::DISPLAY | V::LAYER0_ON);
        }
        void alloc(uint16_t h, uint32_t size)
        {
            CHECK_EQ(call(c, dp::MEM_ALLOC, cat({le16(h), le32(size), {dp::MA_CLEAR, 0}})).status, 0);
        }
        void shape(uint8_t w, uint8_t h, uint8_t cl, uint8_t rw)
        {
            c.write(layer(V::LAYER0, V::CELLW), w);
            c.write(layer(V::LAYER0, V::CELLH), h);
            c.write(layer(V::LAYER0, V::COLS), cl);
            c.write(layer(V::LAYER0, V::ROWS), rw);
        }
        /// Cell (col, row) shows code `code` in white on red.
        void cell(unsigned col, unsigned row, uint8_t code)
        {
            CHECK(c.handle_write(2, (row * cols + col) * 2, {code, 0x21}));
        }
        /// Latched at one vertical blank, drawn by the next.
        void show()
        {
            vblank(c);
            vblank(c);
        }
        uint32_t pixel(unsigned x, unsigned y) const { return c.frame()[y * V::WIDTH + x]; }
        /// Every pixel of cell (col, row), whose top left is at screen (x0, y0) and each pixel `xs` wide, is
        /// glyph 2's: white where row r's pixel r mod CELLW is, red elsewhere.
        bool diag_at(unsigned x0, unsigned y0, unsigned xs = 1) const
        {
            for (unsigned y = 0; y < ch; ++y)
                for (unsigned x = 0; x < cw * xs; ++x)
                    if (pixel(x0 + x, y0 + y) != ((x / xs) == y % cw ? WHITE : RED))
                        return false;
            return true;
        }
        bool surfbad() const { return c.peek(V::STATUS) & V::ST_SURFBAD; }
    };
} // namespace

TEST(the_text_layers_cell_registers_read_as_written_latch_and_reset_to_0)
{
    V c;
    for (unsigned n = 0; n < 2; ++n)
        for (uint8_t r : {V::CELLW, V::CELLH, V::COLS, V::ROWS})
        {
            const uint32_t at = (n ? V::LAYER1 : V::LAYER0) + r;
            CHECK_EQ(c.peek(at), 0); // power-on: today's layer
            c.write(at, uint8_t(0xA0 + r + n));
            CHECK_EQ(c.peek(at), 0xA0 + r + n); // a byte, as written, out of range or not
        }
    CHECK_EQ(c.peek(V::LAYER0 + 0xE) | c.peek(V::LAYER0 + 0xF), 0); // +$E-$F still reserved
    c.write(dp::CTRL, dp::CTRL_RESET);
    for (unsigned n = 0; n < 2; ++n)
        for (uint8_t r : {V::CELLW, V::CELLH, V::COLS, V::ROWS})
            CHECK_EQ(c.peek((n ? V::LAYER1 : V::LAYER0) + r), 0);
}

TEST(the_text_layers_0_is_todays_layer_exactly)
{
    // Text 80 and text 40, scrolled, with each register 0 and then with today's values written out: the same
    // frame, pixel for pixel.
    for (uint8_t type : {V::TEXT80, V::TEXT40})
    {
        const unsigned cols = type == V::TEXT80 ? 80 : 40;
        TextShown t(type, 8, 16, cols, 30);
        for (unsigned i = 0; i < cols * 30; i += 7)
            CHECK(t.c.handle_write(2, i * 2, {uint8_t(1 + i % 2), uint8_t(i)}));
        reg16(t.c, layer(V::LAYER0, V::HSCROLL), 1000);
        reg16(t.c, layer(V::LAYER0, V::VSCROLL), 999);
        t.show();
        CHECK(!t.surfbad());
        const std::vector<uint32_t> zero(t.c.frame(), t.c.frame() + V::WIDTH * V::HEIGHT);
        t.shape(8, 16, uint8_t(cols), 30);
        t.show();
        CHECK(!t.surfbad());
        const std::vector<uint32_t> written(t.c.frame(), t.c.frame() + V::WIDTH * V::HEIGHT);
        CHECK(zero == written);
    }
}

TEST(the_text_layer_shows_80x60_with_an_8x8_font)
{
    TextShown t(V::TEXT80, 8, 8, 80, 60);
    t.shape(8, 8, 0, 0); // as many as fit: 80 x 60
    t.cell(0, 0, 2);
    t.cell(79, 59, 2);
    t.cell(37, 21, 1);
    t.show();
    CHECK(!t.surfbad());
    CHECK(t.diag_at(0, 0));
    CHECK(t.diag_at(79 * 8, 59 * 8));
    CHECK_EQ(t.pixel(37 * 8, 21 * 8), WHITE);
    CHECK_EQ(t.pixel(37 * 8 + 7, 21 * 8 + 7), WHITE);
    CHECK_EQ(t.pixel(37 * 8 + 8, 21 * 8), BLACK); // the next cell: code 0, transparent
    CHECK_EQ(t.pixel(37 * 8, 21 * 8 + 8), BLACK);
    CHECK(t.pixel(639, 479) != BLUE); // covered to the screen's edges: no border
    // A cells handle of today's 4,800 bytes is too small for 80 x 60: nothing shows, and SURFBAD.
    TextShown small(V::TEXT80, 8, 8, 80, 60, 4800);
    small.shape(8, 8, 0, 0);
    small.show();
    CHECK(small.surfbad());
    CHECK_EQ(small.pixel(0, 0), BLUE); // the layer shows nothing: the border
}

TEST(the_text_layer_shows_106x43_with_a_6x11_font_and_the_border_past_it)
{
    TextShown t(V::TEXT80, 6, 11, 106, 43);
    t.shape(6, 11, 0, 0); // as many as fit: 640 / 6 = 106, 480 / 11 = 43
    t.cell(0, 0, 2);
    t.cell(105, 42, 2);
    t.cell(50, 20, 1);
    t.show();
    CHECK(!t.surfbad());
    CHECK(t.diag_at(0, 0));
    CHECK(t.diag_at(105 * 6, 42 * 11));
    CHECK_EQ(t.pixel(50 * 6, 20 * 11), WHITE);
    CHECK_EQ(t.pixel(50 * 6 + 5, 20 * 11 + 10), WHITE);
    CHECK_EQ(t.pixel(50 * 6 + 6, 20 * 11), BLACK);
    // 636 x 473 covered: the border at the right 4 pixels and the bottom 7 lines.
    CHECK(t.pixel(635, 472) != BLUE);
    CHECK_EQ(t.pixel(636, 0), BLUE);
    CHECK_EQ(t.pixel(639, 100), BLUE);
    CHECK_EQ(t.pixel(0, 473), BLUE);
    CHECK_EQ(t.pixel(300, 479), BLUE);
    // Text 40: the same cell doubled across, 53 columns covering 636.
    TextShown w(V::TEXT40, 6, 11, 53, 43);
    w.shape(6, 11, 0, 0);
    w.cell(52, 42, 2);
    w.show();
    CHECK(!w.surfbad());
    CHECK(w.diag_at(52 * 12, 42 * 11, 2));
    CHECK_EQ(w.pixel(636, 0), BLUE);
}

TEST(the_text_layers_widest_and_tallest_cells_read_two_byte_rows)
{
    // 16 x 32: rows of 2 bytes, a glyph every 64; 40 x 15 fit.
    TextShown t(V::TEXT80, 16, 32, 40, 15);
    t.shape(16, 32, 0, 0);
    t.cell(39, 14, 2);
    t.cell(1, 0, 2);
    t.show();
    CHECK(!t.surfbad());
    CHECK(t.diag_at(16, 0));
    CHECK(t.diag_at(39 * 16, 14 * 32));
    // 12 x 20 with set columns and rows: a stride of 64, 10 x 5 cells covering 120 x 100.
    TextShown u(V::TEXT80, 12, 20, 10, 5);
    u.shape(12, 20, 10, 5);
    u.cell(9, 4, 2);
    u.show();
    CHECK(!u.surfbad());
    CHECK(u.diag_at(108, 80));
    CHECK_EQ(u.pixel(120, 0), BLUE);
    CHECK_EQ(u.pixel(0, 100), BLUE);
}

TEST(an_out_of_range_shape_shows_nothing_and_sets_surfbad)
{
    TextShown t(V::TEXT80, 8, 16, 80, 30);
    t.cell(0, 0, 1);
    t.show();
    CHECK(!t.surfbad());
    CHECK_EQ(t.pixel(0, 0), WHITE);
    struct
    {
        uint8_t w, h, cols, rows;
    } bad[] = {
        {1, 0, 0, 0},   // CELLW 1-3
        {3, 0, 0, 0},
        {17, 0, 0, 0},  // over 16
        {0, 3, 0, 0},   // CELLH 1-3
        {0, 33, 0, 0},  // over 32
        {8, 0, 129, 0}, // 129 x 30 cells: past the 4,800-byte cells handle (and once the scrolls' 1,024)
        {0, 16, 0, 65}, // 80 x 65 cells, likewise
    };
    for (const auto &b : bad)
    {
        t.shape(b.w, b.h, b.cols, b.rows);
        CHECK(!t.surfbad()); // not until the latch
        t.show();
        CHECK(t.surfbad());
        CHECK_EQ(t.pixel(0, 0), BLUE); // nothing shown: the border
        t.shape(0, 0, 0, 0); // back to 0: today's layer, and SURFBAD clears at the next latch
        t.show();
        CHECK(!t.surfbad());
        CHECK_EQ(t.pixel(0, 0), WHITE);
    }
    // In range at the limits: 128 x 8 = 1,024 across, 64 x 16 = 1,024 down (a cells handle big enough).
    TextShown edge(V::TEXT80, 8, 16, 128, 64);
    edge.shape(8, 16, 128, 64);
    edge.cell(0, 0, 1);
    edge.show();
    CHECK(!edge.surfbad());
    CHECK_EQ(edge.pixel(0, 0), WHITE);
    // A layer that isn't text ignores them.
    Shown s;
    s.c.write(layer(V::LAYER0, V::CELLW), 3);
    vblank(s.c);
    CHECK_EQ(s.c.peek(V::STATUS) & V::ST_SURFBAD, 0);
}

TEST(the_text_layers_cells_latch_at_the_vertical_blank_with_map_and_tile)
{
    TextShown t(V::TEXT80, 8, 8, 80, 60);
    t.cell(0, 1, 1); // row 1 of 8 x 8 cells: lines 8-15
    t.show();
    CHECK_EQ(t.pixel(0, 8), BLACK); // 8 x 16 cells: line 8 is row 0's, and cell (0, 0) is transparent
    // Each register shows its value at once, and the picture takes it at the next vertical blank.
    t.shape(8, 8, 0, 0);
    CHECK_EQ(t.c.peek(layer(V::LAYER0, V::CELLH)), 8);
    t.c.advance_to(t.c.now() + V::DOT.time_of(800 * 100)); // into the frame
    vblank(t.c); // this frame was drawn before the latch
    CHECK_EQ(t.pixel(0, 8), BLACK);
    vblank(t.c); // drawn with the latched shape
    CHECK_EQ(t.pixel(0, 8), WHITE);
    CHECK_EQ(t.pixel(0, 7), BLACK);
}

TEST(the_text_layer_scrolls_wrapping_at_its_last_row_and_column)
{
    // 6 x 11, 106 x 43: VSCROLL wraps at 473, HSCROLL at 636.
    TextShown t(V::TEXT80, 6, 11, 106, 43);
    t.shape(6, 11, 0, 0);
    t.cell(0, 0, 2);
    reg16(t.c, layer(V::LAYER0, V::VSCROLL), 11); // a row up: row 0 comes in at the bottom, above the border
    reg16(t.c, layer(V::LAYER0, V::HSCROLL), 6);  // a column left: column 0 at the right
    t.show();
    CHECK(t.diag_at(630, 462));
    CHECK_EQ(t.pixel(0, 473), BLUE);
    CHECK_EQ(t.pixel(636, 462), BLUE);
    // Fewer rows than fit: 8 x 16, 80 x 10 covers 160 lines, and scrolls wrap there.
    TextShown r(V::TEXT80, 8, 16, 80, 10);
    r.shape(0, 0, 0, 10);
    r.cell(5, 0, 2);
    r.show();
    CHECK(r.diag_at(40, 0));
    CHECK_EQ(r.pixel(0, 160), BLUE);
    reg16(r.c, layer(V::LAYER0, V::VSCROLL), 16);
    r.show();
    CHECK(r.diag_at(40, 144)); // row 0 under row 9
    reg16(r.c, layer(V::LAYER0, V::VSCROLL), 160);
    r.show();
    CHECK(r.diag_at(40, 0)); // the extent: back where it began
}

TEST(drawtext_takes_widths_other_than_8_and_heights_to_32)
{
    Card k;
    CHECK_EQ(surf(k.c, 1, 64, 40, V::FMT_I8), 0);
    CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(2), le32(16384), {dp::MA_CLEAR, 0}})).status, 0);
    auto text = [&](uint8_t height, uint8_t flags, const std::string &s) {
        std::vector<uint8_t> a = cat({words({1, 0, 0, 2}), {height, flags}, words({3, 4}), {uint8_t(s.size())}});
        a.insert(a.end(), s.begin(), s.end());
        return call(k.c, V::DRAWTEXT, a).status;
    };
    auto wipe = [&] { CHECK_EQ(call(k.c, V::FILL, words({1, 0, 0, 64, 40, 0})).status, 0); };
    // 6 wide, 11 high: 1-byte rows, a stride of 16; glyphs 6 apart; the pixels past 6 not drawn.
    std::vector<uint8_t> g(16, 0);
    g[0] = 0xFC; // row 0: all 6
    g[10] = 0x84; // row 10: the first and the sixth
    g[11] = 0xFF; // past the height: not drawn
    CHECK(k.c.handle_write(2, 'A' * 16, g));
    wipe();
    CHECK_EQ(text(11, 6 << 3, "AA"), 0);
    CHECK_EQ(k.px(1, 0, 0), 3);
    CHECK_EQ(k.px(1, 5, 0), 3);
    CHECK_EQ(k.px(1, 6, 0), 3); // the second glyph, 6 along
    CHECK_EQ(k.px(1, 12, 0), 0); // past the second: nothing
    CHECK_EQ(k.px(1, 0, 10), 3);
    CHECK_EQ(k.px(1, 1, 10), 4);
    CHECK_EQ(k.px(1, 5, 10), 3);
    CHECK_EQ(k.px(1, 0, 11), 0);
    // 8 wide, 20 high: a stride of 32 (so 'A' at 65 x 32), rows 17-19 drawn.
    std::vector<uint8_t> t(32, 0);
    t[19] = 0x80;
    CHECK(k.c.handle_write(2, 'A' * 32, t));
    wipe();
    CHECK_EQ(text(20, V::TX_TRANSP, "A"), 0);
    CHECK_EQ(k.px(1, 0, 19), 3);
    CHECK_EQ(k.px(1, 0, 18), 0);
    // 12 wide, 32 high: 2-byte rows, a stride of 64; row 31's twelfth pixel is bit 4 of its second byte.
    std::vector<uint8_t> w(64, 0);
    w[0] = 0x80;
    w[63] = 0x10;
    CHECK(k.c.handle_write(2, 'B' * 64, w));
    wipe();
    CHECK_EQ(text(32, uint8_t(12 << 3 | V::TX_TRANSP), "BB"), 0);
    CHECK_EQ(k.px(1, 0, 0), 3);
    CHECK_EQ(k.px(1, 11, 31), 3);
    CHECK_EQ(k.px(1, 12, 0), 3); // the second glyph, 12 along
    CHECK_EQ(k.px(1, 23, 31), 3);
    CHECK_EQ(k.px(1, 10, 31), 0);
    // A width of 17-31 or a height over 32: E_PARAM.
    CHECK_EQ(text(16, 17 << 3, "A"), dp::E_PARAM);
    CHECK_EQ(text(16, 31 << 3, "A"), dp::E_PARAM);
    CHECK_EQ(text(33, 0, "A"), dp::E_PARAM);
}

TEST(the_vertical_blank_interrupt_through_dp_isr_own)
{
    Card k;
    k.c.write(V::ISR, 0xFF);
    k.c.write(V::IEN, V::IRQ_VBLANK);
    vblank(k.c);
    CHECK(k.c.irq());
    CHECK_EQ(k.c.peek(V::ISR) & V::IRQ_VBLANK, V::IRQ_VBLANK);
    CHECK_EQ(k.c.peek(dp::ISR) & dp::IRQ_OWN, dp::IRQ_OWN);
    CHECK_EQ(k.c.peek(dp::IEN), 0); // OWN pulls /IRQ whatever DP_IEN says
    k.c.write(V::ISR, V::IRQ_VBLANK);
    CHECK(!k.c.irq());
    // The line interrupt at LINE.
    k.c.write(V::IEN, V::IRQ_LINE);
    reg16(k.c, V::LINE, 100);
    k.c.write(V::ISR, 0xFF);
    while (k.c.beam_line() != 100)
        k.c.advance_to(k.c.now() + V::DOT.time_of(800));
    CHECK(k.c.irq());
    k.c.write(V::IEN, 0);
    CHECK(!k.c.irq());
}

TEST(the_splash_plays_from_a_handle_and_a_bad_one_sets_surfbad)
{
    Card k;
    CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(1), le32(0x100), {dp::MA_CLEAR, 0}})).status, 0);
    reg16(k.c, V::SPLASHSRC, 1);
    k.c.write(V::SPLASH, V::SPLASH_ON); // zeros: not an image
    CHECK_EQ(k.c.peek(V::SPLASH), 0);
    CHECK_EQ(k.c.peek(V::STATUS) & V::ST_SURFBAD, V::ST_SURFBAD);
    std::vector<uint8_t> image(0xF0, 0);
    image[0] = 'O';
    image[1] = 'O';
    image[2] = 'E';
    image[3] = 'S';
    image[8] = 3; // three frames, no parts, no curves
    CHECK(k.c.handle_write(1, 0, image));
    k.c.write(V::SPLASH, V::SPLASH_ON);
    CHECK_EQ(k.c.peek(V::SPLASH), V::SPLASH_ON);
    vblank(k.c);
    CHECK_EQ(k.c.splash_frame(), 0);
    vblank(k.c);
    CHECK_EQ(k.c.splash_frame(), 1);
    vblank(k.c);
    vblank(k.c);
    CHECK_EQ(k.c.splash_frame(), -1); // over
    CHECK_EQ(k.c.peek(V::SPLASH), 0);
    k.c.write(V::SPLASH, V::SPLASH_ON);
    vblank(k.c);
    CHECK_EQ(k.c.splash_frame(), 0);
    CHECK_EQ(call(k.c, dp::STOP).status, 0); // STOP ends it
    CHECK_EQ(k.c.splash_frame(), -1);
    CHECK_EQ(k.c.peek(V::SPLASH), 0);
}

// --- screen modes (oo-2's hw/design.md, "Screen modes"; ooe-6502 issue 29) ----------------------------------

namespace
{
    /// 800 x 600's dot clock, 40 MHz.
    const timebase::ClockDomain DOT800 = *timebase::ClockDomain::rational({40'000'000, 1});

    uint32_t peek16(const V &c, uint32_t at) { return c.peek(at) | uint32_t{c.peek(at + 1)} << 8; }
    /// Entry `n` of the list, through MODESEL and MODEINFO.
    std::vector<uint8_t> entry(V &c, uint16_t n)
    {
        reg16(c, V::MODESEL, n);
        std::vector<uint8_t> e;
        for (uint32_t i = 0; i < 32; ++i)
            e.push_back(c.peek(V::MODEINFO + i));
        return e;
    }
    /// Event by event to the start of the next vertical blank: there exactly. @return its tick
    timebase::Tick to_vblank(V &c)
    {
        const uint64_t f = c.frames();
        while (c.frames() == f)
            c.advance_to(c.next_event());
        return c.now();
    }
    /// The frame's pixel (x, y), at its own width.
    uint32_t at(const V &c, unsigned x, unsigned y) { return c.frame()[y * c.frame_width() + x]; }
    /// The dot clocks a frame took, from one vertical blank to the next, in `dot`: within one of `want` (the
    /// ticks a dot starts on are rounded up).
    bool frame_takes(V &c, const timebase::ClockDomain &dot, uint64_t want)
    {
        const timebase::Tick t1 = to_vblank(c), t2 = to_vblank(c);
        const uint64_t got = dot.cycles_at(t2 - t1);
        if (got + 1 < want || got > want)
            std::printf("  a frame took %llu dot clocks, not %llu\n", static_cast<unsigned long long>(got),
                        static_cast<unsigned long long>(want));
        return got + 1 >= want && got <= want;
    }
    /// From the start of a vertical blank, a line of the mode is `htotal` dot clocks: one fewer is still the line.
    bool line_takes(V &c, const timebase::ClockDomain &dot, unsigned htotal)
    {
        const timebase::Tick t = to_vblank(c);
        const unsigned line = c.beam_line();
        c.advance_to(t + dot.time_of(htotal - 1));
        const bool same = c.beam_line() == line;
        c.advance_to(t + dot.time_of(htotal));
        return same && c.beam_line() == line + 1;
    }

    /// A card with palette 1 (entry 1 white, 2 red, 3 blue, the border, 4 green) and nothing on.
    struct Painted : Card
    {
        explicit Painted(V::Firmware fw = V::FW_1_0) : Card(fw)
        {
            CHECK_EQ(surf(c, 1, 256, 1, V::FMT_RGB444), 0);
            CHECK(c.handle_write(1, 2, {0xFF, 0x0F, 0x00, 0x0F, 0x0F, 0x00, 0xF0, 0x00}));
            reg16(c, V::PAL, 1);
            c.write(V::BORDER, 3);
        }
        void plain(uint16_t h, uint32_t size)
        {
            CHECK_EQ(call(c, dp::MEM_ALLOC, cat({le16(h), le32(size), {dp::MA_CLEAR, 0}})).status, 0);
        }
        void put(uint16_t h, unsigned x, unsigned y, uint8_t v)
        {
            const auto *s = c.handle(h);
            c.memory()[s->addr + y * s->pitch + x] = v;
        }
        void layer(unsigned n, uint8_t type, uint16_t map, uint16_t tile = 0)
        {
            const uint32_t l = n ? V::LAYER1 : V::LAYER0;
            c.write(l + V::CONFIG, type);
            reg16(c, l + V::MAP, map);
            reg16(c, l + V::TILE, tile);
        }
        bool surfbad() const { return c.peek(V::STATUS) & V::ST_SURFBAD; }
        /// Latched at one vertical blank, drawn by the next.
        void show()
        {
            to_vblank(c);
            to_vblank(c);
        }
    };
    const uint32_t GREEN = raster::rgba(0x0F0);
} // namespace

TEST(the_card_lists_its_modes_and_shows_800x600_then_640x480_again)
{
    Painted k;
    V &c = k.c;
    // The list: two entries, read through MODESEL and MODEINFO; 0 past the end.
    CHECK_EQ(peek16(c, V::MODES), 2u);
    const std::vector<uint8_t> e0 = entry(c, 0), e1 = entry(c, 1);
    CHECK(e0 == cat({words({640, 480, 5994, 800, 525}), le32(25175), {0, 10, 2, 32, 32, 0}, words({290}),
                     std::vector<uint8_t>(10, 0)}));
    CHECK(e1 == cat({words({800, 600, 6032, 1056, 628}), le32(40000), {V::MF_HPOS | V::MF_VPOS, 10, 1, 32, 16, 0},
                     words({240}), std::vector<uint8_t>(10, 0)}));
    CHECK(entry(c, 2) == std::vector<uint8_t>(32, 0));
    CHECK_EQ(peek16(c, V::MODESEL), 2u);
    CHECK_EQ(c.screen(), 0u); // MODESEL changes nothing on the screen
    CHECK_EQ(peek16(c, V::SCREEN), 0u);

    // A bitmap 640 on layer 0, an I8 surface of 800 x 600, and a text layer of 8 x 16 cells on layer 1 whose
    // COLS and ROWS are 0: as many as fit, 100 x 37 at 800 x 600. Its cells (7,400 bytes) in handle 2, its font
    // in 3 (glyph 1 solid).
    CHECK_EQ(surf(c, 4, 800, 600, V::FMT_I8), 0);
    k.put(4, 700, 500, 2);
    k.put(4, 799, 599, 4);
    k.put(4, 639, 479, 4);
    k.plain(2, 7400);
    k.plain(3, 4096);
    CHECK(c.handle_write(3, 16, std::vector<uint8_t>(16, 0xFF)));
    CHECK(c.handle_write(2, 0, {1, 0x01}));                 // cell (0, 0): white
    CHECK(c.handle_write(2, (36 * 100 + 99) * 2, {1, 0x01})); // cell (99, 36), the last that fits
    k.layer(0, V::BITMAP640, 4);
    k.layer(1, V::TEXT80, 2, 3);
    c.write(V::CTRL, V::DISPLAY | V::LAYER0_ON | V::LAYER1_ON);

    // SCREEN 1: taken at the next vertical blank. That frame is 640 x 480's; the next 800 x 600's.
    reg16(c, V::SCREEN, 1);
    CHECK_EQ(peek16(c, V::SCREEN), 1u);
    CHECK_EQ(c.screen(), 0u);
    to_vblank(c);
    CHECK_EQ(c.frame_width(), 640u);
    CHECK_EQ(c.frame_height(), 480u);
    CHECK_EQ(c.screen(), 1u);
    CHECK_EQ(c.beam_line(), 600u); // the new mode's blank
    to_vblank(c);
    CHECK_EQ(c.frame_width(), 800u);
    CHECK_EQ(c.frame_height(), 600u);
    CHECK(!k.surfbad());
    CHECK_EQ(at(c, 0, 0), WHITE);     // the text layer's cell (0, 0)
    CHECK_EQ(at(c, 799, 591), WHITE); // its cell (99, 36): 800 x 592 covered
    CHECK_EQ(at(c, 700, 500), RED);   // the bitmap under it, the whole screen
    CHECK_EQ(at(c, 799, 599), GREEN); // below the text's 37 rows
    CHECK_EQ(at(c, 8, 0), BLACK);     // transparent both: entry 0
    // 800 x 600's timing: 1,056 x 628 dot clocks at 40 MHz.
    CHECK(frame_takes(c, DOT800, 1056 * 628));
    CHECK(line_takes(c, DOT800, 1056));
    CHECK_EQ(c.beam_line(), 601u);

    // Back to 640 x 480: the same registers, the text layer 80 x 30 of the same cells, the bitmap's top left.
    reg16(c, V::SCREEN, 0);
    to_vblank(c);
    CHECK_EQ(c.frame_width(), 800u); // the frame drawn before the latch
    CHECK_EQ(c.beam_line(), 480u);
    to_vblank(c);
    CHECK_EQ(c.frame_width(), 640u);
    CHECK_EQ(c.frame_height(), 480u);
    CHECK(!k.surfbad());
    CHECK_EQ(at(c, 0, 0), WHITE);
    CHECK_EQ(at(c, 639, 479), GREEN); // the surface's (639, 479), under a transparent cell
    CHECK(frame_takes(c, V::DOT, 800 * 525));
    CHECK(line_takes(c, V::DOT, 800));
}

namespace
{
    /// Painted, with 64 sprites' table in handle 10 (all off) and an 8 x 8 image of 8 bits, every pixel 1
    /// (white), in handle 11.
    struct Sprites : Painted
    {
        Sprites()
        {
            plain(10, 512);
            plain(11, 256);
            CHECK(c.handle_write(11, 0, std::vector<uint8_t>(64, 1)));
            reg16(c, V::SPRTAB, 10);
            reg16(c, V::SPRIMG, 11);
            c.write(V::CTRL, V::DISPLAY | V::SPRITES_ON);
        }
        /// Sprite `n` at (x, y), in front, 8 x 8 at 8 bits; `full` full resolution.
        void sprite(unsigned n, uint16_t x, uint16_t y, bool full = true)
        {
            const uint16_t xx = static_cast<uint16_t>(x | (full ? 0x8000 : 0));
            CHECK(c.handle_write(10, n * 8, cat({words({0x8000, xx, y}), {0x0C, 0x00}})));
        }
    };
} // namespace

// Kept beside the done-when test: the card enforces DIRECT and SPRDIRECT itself (a program relies on exactly what
// shows), and nothing else reaches that code.
TEST(the_modes_limits_are_enforced_direct_and_sprdirect)
{
    Sprites k;
    V &c = k.c;
    // Two direct 640 layers: both at 640 x 480 (DIRECT 2); at 800 x 600 (DIRECT 1) layer 1 shows nothing.
    CHECK_EQ(surf(c, 4, 800, 600, V::FMT_RGB444), 0);
    CHECK_EQ(surf(c, 5, 800, 600, V::FMT_RGB444), 0);
    CHECK_EQ(call(c, V::FILL, words({4, 0, 0, 800, 600, 0x00F0})).status, 0); // green
    CHECK_EQ(call(c, V::FILL, words({5, 0, 0, 800, 600, 0x0F00})).status, 0); // red, in front
    k.layer(0, V::DIRECT640, 4);
    k.layer(1, V::DIRECT640, 5);
    c.write(V::CTRL, V::DISPLAY | V::LAYER0_ON | V::LAYER1_ON);
    k.show();
    CHECK(!k.surfbad());
    CHECK_EQ(at(c, 10, 10), RED);
    reg16(c, V::SCREEN, 1);
    k.show();
    CHECK(k.surfbad());
    CHECK_EQ(at(c, 10, 10), GREEN); // layer 1 past DIRECT: nothing
    CHECK_EQ(at(c, 799, 599), GREEN);
    // With layer 0 off, layer 1 is the one direct layer shown.
    c.write(V::CTRL, V::DISPLAY | V::LAYER1_ON);
    k.show();
    CHECK(!k.surfbad());
    CHECK_EQ(at(c, 10, 10), RED);
    // SPRDIRECT: 20 sprites on one line, 10 apart. While a direct 640 layer shows, 800 x 600 draws 16.
    c.write(V::SPRCTL, V::SPR_FULL);
    for (unsigned n = 0; n < 20; ++n)
        k.sprite(n, static_cast<uint16_t>(n * 10), 50);
    c.write(V::CTRL, V::DISPLAY | V::LAYER1_ON | V::SPRITES_ON);
    k.show();
    CHECK_EQ(at(c, 150, 50), WHITE); // sprite 15
    CHECK_EQ(at(c, 160, 50), RED);   // sprite 16: not drawn
    // Without a direct layer, SPRITES: 32, so all 20.
    c.write(V::CTRL, V::DISPLAY | V::SPRITES_ON);
    k.show();
    CHECK_EQ(at(c, 160, 50), WHITE);
    CHECK_EQ(at(c, 190, 50), WHITE);
    // At 640 x 480 SPRDIRECT is 32: all 20 with the direct layer.
    reg16(c, V::SCREEN, 0);
    c.write(V::CTRL, V::DISPLAY | V::LAYER1_ON | V::SPRITES_ON);
    k.show();
    CHECK_EQ(at(c, 190, 50), WHITE);
}

// --- bitmap 256's WIDE (oo-2's hw/design.md, "Bitmap 256's WIDE"; oo-2 issue 36, ooe-6502 issue 79) ---------

namespace
{
    /// Painted, on firmware `fw`, with layer 0 bitmap 256 (`wide`: with CONFIG's WIDE) on surface 4, an I8 of
    /// `w` x 240: its (0, 0) white, (w - 1, 239) green, and on row 100 its first, middle and last columns red.
    struct Wide : Painted
    {
        unsigned w;
        Wide(V::Firmware fw, bool wide, unsigned width = 320) : Painted(fw), w(width)
        {
            CHECK_EQ(surf(c, 4, w, 240, V::FMT_I8), 0);
            put(4, 0, 0, 1);
            put(4, w - 1, 239, 4);
            put(4, 0, 100, 2);
            put(4, w / 2, 100, 2);
            put(4, w - 1, 100, 2);
            layer(0, static_cast<uint8_t>(V::BITMAP256 | (wide ? raster::WIDE : 0)), 4);
            c.write(V::CTRL, V::DISPLAY | V::LAYER0_ON);
            show();
        }
        uint8_t features() const { return c.peek(dp::FEATURES + 2); }
    };
} // namespace

TEST(firmware_1_1_reports_its_version_and_the_wide256_and_bank_bits)
{
    Card k(V::FW_1_1);
    CHECK_EQ(k.c.peek(dp::FWVER), 1);
    CHECK_EQ(k.c.peek(dp::FWVER + 1), 1);
    CHECK_EQ(k.c.peek(dp::FEATURES + 2),
             V::F_DRAW | V::F_APPLE | V::F_MODES | V::F_CURSOR | V::F_POINTER | V::F_WIDE256 | V::F_BANK);
    CHECK_EQ(V::F_WIDE256, 0x40);
    CHECK_EQ(V::F_BANK, 0x80);
    // Firmware 1.0, the kits' before oo2/0.15: its version, and no WIDE256.
    Card old;
    CHECK_EQ(old.c.peek(dp::FWVER), 1);
    CHECK_EQ(old.c.peek(dp::FWVER + 1), 0);
    CHECK_EQ(old.c.peek(dp::FEATURES + 2) & (V::F_WIDE256 | V::F_BANK), 0);
}

TEST(a_320_wide_picture_on_a_wide_bitmap_256_fills_the_640_edge_to_edge)
{
    Wide k(V::FW_1_1, true);
    V &c = k.c;
    CHECK(!k.surfbad());
    // Each of the surface's pixels 2 x 2, from the screen's first column to its last: no border either side.
    CHECK_EQ(at(c, 0, 0), WHITE);
    CHECK_EQ(at(c, 1, 1), WHITE);
    CHECK_EQ(at(c, 639, 479), GREEN);
    CHECK_EQ(at(c, 638, 478), GREEN);
    CHECK_EQ(at(c, 0, 200), RED);   // row 100's first column: the left edge
    CHECK_EQ(at(c, 1, 201), RED);
    CHECK_EQ(at(c, 320, 200), RED); // its column 160: the middle
    CHECK_EQ(at(c, 321, 201), RED);
    CHECK_EQ(at(c, 319, 200), BLACK);
    CHECK_EQ(at(c, 322, 200), BLACK);
    CHECK_EQ(at(c, 639, 200), RED); // its column 319: the right edge
    CHECK_EQ(at(c, 638, 201), RED);
    CHECK_EQ(at(c, 637, 200), BLACK);
    // HSCROLL wraps at the surface's 320: 319 puts its last column at the left edge, its first after it.
    reg16(c, layer(V::LAYER0, V::HSCROLL), 319);
    k.show();
    CHECK_EQ(at(c, 0, 200), RED);
    CHECK_EQ(at(c, 2, 200), RED);
    CHECK_EQ(at(c, 2, 0), WHITE);
    // A surface narrower than 320 can't fill it: nothing shows, SURFBAD.
    Wide narrow(V::FW_1_1, true, 256);
    CHECK(narrow.surfbad());
}

TEST(without_wide_or_on_firmware_1_0_bitmap_256_shows_256_across_as_before)
{
    // Firmware 1.1 without the bit, and firmware 1.0 with it (ignored): the same 256 x 240 doubled, x 64-575,
    // the border either side, on the same 320-wide surface.
    for (const bool fw11 : {true, false})
    {
        Wide k(fw11 ? V::FW_1_1 : V::FW_1_0, !fw11);
        V &c = k.c;
        CHECK(!k.surfbad());
        CHECK_EQ(at(c, 63, 0), BLUE);
        CHECK_EQ(at(c, 64, 0), WHITE);
        CHECK_EQ(at(c, 64, 200), RED);
        CHECK_EQ(at(c, 575, 200), BLACK); // column 255: the surface's 319 isn't shown
        CHECK_EQ(at(c, 576, 200), BLUE);
        CHECK_EQ(at(c, 639, 479), BLUE);
    }
}

TEST(a_wide_bitmap_256_at_800x600_is_640x480_centred)
{
    Wide k(V::FW_1_1, true);
    V &c = k.c;
    reg16(c, V::SCREEN, 1);
    k.show();
    to_vblank(c);
    REQUIRE(c.frame_width() == 800u);
    CHECK(!k.surfbad());
    CHECK_EQ(at(c, 79, 60), BLUE);
    CHECK_EQ(at(c, 80, 59), BLUE);
    CHECK_EQ(at(c, 80, 60), WHITE);
    CHECK_EQ(at(c, 719, 539), GREEN);
    CHECK_EQ(at(c, 720, 539), BLUE);
    CHECK_EQ(at(c, 719, 540), BLUE);
}

// --- BANK surfaces (oo-2's hw/design.md, "BANK: a surface in one 65816 bank"; oo-2 issue 36, ooe-6502 issue 79) --

namespace
{
    /// MEM_HOST of `h`: its status, and the aperture address it gave.
    std::pair<uint8_t, uint32_t> host(V &c, uint16_t h)
    {
        const auto r = call(c, dp::MEM_HOST, le16(h));
        if (r.status || r.data.size() < 3)
            return {r.status, 0};
        return {r.status, uint32_t(r.data[0] | r.data[1] << 8 | r.data[2] << 16)};
    }
    uint8_t mappable(V &c, uint16_t h, uint32_t size, uint8_t flags = dp::MA_MAPPABLE)
    {
        return call(c, dp::MEM_ALLOC, cat({le16(h), le32(size), {flags, 0}})).status;
    }
} // namespace

TEST(a_bank_surface_starts_on_a_bank_boundary_and_stays_in_one_bank)
{
    Card k(V::FW_1_1);
    V &c = k.c;
    CHECK_EQ(mappable(c, 1, 1000), 0); // the run's first bytes taken
    // A 320 x 200 I8 surface with BANK: 64,000 bytes at the next bank's start, $F10000, all in that bank.
    CHECK_EQ(surf(c, 2, 320, 200, V::FMT_I8, dp::MA_CLEAR | dp::MA_BANK), 0);
    const auto [st, a] = host(c, 2);
    CHECK_EQ(st, 0);
    CHECK_EQ(a, 0xF10000u);
    CHECK_EQ((a + 64000 - 1) >> 16, a >> 16);
    // Unmapped and held again: still at a bank's start.
    CHECK_EQ(call(c, dp::MEM_UNMAP, le16(2)).status, 0);
    const auto [st2, a2] = host(c, 2);
    CHECK_EQ(st2, 0);
    CHECK_EQ(a2 & 0xFFFF, 0u);
    // Without BANK, as before: the first room in the run, after handle 1's 1,024 bytes.
    CHECK_EQ(surf(c, 3, 100, 10, V::FMT_I8, dp::MA_MAPPABLE), 0);
    CHECK_EQ(host(c, 3).second, 0xF00400u);
    // On firmware 1.0 the bit is ignored: the surface goes where it always did.
    Card old;
    CHECK_EQ(mappable(old.c, 1, 1000), 0);
    CHECK_EQ(surf(old.c, 2, 320, 200, V::FMT_I8, dp::MA_CLEAR | dp::MA_MAPPABLE | dp::MA_BANK), 0);
    CHECK_EQ(host(old.c, 2).second, 0xF00400u);
}

TEST(with_no_banks_start_free_mem_host_of_a_bank_surface_fails_e_aperture)
{
    Card k(V::FW_1_1);
    V &c = k.c;
    // The run filled but for its last 32 KB, $78000-$7FFFF: room, but at no bank's start.
    CHECK_EQ(mappable(c, 10, 0x100), 0);
    CHECK_EQ(mappable(c, 11, 0x10000), 0);
    CHECK_EQ(mappable(c, 12, 0x80000 - 0x10100 - 0x8000), 0);
    CHECK_EQ(mappable(c, 13, 0x1000, dp::MA_BANK), 0); // allocated, but not where it can be held
    CHECK_EQ(host(c, 13).first, dp::E_APERTURE);
    // The same size without BANK is held in that room.
    CHECK_EQ(mappable(c, 14, 0x1000), 0);
    const auto [st, a] = host(c, 14);
    CHECK_EQ(st, 0);
    CHECK_EQ(a, 0xF78000u);
    // Handles 10 and 11 freed: the run's first bank has room, and it is held at its start.
    CHECK_EQ(call(c, dp::MEM_FREE, le16(10)).status, 0);
    CHECK_EQ(call(c, dp::MEM_FREE, le16(11)).status, 0);
    const auto [st2, a2] = host(c, 13);
    CHECK_EQ(st2, 0);
    CHECK_EQ(a2, 0xF00000u);
}

// --- SCOLS, the scaled-column list (firmware 1.2; oo-2's hw/design.md, "Scaled columns"; ooe-6502 issue 185) -----

namespace
{
    constexpr uint8_t B = 0x11; ///< the destination's pixels before a case: what "left as they were" reads
    /// An entry: its first column and its columns, its height and top row, the texture column and the run T0-T1.
    struct Post
    {
        int x;
        unsigned w, h;
        int y;
        uint32_t tex;
        unsigned t0, t1;
    };
    std::vector<uint8_t> entries(std::initializer_list<Post> posts)
    {
        std::vector<uint8_t> out;
        for (const Post &p : posts)
        {
            const auto e = cat({le16(uint32_t(p.x)), le16(p.w), le16(p.h), le16(uint32_t(p.y)), le32(p.tex),
                                le16(p.t0), le16(p.t1)});
            CHECK_EQ(e.size(), size_t{V::SC_SIZE});
            out.insert(out.end(), e.begin(), e.end());
        }
        return out;
    }
    /// The view: its top left in the destination and its size.
    struct View
    {
        unsigned x, y, w, h;
    };
    /// A firmware 1.2 card with an 8 x 8 I8 destination (10) of B, a texture (11) whose byte i is $20 + i, a list
    /// (12), 16 entries' room, and a colormap (13) whose byte i is $FF - i.
    struct Cols
    {
        Card k{V::FW_1_2};
        static constexpr uint16_t DEST = 10, TEX = 11, LIST = 12, CMAP = 13;
        Cols()
        {
            CHECK_EQ(surf(k.c, DEST, 8, 8, V::FMT_I8), 0);
            std::vector<uint8_t> tex(256), cmap(256);
            for (unsigned i = 0; i < 256; ++i)
                tex[i] = uint8_t(0x20 + i), cmap[i] = uint8_t(0xFF - i);
            for (const auto &[h, bytes] : {std::pair{TEX, tex}, std::pair{LIST, std::vector<uint8_t>(256, 0)},
                                           std::pair{CMAP, cmap}})
            {
                CHECK_EQ(call(k.c, dp::MEM_ALLOC, cat({le16(h), le32(256), {0, 0}})).status, 0);
                CHECK(k.c.handle_write(h, 0, bytes));
            }
            clear();
        }
        void clear() { CHECK_EQ(call(k.c, V::FILL, words({DEST, 0, 0, 8, 8, B})).status, 0); }
        /// SCOLS's 26 bytes.
        static std::vector<uint8_t> args(uint16_t dest, uint16_t tex, uint16_t list, uint32_t first, unsigned n,
                                         View v, unsigned texels, uint8_t flags, uint8_t key, uint16_t cmap)
        {
            return cat({words({dest, tex, list}), le32(first), words({n, v.x, v.y, v.w, v.h, texels}), {flags, key},
                        le16(cmap)});
        }
        /// The list written (its bytes at the list's start), then SCOLS of it all onto the destination, N texels a
        /// column: the REPLY.
        DpCard::Event draw(std::initializer_list<Post> posts, View v, unsigned texels = 4, uint8_t flags = 0,
                           uint8_t key = 0)
        {
            const auto list = entries(posts);
            CHECK(k.c.handle_write(LIST, 0, list));
            return call(k.c, V::SCOLS,
                        args(DEST, TEX, LIST, 0, unsigned(list.size() / V::SC_SIZE), v, texels, flags, key, CMAP));
        }
        /// The same, its reply checked: every entry drawn, none skipped.
        void draws(std::initializer_list<Post> posts, View v, unsigned texels = 4, uint8_t flags = 0, uint8_t key = 0)
        {
            const auto r = draw(posts, v, texels, flags, key);
            CHECK_EQ(r.status, 0);
            REQUIRE(r.data.size() == 4u);
            CHECK_EQ(u16(r.data, 0), uint32_t(posts.size()));
            CHECK_EQ(u16(r.data, 2), 0u);
        }
        /// The destination's 64 pixels, row by row.
        std::vector<uint8_t> pixels() const { return k.c.handle_read(DEST, 0, 64); }
    };
    constexpr View WHOLE{0, 0, 8, 8};
} // namespace

TEST(scols_draws_by_the_spec)
{
    // The pixel rule: row r of a post H high shows texel floor((N r + N - 1) / H), only rows floor(T0 H / N) to
    // floor(T1 H / N) - 1 drawn, at the view's row Y + r, the same in each of its W columns; a pixel only inside the
    // view and the surface. The expected pixels are worked by hand from that rule, with N 4 and the texture's byte i
    // $20 + i unless a case says.
    Cols s;
    // A wall's whole column, 8 high from 4 texels: each texel two rows.
    s.draws({{1, 1, 8, 0, 0, 0, 4}}, WHOLE);
    CHECK(s.pixels() == std::vector<uint8_t>({
                            B, 0x20, B, B, B, B, B, B, //
                            B, 0x20, B, B, B, B, B, B, //
                            B, 0x21, B, B, B, B, B, B, //
                            B, 0x21, B, B, B, B, B, B, //
                            B, 0x22, B, B, B, B, B, B, //
                            B, 0x22, B, B, B, B, B, B, //
                            B, 0x23, B, B, B, B, B, B, //
                            B, 0x23, B, B, B, B, B, B, //
                        }));
    // A post 1 high shows texel floor(3 / 1) = 3; one 3 high texels 1, 2 and 3 (floor(3/3), floor(7/3), floor(11/3));
    // a post 2 wide and 2 high from TEX 4, texels 1 and 3 ($25, $27), in both its columns.
    s.clear();
    s.draws({{3, 1, 1, 2, 0, 0, 4}, {4, 1, 3, 0, 0, 0, 4}, {6, 2, 2, 6, 4, 0, 4}}, WHOLE);
    CHECK(s.pixels() == std::vector<uint8_t>({
                            B, B, B, B, 0x21, B, B, B,       //
                            B, B, B, B, 0x22, B, B, B,       //
                            B, B, B, 0x23, 0x23, B, B, B,    //
                            B, B, B, B, B, B, B, B,          //
                            B, B, B, B, B, B, B, B,          //
                            B, B, B, B, B, B, B, B,          //
                            B, B, B, B, B, B, 0x25, 0x25,    //
                            B, B, B, B, B, B, 0x27, 0x27,    //
                        }));
    // Taller than the surface, clipped by it (the view 640 x 480, far past it): a post 16 high at Y -4, columns -1
    // and 0, shows its rows 4-11 (texels 1, 1, 1, 1, 2, 2, 2, 2) in column 0 alone; one 4 high at column 7, 3 wide,
    // at Y 6, its rows 0 and 1 in column 7 alone.
    s.clear();
    s.draws({{-1, 2, 16, -4, 0, 0, 4}, {7, 3, 4, 6, 0, 0, 4}}, {0, 0, 640, 480});
    CHECK(s.pixels() == std::vector<uint8_t>({
                            0x21, B, B, B, B, B, B, B,    //
                            0x21, B, B, B, B, B, B, B,    //
                            0x21, B, B, B, B, B, B, B,    //
                            0x21, B, B, B, B, B, B, B,    //
                            0x22, B, B, B, B, B, B, B,    //
                            0x22, B, B, B, B, B, B, B,    //
                            0x22, B, B, B, B, B, B, 0x20, //
                            0x22, B, B, B, B, B, B, 0x21, //
                        }));
    // Clipped at each edge of a view inside the surface, (2, 2) 4 x 4: a post cut at its left (view column -1 of -1
    // and 0), its right (3 of 3-5), its top (Y -2: rows 2 and 3, TEX 8) and its bottom (Y 2: rows 0 and 1, TEX 12).
    s.clear();
    s.draws({{-1, 2, 4, 0, 0, 0, 4}, {3, 3, 4, 0, 4, 0, 4}, {1, 1, 4, -2, 8, 0, 4}, {2, 1, 4, 2, 12, 0, 4}},
            {2, 2, 4, 4});
    CHECK(s.pixels() == std::vector<uint8_t>({
                            B, B, B, B, B, B, B, B,             //
                            B, B, B, B, B, B, B, B,             //
                            B, B, 0x20, 0x2A, B, 0x24, B, B,    //
                            B, B, 0x21, 0x2B, B, 0x25, B, B,    //
                            B, B, 0x22, B, 0x2C, 0x26, B, B,    //
                            B, B, 0x23, B, 0x2D, 0x27, B, B,    //
                            B, B, B, B, B, B, B, B,             //
                            B, B, B, B, B, B, B, B,             //
                        }));
    // A part of the texture, T0-T1: 1-3 of a post 8 high is its rows 2-5 (texels 1, 1, 2, 2); 2-4 of one 2 high its
    // row 1 alone (texel 3); 1-3 of one 4 high at Y 4 from TEX 16 its rows 1 and 2 ($31, $32). The rest as they were.
    s.clear();
    s.draws({{2, 1, 8, 0, 0, 1, 3}, {5, 1, 2, 0, 0, 2, 4}, {7, 1, 4, 4, 16, 1, 3}}, WHOLE);
    CHECK(s.pixels() == std::vector<uint8_t>({
                            B, B, B, B, B, B, B, B,       //
                            B, B, B, B, B, 0x23, B, B,    //
                            B, B, 0x21, B, B, B, B, B,    //
                            B, B, 0x21, B, B, B, B, B,    //
                            B, B, 0x22, B, B, B, B, B,    //
                            B, B, 0x22, B, B, B, B, 0x31, //
                            B, B, B, B, B, B, B, 0x32,    //
                            B, B, B, B, B, B, B, B,       //
                        }));
    // KEY and CMAP, each on and off (the colormap's byte i is $FF - i): KEY $21 alone leaves texel $21 out, the
    // colormap named but not used; CMAP alone maps every texel, the key $21 given but not used; both, the key $22
    // taken before the colormap (so texel $22 is left out, and a mapped $DD isn't).
    s.clear();
    s.draws({{0, 1, 4, 0, 0, 0, 4}}, WHOLE, 4, V::SC_KEY, 0x21);
    s.draws({{1, 1, 4, 0, 0, 0, 4}}, WHOLE, 4, V::SC_CMAP, 0x21);
    s.draws({{2, 1, 4, 0, 0, 0, 4}}, WHOLE, 4, V::SC_KEY | V::SC_CMAP, 0x22);
    CHECK(s.pixels() == std::vector<uint8_t>({
                            0x20, 0xDF, 0xDF, B, B, B, B, B, //
                            B, 0xDE, 0xDE, B, B, B, B, B,    //
                            0x22, 0xDD, B, B, B, B, B, B,    //
                            0x23, 0xDC, 0xDC, B, B, B, B, B, //
                            B, B, B, B, B, B, B, B,          //
                            B, B, B, B, B, B, B, B,          //
                            B, B, B, B, B, B, B, B,          //
                            B, B, B, B, B, B, B, B,          //
                        }));
}

TEST(scols_skips_a_bad_entry_and_refuses_bad_arguments)
{
    Cols s;
    auto mem = [&s] { return std::vector<uint8_t>(s.k.c.memory(), s.k.c.memory() + s.k.c.memory_size()); };
    // Good and bad entries mixed: one past the texture's end (TEX 253 + T1 4 over its 256 bytes), T0 over T1, and T1
    // over N are skipped, the rest drawn; W 0, wholly outside the view and T0 equal to T1 draw nothing and count as
    // drawn; the last byte of the texture (TEX 252 + 4) is in it. Nothing else in card memory changes.
    const std::initializer_list<Post> mixed = {{0, 1, 4, 0, 0, 0, 4},   {1, 1, 4, 0, 253, 0, 4}, {2, 1, 4, 0, 0, 3, 2},
                                               {3, 1, 4, 0, 0, 0, 5},   {4, 1, 4, 0, 252, 0, 4}, {5, 0, 4, 0, 0, 0, 4},
                                               {40, 1, 4, 0, 0, 0, 4}, {6, 1, 4, 0, 0, 2, 2}};
    auto want = mem();
    const uint32_t dest = s.k.c.handle(Cols::DEST)->addr;
    for (unsigned r = 0; r < 4; ++r)
    {
        want[dest + r * 8 + 0] = uint8_t(0x20 + r);
        want[dest + r * 8 + 4] = uint8_t(0x1C + r); // the texture's bytes 252-255
    }
    const auto list = entries(mixed);
    CHECK(s.k.c.handle_write(Cols::LIST, 0, list));
    std::copy(list.begin(), list.end(), want.begin() + s.k.c.handle(Cols::LIST)->addr);
    const auto r = call(s.k.c, V::SCOLS, Cols::args(Cols::DEST, Cols::TEX, Cols::LIST, 0, 8, WHOLE, 4, 0, 0, 0));
    CHECK_EQ(r.status, 0);
    REQUIRE(r.data.size() == 4u);
    CHECK_EQ(u16(r.data, 0), 5u); // drawn
    CHECK_EQ(u16(r.data, 2), 3u); // skipped
    CHECK(mem() == want);

    // Each refusal in turn, the same list (whose good entries would draw): its error, and card memory unchanged.
    CHECK_EQ(surf(s.k.c, 20, 8, 8, V::FMT_I4), 0);
    s.clear();
    const auto before = mem();
    struct Refused
    {
        const char *what;
        std::vector<uint8_t> args;
        uint8_t status;
    };
    using C = Cols;
    const std::vector<Refused> cases = {
        {"an I4 destination", C::args(20, C::TEX, C::LIST, 0, 8, WHOLE, 4, 0, 0, 0), V::E_FORMAT},
        {"a plain handle as the destination", C::args(C::TEX, C::TEX, C::LIST, 0, 8, WHOLE, 4, 0, 0, 0), V::E_FORMAT},
        {"no destination", C::args(99, C::TEX, C::LIST, 0, 8, WHOLE, 4, 0, 0, 0), dp::E_HANDLE},
        {"no texture", C::args(C::DEST, 99, C::LIST, 0, 8, WHOLE, 4, 0, 0, 0), dp::E_HANDLE},
        {"no list", C::args(C::DEST, C::TEX, 99, 0, 8, WHOLE, 4, 0, 0, 0), dp::E_HANDLE},
        {"no colormap, with CMAP", C::args(C::DEST, C::TEX, C::LIST, 0, 8, WHOLE, 4, V::SC_CMAP, 0, 99), dp::E_HANDLE},
        {"17 entries in a list of 16", C::args(C::DEST, C::TEX, C::LIST, 0, 17, WHOLE, 4, 0, 0, 0), dp::E_RANGE},
        {"16 entries from the second", C::args(C::DEST, C::TEX, C::LIST, 16, 16, WHOLE, 4, 0, 0, 0), dp::E_RANGE},
        {"N 0", C::args(C::DEST, C::TEX, C::LIST, 0, 8, WHOLE, 0, 0, 0, 0), dp::E_PARAM},
        {"N 257", C::args(C::DEST, C::TEX, C::LIST, 0, 8, WHOLE, 257, 0, 0, 0), dp::E_PARAM},
        {"a reserved flag", C::args(C::DEST, C::TEX, C::LIST, 0, 8, WHOLE, 4, 0x04, 0, 0), dp::E_PARAM},
    };
    for (const Refused &c : cases)
    {
        const auto e = call(s.k.c, V::SCOLS, c.args);
        CHECK_EQ(e.status, c.status);
        CHECK(e.data.empty());
        const bool same = mem() == before;
        CHECK(same);
        if (e.status != c.status || !same)
            std::printf("  refused: %s\n", c.what);
    }
    // A card without the feature (firmware 1.1): SCOLS is a command it doesn't know.
    Card old(V::FW_1_1);
    CHECK_EQ(old.c.peek(dp::FEATURES + 3) & V::F3_SCOLS, 0);
    CHECK_EQ(call(old.c, V::SCOLS, Cols::args(1, 2, 3, 0, 1, WHOLE, 4, 0, 0, 0)).status, dp::E_UNKNOWN);
}

// --- the text cursor and the mouse pointer (oo-2's hw/design.md, "The text cursor" and "The mouse pointer";
// ooe-6502 issues 40 and 45) -----------------------------------------------------------------------------------

namespace
{
    /// The cursor's registers, all of them written.
    void cursor(V &c, uint8_t ctl, uint16_t x, uint16_t y, uint8_t top, uint8_t bottom, uint8_t blink = 0,
                uint8_t colour = 0)
    {
        c.write(V::CURCTL, ctl);
        c.write(V::CURBLINK, blink);
        c.write(V::CURTOP, top);
        c.write(V::CURBOT, bottom);
        reg16(c, V::CURX, x);
        reg16(c, V::CURY, y);
        c.write(V::CURCOL, colour);
    }
    /// The pointer shown, its hotspot at (x, y), its shape `img`.
    void pointer(V &c, uint16_t x, uint16_t y, uint16_t img = 0, uint8_t hot_x = 0, uint8_t hot_y = 0)
    {
        c.write(V::PTRCTL, V::PTR_SHOW);
        reg16(c, V::PTRX, x);
        reg16(c, V::PTRY, y);
        c.write(V::PTRHOTX, hot_x);
        c.write(V::PTRHOTY, hot_y);
        reg16(c, V::PTRIMG, img);
    }
    /// Lines `from` to `to` of cell (col, row) of 8-wide cells, at (x0, y0), are glyph 2's with its colours
    /// swapped: red where row r's pixel r mod 8 is, white elsewhere.
    bool swapped_lines(const TextShown &t, unsigned x0, unsigned y0, unsigned from, unsigned to)
    {
        for (unsigned y = from; y <= to; ++y)
            for (unsigned x = 0; x < t.cw; ++x)
                if (t.pixel(x0 + x, y0 + y) != (x == y % t.cw ? RED : WHITE))
                    return false;
        return true;
    }
    /// Every pixel of lines `from` to `to` of a cell at (x0, y0), `w` wide, is `colour`.
    bool lines_are(const TextShown &t, unsigned x0, unsigned y0, unsigned w, unsigned from, unsigned to,
                   uint32_t colour)
    {
        for (unsigned y = from; y <= to; ++y)
            for (unsigned x = 0; x < w; ++x)
                if (t.pixel(x0 + x, y0 + y) != colour)
                    return false;
        return true;
    }
} // namespace

TEST(the_cursor_draws_at_its_cell_a_block_or_an_underline_in_swapped_or_its_own_colours)
{
    // 8 x 16: cell (3, 2) is glyph 2, white on red.
    TextShown t(V::TEXT80, 8, 16, 80, 30);
    t.cell(3, 2, 2);
    t.show();
    CHECK(t.diag_at(24, 32)); // no cursor: the cell as it is
    cursor(t.c, V::CUR_SHOW, 3, 2, 0, 15); // a block, the cell's colours swapped
    t.show();
    CHECK(swapped_lines(t, 24, 32, 0, 15));
    CHECK_EQ(t.pixel(32, 32), BLACK); // the next cell untouched
    cursor(t.c, V::CUR_SHOW, 3, 2, 14, 15); // an underline
    t.show();
    for (unsigned y = 0; y < 14; ++y)
        for (unsigned x = 0; x < 8; ++x)
            CHECK_EQ(t.pixel(24 + x, 32 + y), x == y % 8 ? WHITE : RED);
    CHECK(swapped_lines(t, 24, 32, 14, 15));
    cursor(t.c, V::CUR_SHOW | V::CUR_OWNCOL, 3, 2, 14, 15, 0, 3); // its own colour: entry 3, blue
    t.show();
    CHECK(lines_are(t, 24, 32, 8, 14, 15, BLUE));
    CHECK_EQ(t.pixel(24, 32), WHITE);
    cursor(t.c, V::CUR_SHOW, 3, 2, 15, 14); // CURTOP past CURBOT: nothing
    t.show();
    CHECK(t.diag_at(24, 32));
    // A smaller cell, 8 x 8: its underline is lines 6-7, and one of 14-15 left set is past the cell: nothing.
    TextShown s(V::TEXT80, 8, 8, 80, 60);
    s.shape(8, 8, 0, 0);
    s.cell(5, 40, 2);
    cursor(s.c, V::CUR_SHOW, 5, 40, 6, 7);
    s.show();
    CHECK(swapped_lines(s, 40, 320, 6, 7));
    CHECK_EQ(s.pixel(41, 321), WHITE);
    cursor(s.c, V::CUR_SHOW, 5, 40, 14, 15);
    s.show();
    CHECK(s.diag_at(40, 320));
    CHECK_EQ(s.pixel(40, 328), BLACK); // not into the cell below
    // Text 40: the cursor covers the cell's shown width, doubled.
    TextShown w(V::TEXT40, 8, 16, 40, 30);
    cursor(w.c, V::CUR_SHOW | V::CUR_OWNCOL, 39, 29, 0, 15, 0, 1);
    w.show();
    CHECK(lines_are(w, 624, 464, 16, 0, 15, WHITE));
    CHECK_EQ(w.pixel(623, 464), BLACK);
}

TEST(the_cursor_follows_a_scroll_and_isnt_drawn_off_the_layer)
{
    // 6 x 11, 106 x 43 covering 636 x 473; the cursor a block of white on cell (0, 0), which is transparent.
    TextShown t(V::TEXT80, 6, 11, 106, 43);
    t.shape(6, 11, 0, 0);
    cursor(t.c, V::CUR_SHOW | V::CUR_OWNCOL, 0, 0, 0, 10, 0, 1);
    t.show();
    CHECK(lines_are(t, 0, 0, 6, 0, 10, WHITE));
    CHECK_EQ(t.pixel(6, 0), BLACK);
    // A row up and a column left: the cell, and its cursor, at the bottom right, above and left of the border.
    reg16(t.c, layer(V::LAYER0, V::VSCROLL), 11);
    reg16(t.c, layer(V::LAYER0, V::HSCROLL), 6);
    t.show();
    CHECK(lines_are(t, 630, 462, 6, 0, 10, WHITE));
    CHECK_EQ(t.pixel(0, 0), BLACK);
    CHECK_EQ(t.pixel(636, 462), BLUE);
    // A scroll that isn't a whole cell: the cursor moves with its cell, a pixel at a time, cut at the top.
    reg16(t.c, layer(V::LAYER0, V::VSCROLL), 5);
    reg16(t.c, layer(V::LAYER0, V::HSCROLL), 0);
    t.show();
    CHECK(lines_are(t, 0, 0, 6, 0, 5, WHITE));
    CHECK_EQ(t.pixel(0, 6), BLACK);
    CHECK(lines_are(t, 0, 468, 6, 0, 4, WHITE)); // its first 5 lines, wrapped round to the bottom row
    CHECK_EQ(t.pixel(0, 473), BLUE);
    // The last column: the cursor ends where its cell does, never into the border.
    reg16(t.c, layer(V::LAYER0, V::VSCROLL), 0);
    reg16(t.c, V::CURX, 105);
    t.show();
    CHECK(lines_are(t, 630, 0, 6, 0, 10, WHITE));
    CHECK_EQ(t.pixel(636, 0), BLUE);
    // Outside the layer (column 106, row 43): not drawn, no wrap and no clamp; the registers keep their values.
    for (auto [x, y] : {std::pair<uint16_t, uint16_t>{106, 0}, {0, 43}, {0xFFFF, 0xFFFF}})
    {
        reg16(t.c, V::CURX, x);
        reg16(t.c, V::CURY, y);
        t.show();
        CHECK_EQ(t.pixel(0, 0), BLACK);
        CHECK_EQ(t.pixel(0, 11), BLACK);
        CHECK_EQ(t.pixel(630, 0), BLACK);
        CHECK_EQ(t.pixel(636, 0), BLUE);
        CHECK_EQ(t.c.peek(V::CURX) | t.c.peek(V::CURX + 1) << 8, x);
    }
    // A layer that isn't shown: no cursor (layer 1 named, layer 0 holds the cell).
    cursor(t.c, V::CUR_SHOW | V::CUR_L1 | V::CUR_OWNCOL, 0, 0, 0, 10, 0, 1);
    t.show();
    CHECK_EQ(t.pixel(0, 0), BLACK);
}

TEST(the_cursor_blinks_at_its_rate_and_a_write_restarts_it_shown)
{
    TextShown t(V::TEXT80, 8, 16, 80, 30);
    // A half-period of 3 frames: shown for the frames counted 0-2 from the write, hidden 3-5, shown from 6.
    cursor(t.c, V::CUR_SHOW | V::CUR_OWNCOL, 0, 0, 0, 15, 3, 1);
    vblank(t.c); // the latch: the next frame is the blink's 0
    std::vector<bool> shown;
    for (unsigned f = 0; f < 8; ++f)
    {
        vblank(t.c);
        shown.push_back(t.pixel(0, 0) == WHITE);
    }
    CHECK(shown == std::vector<bool>({true, true, true, false, false, false, true, true}));
    // Hidden at frame 3; a write of CURX (the same column) starts it again, shown, from the frame that takes it.
    vblank(t.c); // frame 8 drawn
    vblank(t.c); // frame 9: hidden
    CHECK_EQ(t.pixel(0, 0), BLACK);
    reg16(t.c, V::CURX, 0);
    vblank(t.c); // frame 10 drawn, hidden; the latch restarts the count
    CHECK_EQ(t.pixel(0, 0), BLACK);
    vblank(t.c);
    CHECK_EQ(t.pixel(0, 0), WHITE); // without the write it would be frame 11's: hidden
    // Steady: CURBLINK 0. SHOW clear hides it whatever the blink.
    t.c.write(V::CURBLINK, 0);
    for (unsigned f = 0; f < 6; ++f)
    {
        vblank(t.c);
        CHECK_EQ(t.pixel(0, 0), WHITE);
    }
    t.c.write(V::CURCTL, V::CUR_OWNCOL);
    t.show();
    CHECK_EQ(t.pixel(0, 0), BLACK);
}

TEST(the_pointer_shows_the_default_arrow_at_its_place_over_everything)
{
    Painted k;
    V &c = k.c;
    c.write(V::CTRL, V::DISPLAY); // no layers: the border (entry 3, blue) everywhere
    pointer(c, 100, 50, 0, 5, 5); // PTRIMG 0: the arrow's own hotspot (0, 0); PTRHOTX and PTRHOTY ignored
    k.show();
    const uint32_t K = raster::rgba(0x000), W = raster::rgba(0xFFF);
    CHECK_EQ(at(c, 100, 50), K); // the hotspot, the arrow's top left
    CHECK_EQ(at(c, 101, 50), BLUE);
    CHECK_EQ(at(c, 101, 52), W);
    CHECK_EQ(at(c, 107, 57), K);
    CHECK_EQ(at(c, 106, 57), W);
    CHECK_EQ(at(c, 104, 62), K);
    CHECK_EQ(at(c, 99, 50), BLUE);
    CHECK_EQ(at(c, 100, 65), BLUE); // row 15 is clear
    // Its colours are the card's own: a palette whose entries are all black still shows it.
    CHECK(c.handle_write(1, 0, std::vector<uint8_t>(512, 0)));
    k.show();
    CHECK_EQ(at(c, 101, 52), W);
    // A new screen mode keeps the registers: the same place in 800 x 600's pixels.
    reg16(c, V::SCREEN, 1);
    k.show();
    CHECK_EQ(c.frame_width(), 800u);
    CHECK_EQ(at(c, 101, 52), W);
    CHECK_EQ(c.peek(V::PTRX), 100);
    reg16(c, V::SCREEN, 0);
    // SHOW clear, or the display off: no pointer.
    c.write(V::PTRCTL, 0);
    k.show();
    CHECK_EQ(at(c, 101, 52), BLACK);
    c.write(V::PTRCTL, V::PTR_SHOW);
    c.write(V::CTRL, 0);
    k.show();
    CHECK_EQ(at(c, 101, 52), BLACK);
}

TEST(a_loaded_i8_shape_draws_at_its_hotspot_clipped_at_every_edge)
{
    Painted k;
    V &c = k.c;
    c.write(V::CTRL, V::DISPLAY);
    // A 4 x 3 I8 shape of entry 4 (green), its top left pixel clear and its bottom right red (2); hotspot (1, 1).
    CHECK_EQ(surf(c, 20, 4, 3, V::FMT_I8), 0);
    CHECK(c.handle_write(20, 0, {0, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 2}));
    pointer(c, 300, 200, 20, 1, 1);
    k.show();
    CHECK(!k.surfbad());
    CHECK_EQ(at(c, 299, 199), BLUE); // clear
    CHECK_EQ(at(c, 300, 199), GREEN);
    CHECK_EQ(at(c, 300, 200), GREEN);
    CHECK_EQ(at(c, 302, 201), RED);
    CHECK_EQ(at(c, 303, 200), BLUE);
    // The bottom right: the hotspot on the last pixel, what falls off not drawn, nothing wrapped.
    pointer(c, 639, 479, 20, 1, 1);
    k.show();
    CHECK_EQ(at(c, 639, 479), GREEN);
    CHECK_EQ(at(c, 638, 478), BLUE);
    CHECK_EQ(at(c, 0, 479), BLUE);
    CHECK_EQ(at(c, 639, 0), BLUE);
    // The top left: the hotspot reaches the first pixel, the shape's clear corner cut off.
    pointer(c, 0, 0, 20, 1, 1);
    k.show();
    CHECK_EQ(at(c, 0, 0), GREEN);
    CHECK_EQ(at(c, 2, 1), RED);
    // Past the screen: nothing.
    pointer(c, 645, 100, 20, 1, 1);
    k.show();
    CHECK_EQ(at(c, 639, 100), BLUE);
}

TEST(the_pointer_is_in_front_of_a_sprite)
{
    Sprites k;
    V &c = k.c;
    c.write(V::SPRCTL, V::SPR_FULL);
    k.sprite(0, 100, 50); // 8 x 8 of entry 1, white, at depth 3, full resolution
    pointer(c, 100, 50);
    k.show();
    CHECK_EQ(at(c, 100, 50), raster::rgba(0x000)); // the arrow's outline over the sprite
    CHECK_EQ(at(c, 101, 50), WHITE);              // its clear pixel: the sprite shows
    CHECK_EQ(at(c, 100, 57), raster::rgba(0x000));
}

TEST(a_shape_the_pointer_cant_show_gives_the_default_arrow_and_surfbad)
{
    Painted k;
    V &c = k.c;
    c.write(V::CTRL, V::DISPLAY);
    k.plain(21, 64);                                    // a plain handle
    CHECK_EQ(surf(c, 22, 8, 8, V::FMT_I1), 0);          // I1
    CHECK_EQ(surf(c, 23, 65, 4, V::FMT_I8), 0);         // over 64 wide
    for (uint16_t img : {uint16_t{99}, uint16_t{21}, uint16_t{22}, uint16_t{23}})
    {
        pointer(c, 100, 50, img, 4, 4);
        k.show();
        CHECK(k.surfbad());
        CHECK_EQ(at(c, 100, 50), raster::rgba(0x000)); // the arrow, at its own hotspot
        CHECK_EQ(at(c, 101, 52), raster::rgba(0xFFF));
    }
    reg16(c, V::PTRIMG, 0); // back to the default: nothing wrong
    k.show();
    CHECK(!k.surfbad());
}

TEST(the_cursor_and_pointer_registers_read_as_written_latch_at_the_vertical_blank_and_reset_to_0)
{
    TextShown t(V::TEXT80, 8, 16, 80, 30);
    cursor(t.c, V::CUR_SHOW | V::CUR_OWNCOL, 0, 0, 0, 15, 0, 1);
    pointer(t.c, 300, 300);
    t.show();
    CHECK_EQ(t.pixel(0, 0), WHITE);
    CHECK_EQ(t.pixel(301, 302), WHITE); // the arrow's inside
    // Each reads its value at once; the picture takes it at the next vertical blank.
    reg16(t.c, V::CURY, 1);
    reg16(t.c, V::PTRX, 320);
    CHECK_EQ(t.c.peek(V::CURY), 1);
    CHECK_EQ(t.c.peek(V::PTRX) | t.c.peek(V::PTRX + 1) << 8, 320);
    t.c.advance_to(t.c.now() + V::DOT.time_of(800 * 100)); // into the frame
    vblank(t.c); // this frame was drawn before the latch
    CHECK_EQ(t.pixel(0, 0), WHITE);
    CHECK_EQ(t.pixel(301, 302), WHITE);
    vblank(t.c); // drawn with the latched registers
    CHECK_EQ(t.pixel(0, 0), BLACK);
    CHECK_EQ(t.pixel(0, 16), WHITE);
    CHECK_EQ(t.pixel(301, 302), BLACK);
    CHECK_EQ(t.pixel(321, 302), WHITE);
    // Reserved bits read 0; /RESET clears them all: hidden.
    t.c.write(V::CURCTL, 0xFF);
    t.c.write(V::PTRCTL, 0xFF);
    t.c.write(V::PTRPAL, 0xFF);
    CHECK_EQ(t.c.peek(V::CURCTL), 0x07);
    CHECK_EQ(t.c.peek(V::PTRCTL), 0x01);
    CHECK_EQ(t.c.peek(V::PTRPAL), 0x0F);
    t.c.write(dp::CTRL, dp::CTRL_RESET);
    for (uint32_t r = V::PTRCTL; r <= V::PTRIMG + 1; ++r)
        CHECK_EQ(t.c.peek(r), 0);
    for (uint32_t r = V::CURCTL; r <= V::CURCOL; ++r)
        CHECK_EQ(t.c.peek(r), 0);
}

// --- on the machine ------------------------------------------------------------------------------------------

namespace
{
    struct Board
    {
        std::unique_ptr<Machine> m;
        V *video{nullptr};
        Board()
        {
            std::string error;
            m = Machine::load(MACHINE, {}, error);
            if (!m)
                std::printf("  %s\n", error.c_str());
            else
            {
                video = m->find<V>();
                m->bus().reset();
                m->bus().write_cycle(0xF8D000 + Oo2Bridge::BOOTCTL, 0, BusCycle::STATUS_VDA);
            }
        }
        Decoder &bus() { return m->bus(); }
        uint64_t read_cycles(uint32_t addr, uint8_t *value = nullptr)
        {
            const uint64_t t0 = bus().now();
            const uint8_t v = bus().read_cycle(addr, BusCycle::STATUS_VDA);
            if (value)
                *value = v;
            return bus().now() - t0;
        }
        uint64_t write_cycles(uint32_t addr, uint8_t data)
        {
            const uint64_t t0 = bus().now();
            bus().write_cycle(addr, data, BusCycle::STATUS_VDA);
            return bus().now() - t0;
        }
        void reg(uint32_t at, uint32_t v, unsigned bytes)
        {
            for (unsigned i = 0; i < bytes; ++i)
                write_cycles(0xF88000 + at + i, uint8_t(v >> (8 * i)));
        }
        /// Channel 3 memory to memory, the CPU's read of bank 1 after it: its cycles.
        uint64_t copy(uint32_t from, uint8_t aspace, uint32_t to, uint8_t dspace, uint16_t count)
        {
            const uint32_t c = 3 * DmaController::BLOCK_SIZE;
            reg(c + DmaController::ADDR, from, 3);
            reg(c + DmaController::ASPACE, aspace, 1);
            reg(c + DmaController::DEST, to, 3);
            reg(c + DmaController::DSPACE, dspace, 1);
            reg(c + DmaController::COUNT, count, 2);
            reg(c + DmaController::MODE, DmaController::MEM_TO_MEM | DmaController::BLOCK, 1);
            reg(c + DmaController::CARD, DmaController::CARD_NONE, 1);
            reg(DmaController::CONTROL, 0x71, 1);
            reg(c + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ, 1);
            return read_cycles(0x010100);
        }
    };
} // namespace

TEST(the_aperture_on_the_bus_a_read_one_wait_state_a_write_none)
{
    Board b;
    REQUIRE(b.video != nullptr);
    for (unsigned i = 0; i < 16; ++i)
        b.video->memory()[0x7FFF0 + i] = uint8_t(0xC0 + i);
    uint8_t v = 0;
    CHECK_EQ(b.read_cycles(0xF7FFF0, &v), 2u); // the run's last bytes, at the aperture's top
    CHECK_EQ(v, 0xC0);
    CHECK_EQ(b.write_cycles(0xF00005, 0x77), 1u);
    CHECK_EQ(b.video->memory()[5], 0x77);
    CHECK_EQ(b.bus().peek_physical(0xF00005), 0x77);
    // DMA: from the aperture, a wait state a read (2 + 1 cycles a byte); to it, none (2).
    CHECK_EQ(b.copy(0xF7FFF0, 0, 0x020000, 0, 16), 1u + 1u + 48u);
    for (unsigned i = 0; i < 16; ++i)
        CHECK_EQ(b.bus().peek_physical(0x020000 + i), 0xC0 + i);
    CHECK_EQ(b.copy(0x020000, 0, 0xF00100, 0, 16), 1u + 1u + 32u);
    CHECK_EQ(b.video->memory()[0x10F], 0xCF);
    // A MEM_HOST address is where the host reads the handle.
    REQUIRE(up(*b.video));
    CHECK_EQ(call(*b.video, V::SURF_ALLOC, cat({words({1, 16, 2}), {V::FMT_I8, dp::MA_MAPPABLE}})).status, 0);
    const auto host = call(*b.video, dp::MEM_HOST, le16(1));
    REQUIRE(host.data.size() == 7u);
    const uint32_t at = host.data[0] | host.data[1] << 8 | host.data[2] << 16;
    CHECK(b.video->handle_write(1, 17, {0x99}));
    CHECK_EQ(b.bus().peek_long(at + 17), 0x99);
}

TEST(the_machine_lines)
{
    std::string error;
    const std::string oo2 = "cpu w65c816s\nnorthbridge oo2\nram 000000-1FFFFF\n";
    // An aperture with no card is inert: no card answers, a read $FF.
    auto bare = Machine::build(oo2 + "aperture F00000-F7FFFF\n", "v.machine", {}, error);
    REQUIRE(bare != nullptr);
    CHECK_EQ(bare->bus().peek_physical(0xF00000), 0xFF);
    CHECK(Machine::build(oo2 + "aperture F00000-F0FFFF\n", "v.machine", {}, error) == nullptr);
    CHECK_EQ(error, std::string("v.machine:4: aperture: want 512 KB at F00000-F7FFFF"));
    CHECK(Machine::build(oo2 + "aperture F00000-F7FFFF video=nope\n", "v.machine", {}, error) == nullptr);
    CHECK(error.find("video=NAME must name a dpvideo") != std::string::npos);
    auto named = Machine::build(oo2 + "dpvideo 9000-9FFF space=io name=v irq drq\naperture F00000-F7FFFF video=v\n",
                                "v.machine", {}, error);
    REQUIRE(named != nullptr);
    named->find<V>()->memory()[3] = 0x42;
    CHECK_EQ(named->bus().peek_physical(0xF00003), 0x42);
    // fw=: 1.1 the firmware with bitmap 256's WIDE, 1.0 the one before, 1.2 SCOLS (kit oo2/0.18); nothing else.
    auto fw11 = Machine::build(oo2 + "dpvideo 9000-9FFF space=io fw=1.1\n", "v.machine", {}, error);
    REQUIRE(fw11 != nullptr);
    CHECK_EQ(fw11->find<V>()->peek(dp::FEATURES + 2) & V::F_WIDE256, V::F_WIDE256);
    auto fw10 = Machine::build(oo2 + "dpvideo 9000-9FFF space=io fw=1.0\n", "v.machine", {}, error);
    REQUIRE(fw10 != nullptr);
    CHECK_EQ(fw10->find<V>()->peek(dp::FWVER + 1), 0);
    CHECK(Machine::build(oo2 + "dpvideo 9000-9FFF space=io fw=1.3\n", "v.machine", {}, error) == nullptr);
    CHECK(error.find("dpvideo: fw= wants 1.0, 1.1 or 1.2") != std::string::npos);
    CHECK(Machine::build(oo2 + "dpvideo 9000-907F space=io\n", "v.machine", {}, error) == nullptr);
    CHECK(error.find("dpvideo: want a module's 4 KB block") != std::string::npos);
    CHECK(Machine::build(oo2 + "dpvideo 9000-9FFF space=io\ndpvideo A000-AFFF space=io\n", "v.machine", {}, error) ==
          nullptr);
    // The OO-1's lines as they were: its message word for word, and video= no option of its.
    const std::string oo1 = "cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n";
    CHECK(Machine::build(oo1 + "video 480-4FF space=io\naperture E00000-E07FFF\n", "v.machine", {}, error) == nullptr);
    CHECK(error.find("aperture: want 64 KB at E00000-E0FFFF") != std::string::npos);
    CHECK(Machine::build(oo1 + "video 480-4FF space=io\naperture E00000-E0FFFF video=video\n", "v.machine", {},
                         error) == nullptr);
    CHECK(error.find("unknown option 'video'") != std::string::npos);
    CHECK(Machine::build(oo1 + "ram 100000-10FFFF video=x\n", "v.machine", {}, error) == nullptr);
    CHECK(error.find("unknown option 'video'") != std::string::npos);
    CHECK(Machine::build(oo1 + "dpvideo 9000-9FFF space=io\n", "v.machine", {}, error) == nullptr);
}

TEST(the_session_serves_its_frames_and_keeps_its_firmware_through_a_power_cycle)
{
    ooe::test_api::Rig rig;
    REQUIRE(rig.load(MACHINE));
    auto &session = rig.session();
    REQUIRE(session.dp_video() != nullptr);
    CHECK(session.video() == nullptr);
    CHECK(session.has_video());
    CHECK(rig.wait_for("ready\r\n", ms(600)));
    CHECK(session.video_frames() > 0);
    CHECK(session.video_frame() == session.dp_video()->frame());
    CHECK(rig.dp_card(9) == session.dp_video());
    CHECK(rig.dp_card(8) == nullptr); // the DMA controller isn't a protocol card
    // The protocol through the test API: a surface, its bytes, and the events.
    CHECK(rig.dp_command(9, V::SURF_ALLOC, 5, cat({words({40, 2, 2}), {V::FMT_I8, 0}})));
    auto ev = rig.dp_events(9);
    REQUIRE(ev.size() == 1u);
    CHECK_EQ(ev[0].tag, 5);
    CHECK_EQ(ev[0].status, 0);
    CHECK(rig.dp_write(9, 40, 1, {0xAA, 0xBB}));
    CHECK(rig.dp_read(9, 40, 1, 2) == std::vector<uint8_t>({0xAA, 0xBB}));
    CHECK(rig.dp_send(9, {V::FILL, 12, 6, 0, 40, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0x5C, 0}));
    CHECK_EQ(rig.dp_events(9).size(), 1u);
    CHECK(rig.dp_read(9, 40, 0, 1) == std::vector<uint8_t>({0x5C}));
    CHECK(!rig.dp_write(9, 41, 0, {1}));
    CHECK(!rig.dp_send(3, {0, 0, 1, 0}));
    CHECK(rig.dp_read(9, 40, 255, 2).empty()); // past it (its 256 bytes)
    // The firmware's slots are the card's flash: a power cycle keeps them.
    DpCard::Firmware fw = session.dp_video()->firmware();
    fw.slots[1].state = DpCard::SLOT_GOOD;
    fw.slots[1].major = 2;
    fw.slots[1].build = 9;
    fw.boot = 1;
    session.dp_video()->set_firmware(fw);
    std::string error;
    rig.take_output();
    REQUIRE(session.power_cycle(error));
    REQUIRE(session.dp_video() != nullptr);
    const DpCard::Firmware after = session.dp_video()->firmware();
    CHECK_EQ(after.boot, 1);
    CHECK_EQ(after.slots[1].state, DpCard::SLOT_GOOD);
    CHECK_EQ(after.slots[1].major, 2);
    CHECK_EQ(after.slots[1].build, 9);
    CHECK(rig.wait_for("ready\r\n", ms(600)));
    CHECK_EQ(session.dp_video()->running_slot(), 1); // the slot marked to boot came up
    CHECK_EQ(session.dp_video()->peek(dp::FWVER), 2);
}

int main() { return run_all(); }
