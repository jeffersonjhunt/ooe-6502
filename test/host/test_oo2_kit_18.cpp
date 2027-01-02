/**
 * @file test_oo2_kit_18.cpp
 * @brief The OO-2's kit oo2/0.18: the video card's firmware 1.2 (SCOLS) and the sound card's 1.1 (long samples), both
 * cards with 32 MB of card memory (ooe-6502 issue 185).
 * @copyright Copyright (c) 2027 Jefferson J. Hunt (MIT)
 *
 * oo2/0.18 is oo-2's machine file with `dpvideo ... fw=1.2 mem=32` and `dpsound ... fw=1.1 mem=32`, the rest
 * oo2/0.17's, and ROM BIOS 0.18, as oo-2's tools/make_kit.py wrote them (oo-2's hw/bios.md, decision 48: the
 * diagnostics' sound self-test names its store without a size). The cards' spec is oo-2's hw/design.md (pull requests
 * 79 and 80): "The card's firmware versions" (video and sound), "Scaled columns", "Long samples", "Managing card
 * memory". The kits before it (oo2/0.1 to oo2/0.17) are frozen and their suites unchanged. SCOLS's drawing is
 * test_dpvideo's, the long samples' test_dpsound's.
 *
 * - kit_18_identity_and_features: on the kit, each card's DP_FWVER, DP_FEATURES bytes 2 and 3 and DP_MEMSIZE as the
 *   spec's tables give them. Guards the kit's cards reporting a version, feature bits or a size that send a program
 *   down the wrong path.
 * - the_cards_reach_32_mb: on each card as the kit's lines make it, a handle placed past 8 MB (past 24 MB), a pattern
 *   written there and read back by each path: MEM_WRITE and MEM_READ through DP_DATA by the CPU, the same by a DMA
 *   grant, and on video the aperture (a mappable handle made past 8 MB, then given to the host by MEM_HOST, which
 *   moves it into the aperture's run); the sound card, which has no MEM_READ, reads back by CHECKSUM. Each write is
 *   checked in card memory at the handle's own address, so a wrap at 8 MB can't pass by reading back what it wrote.
 *   Guards a handle, MEM_WRITE, MEM_READ, a DMA transfer or the aperture's mapping past 8 MB wrapping or failing.
 *   MEM_INFO's free figures are not checked (incidental).
 */

#include "harness.h"

#include "crc32.h"
#include "dp_sound.h"
#include "dp_video.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    constexpr uint32_t MB = 0x100000;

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
        return uint32_t(d.at(at) | d.at(at + 1) << 8 | d.at(at + 2) << 16) | uint32_t(d.at(at + 3)) << 24;
    }

    /// The card run a millisecond at a time until READY (the spec's limit, 250 ms, is the bound).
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
    /// One command: its REPLY, found by its tag among the events that came (a transfer's XFERDONE among them).
    DpCard::Event call(DpCard &c, uint8_t op, const std::vector<uint8_t> &args, uint8_t tag = 7)
    {
        CHECK(c.host_command(op, tag, args));
        for (auto &e : c.host_events())
            if (e.kind == dp::EV_REPLY && e.tag == tag)
                return e;
        CHECK(false); // no reply came
        return {};
    }
    uint8_t alloc(DpCard &c, uint16_t h, uint32_t size, uint8_t flags = 0)
    {
        return call(c, dp::MEM_ALLOC, cat({le16(h), le32(size), {flags, 0}})).status;
    }
    /// A pattern of `n` bytes, `seed` choosing it.
    std::vector<uint8_t> pattern(size_t n, unsigned seed)
    {
        std::vector<uint8_t> p(n);
        for (size_t i = 0; i < n; ++i)
            p[i] = uint8_t(i * 37 + seed * 101 + 5);
        return p;
    }
    /// Card memory at `addr`, `n` bytes: where a handle's bytes are, read with no bus cycle.
    std::vector<uint8_t> at(const DpCard &c, uint32_t addr, size_t n)
    {
        return std::vector<uint8_t>(c.memory() + addr, c.memory() + addr + n);
    }

    /// MEM_WRITE of `bytes` into `h` at `off`, by the CPU through DP_DATA (`dma` false) or a DMA grant.
    bool mem_write(DpCard &c, uint16_t h, uint32_t off, const std::vector<uint8_t> &bytes, bool dma)
    {
        c.write(dp::CTRL, dma ? dp::CTRL_DRQ : 0);
        if (call(c, dp::MEM_WRITE, cat({le16(h), le32(off), le32(uint32_t(bytes.size()))})).status)
            return false;
        for (size_t i = 0; i < bytes.size(); ++i)
        {
            if (dma)
            {
                if (!c.drq())
                    return false;
                c.dack_write(bytes[i], i + 1 == bytes.size());
            }
            else
                c.write(dp::DATA, bytes[i]);
        }
        c.write(dp::CTRL, 0);
        bool done = false;
        for (const auto &e : c.host_events())
            done = done || (e.kind == dp::EV_XFERDONE && e.status == 0);
        return done;
    }
    /// MEM_READ of `n` bytes of `h` at `off`, by the CPU or a DMA grant.
    std::vector<uint8_t> mem_read(DpCard &c, uint16_t h, uint32_t off, size_t n, bool dma)
    {
        c.write(dp::CTRL, dma ? dp::CTRL_DRQ : 0);
        std::vector<uint8_t> out;
        if (call(c, dp::MEM_READ, cat({le16(h), le32(off), le32(uint32_t(n))})).status)
            return out;
        for (size_t i = 0; i < n; ++i)
        {
            if (dma && !c.drq())
                break;
            out.push_back(dma ? c.dack_read(i + 1 == n) : c.read(dp::DATA));
        }
        c.write(dp::CTRL, 0);
        c.host_events();
        return out;
    }
    /// A handle placed past 8 MB on card `c`: 24 MB taken first by handle 1, then `h` of `size` (`flags`). Its address.
    uint32_t past_8_mb(DpCard &c, uint16_t h, uint32_t size, uint8_t flags = 0)
    {
        if (!c.handle(1))
            CHECK_EQ(alloc(c, 1, 24 * MB), 0);
        CHECK_EQ(alloc(c, h, size, flags), 0);
        const DpCard::Handle *p = c.handle(h);
        if (!p)
            return 0;
        CHECK(p->addr >= 8 * MB);
        CHECK(p->addr + p->size <= 32 * MB);
        return p->addr;
    }
} // namespace

TEST(kit_18_identity_and_features)
{
    // oo-2's hw/design.md, "The card's firmware versions" (video: 1.2, $01 $02, byte 2 $FB, byte 3 $01; sound: 1.1,
    // $01 $01, byte 2 $FF, byte 3 $2F) and "Managing card memory" (DP_MEMSIZE 512, 32 MB, for both).
    Rig rig;
    REQUIRE(rig.load_kit(KIT));
    const DpVideo *video = rig.session().machine().find<DpVideo>();
    const DpSound *sound = rig.session().machine().find<DpSound>();
    REQUIRE(video != nullptr);
    REQUIRE(sound != nullptr);
    CHECK_EQ(video->peek(dp::FWVER), 0x01);
    CHECK_EQ(video->peek(dp::FWVER + 1), 0x02);
    CHECK_EQ(video->peek(dp::FEATURES + 2), 0xFB);
    CHECK_EQ(video->peek(dp::FEATURES + 3), 0x01);
    CHECK_EQ(video->peek(dp::MEMSIZE) | video->peek(dp::MEMSIZE + 1) << 8, 512);
    CHECK_EQ(sound->peek(dp::FWVER), 0x01);
    CHECK_EQ(sound->peek(dp::FWVER + 1), 0x01);
    CHECK_EQ(sound->peek(dp::FEATURES + 2), 0xFF);
    CHECK_EQ(sound->peek(dp::FEATURES + 3), 0x2F);
    CHECK_EQ(sound->peek(dp::MEMSIZE) | sound->peek(dp::MEMSIZE + 1) << 8, 512);
}

TEST(the_cards_reach_32_mb)
{
    // The video card, as the kit's line makes it (fw=1.2 mem=32).
    DpVideo v(DpVideo::FW_1_2, 32);
    REQUIRE(up(v));
    const uint32_t a2 = past_8_mb(v, 2, 0x10000);
    const auto p1 = pattern(256, 1), p2 = pattern(256, 2);
    CHECK(mem_write(v, 2, 0, p1, false)); // the CPU's MEM_WRITE
    CHECK(at(v, a2, 256) == p1);
    CHECK(mem_read(v, 2, 0, 256, false) == p1); // and MEM_READ
    CHECK(mem_write(v, 2, 256, p2, true)); // a DMA grant's
    CHECK(at(v, a2 + 256, 256) == p2);
    CHECK(mem_read(v, 2, 256, 256, true) == p2);
    // The aperture: the run (its first 512 KB) taken, a mappable handle is made past 8 MB; MEM_HOST, with room made
    // in the run, gives it to the host there, its bytes with it; a store through the aperture is read back by MEM_READ.
    CHECK_EQ(alloc(v, 3, DpVideo::APERTURE_SIZE, dp::MA_MAPPABLE), 0);
    const uint32_t a4 = past_8_mb(v, 4, 0x100, dp::MA_MAPPABLE);
    const auto p3 = pattern(256, 3);
    CHECK(mem_write(v, 4, 0, p3, false));
    CHECK(at(v, a4, 256) == p3);
    CHECK_EQ(call(v, dp::MEM_FREE, le16(3)).status, 0);
    const auto host = call(v, dp::MEM_HOST, le16(4));
    CHECK_EQ(host.status, 0);
    REQUIRE(host.data.size() >= 3u);
    const uint32_t ap = uint32_t(host.data[0] | host.data[1] << 8 | host.data[2] << 16);
    REQUIRE(ap >= DpVideo::APERTURE && ap + 256 <= DpVideo::APERTURE + DpVideo::APERTURE_SIZE);
    for (uint32_t i = 0; i < 256; ++i)
        CHECK_EQ(v.aperture_peek(ap - DpVideo::APERTURE + i), p3[i]);
    v.aperture_write(ap - DpVideo::APERTURE + 17, 0xA5);
    auto back = p3;
    back[17] = 0xA5;
    CHECK(mem_read(v, 4, 0, 256, false) == back);

    // The sound card, as the kit's line makes it (fw=1.1 mem=32): no MEM_READ (data goes in, never out), so CHECKSUM.
    DpSound s(DpSound::FW_1_1, 32);
    REQUIRE(up(s));
    const uint32_t s2 = past_8_mb(s, 2, 0x10000);
    CHECK(mem_write(s, 2, 0, p1, false));
    CHECK(at(s, s2, 256) == p1);
    auto sum = call(s, dp::CHECKSUM, cat({le16(2), le32(0), le32(256)}));
    CHECK_EQ(sum.status, 0);
    REQUIRE(sum.data.size() >= 4u);
    CHECK_EQ(u32(sum.data, 0), Crc32::of(p1.data(), p1.size()));
    CHECK(mem_write(s, 2, 256, p2, true));
    CHECK(at(s, s2 + 256, 256) == p2);
    sum = call(s, dp::CHECKSUM, cat({le16(2), le32(256), le32(256)}));
    CHECK_EQ(sum.status, 0);
    REQUIRE(sum.data.size() >= 4u);
    CHECK_EQ(u32(sum.data, 0), Crc32::of(p2.data(), p2.size()));
}

int main() { return ooe::test::run_all(); }
