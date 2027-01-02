/**
 * @file test_dpsound.cpp
 * @brief The OO-2's sound card on the device protocol (dp_sound.h): its identity, the protocol's common behaviour
 * on it (READY, handles, transfers, IDENTIFY, events), the typed handles' rules, the commands at their class
 * numbers, a .sid through the 6510, an ES5503 sample, a stream, music, MOD playback (sound_mod.h), BOOTSOUND, the
 * reset, firmware 1.1's long samples, and the machine's line.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The card alone is driven as test_dp_base drives the base: host_command() and host_events() for the records,
 * DP_DATA written for a transfer's bytes, time by advance_to(). Sound is checked by its state, its events and
 * coarse facts of the firmware's tap (silence or sound, a tone's period), never sample for sample. Every file
 * played is built here: a PSID of a few instructions, a square wave, a MOD of two patterns.
 */

#include "harness.h"

#include "bootsound_image.h"
#include "dp_sound.h"
#include "machine.h"
#include "sound_mod.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    using S = DpSound;
    using F = SoundFw;
    using Event = DpCard::Event;

    void run_ms(DpCard &c, uint32_t ms) { c.advance_to(c.now() + DpCard::MS.time_of(ms)); }
    /// The card run a sample at a time (the firmware's own grain, 48 kHz) until `done()` holds. Not by `max_ms`:
    /// a failure, said, naming `what`. The waits end on the card's state or its events; `max_ms` is only how long
    /// before that counts as never.
    template <typename P>
    bool run_until(DpCard &c, P done, const char *what, uint32_t max_ms = 5000)
    {
        const auto end = c.now() + DpCard::MS.time_of(max_ms);
        const auto sample = DpCard::MS.time_of(1) / F::SAMPLES_PER_MS;
        while (!done())
        {
            if (c.now() >= end)
            {
                std::printf("  run_until: no %s in %u ms\n", what, max_ms);
                return false;
            }
            c.advance_to(c.now() + sample);
        }
        return true;
    }
    /// Up: READY (power-on or a restart; STARTUP_MS on the card, the spec's limit 250 ms).
    bool up(DpCard &c) { return run_until(c, [&] { return c.ready(); }, "READY", 250); }

    std::vector<uint8_t> le16(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8)}; }
    std::vector<uint8_t> le32(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; }
    std::vector<uint8_t> cat(std::initializer_list<std::vector<uint8_t>> parts)
    {
        std::vector<uint8_t> out;
        for (const auto &p : parts)
            out.insert(out.end(), p.begin(), p.end());
        return out;
    }
    uint32_t u16(const std::vector<uint8_t> &d, size_t at) { return uint32_t(d.at(at) | d.at(at + 1) << 8); }
    uint32_t u32(const std::vector<uint8_t> &d, size_t at) { return u16(d, at) | u16(d, at + 2) << 16; }

    /// A card up, its events kept as they come.
    struct Card
    {
        S c;
        std::vector<Event> seen;
        explicit Card(S::Firmware fw = S::FW_1_0) : c(fw) { CHECK(up(c)); }
        void take()
        {
            for (auto &e : c.host_events())
                seen.push_back(std::move(e));
        }
        /// One command: its REPLY (the events before and after it kept in `seen`).
        Event call(uint8_t op, const std::vector<uint8_t> &args = {}, uint8_t tag = 7)
        {
            CHECK(c.host_command(op, tag, args));
            take();
            for (auto it = seen.begin(); it != seen.end(); ++it)
                if (it->kind == dp::EV_REPLY && it->tag == tag)
                {
                    Event e = *it;
                    seen.erase(it);
                    return e;
                }
            CHECK(false); // no reply came
            return {};
        }
        uint8_t status(uint8_t op, const std::vector<uint8_t> &args = {}, uint8_t tag = 7) { return call(op, args, tag).status; }
        /// A load: the command, its bytes through DP_DATA, and its XFERDONE.
        Event load(uint8_t op, const std::vector<uint8_t> &args, const std::vector<uint8_t> &bytes, uint8_t tag = 9)
        {
            take();
            drop(dp::EV_XFERDONE); // an earlier transfer's

            const Event r = call(op, args, tag);
            CHECK_EQ(r.status, 0);
            if (r.status)
                return r;
            for (const uint8_t b : bytes)
                c.write(dp::DATA, b);
            CHECK(until_event(dp::EV_XFERDONE));
            return first(dp::EV_XFERDONE, true);
        }
        /// The first event of `kind` seen (and taken, with `take_it`), or one of kind 0.
        Event first(uint8_t kind, bool take_it = false)
        {
            take();
            for (auto it = seen.begin(); it != seen.end(); ++it)
                if (it->kind == kind)
                {
                    Event e = *it;
                    if (take_it)
                        seen.erase(it);
                    return e;
                }
            return {};
        }
        void drop(uint8_t kind)
        {
            std::vector<Event> kept;
            for (Event &e : seen)
                if (e.kind != kind)
                    kept.push_back(std::move(e));
            seen.swap(kept);
        }
        size_t count(uint8_t kind)
        {
            take();
            size_t n = 0;
            for (const Event &e : seen)
                n += e.kind == kind;
            return n;
        }
        /// Until `n` events of `kind` are in `seen` (each kept), `max_ms` at most: false, said, if they don't come.
        bool until_event(uint8_t kind, size_t n = 1, uint32_t max_ms = 5000)
        {
            const std::string what = "event $" + std::to_string(kind) + " (x" + std::to_string(n) + ")";
            return run_until(c, [&] { return count(kind) >= n; }, what.c_str(), max_ms);
        }
        F &fw() { return c.firmware(); }
        /// `ms` of the tap's source `src` (F::TAP_OUT the output), left then right.
        std::vector<int16_t> tap(uint8_t src, uint32_t ms)
        {
            fw().set_tap(true, src);
            fw().take_tap();
            run_ms(c, ms);
            auto t = fw().take_tap();
            fw().set_tap(false);
            return t;
        }
    };

    /// The largest |sample| of a channel (0 left, 1 right).
    int peak(const std::vector<int16_t> &t, unsigned ch)
    {
        int m = 0;
        for (size_t i = ch; i < t.size(); i += 2)
            m = std::max(m, std::abs(int{t[i]}));
        return m;
    }
    /// A channel's rising zero crossings a second.
    double crossings_hz(const std::vector<int16_t> &t, unsigned ch)
    {
        unsigned n = 0;
        for (size_t i = ch + 2; i < t.size(); i += 2)
            n += t[i - 2] < 0 && t[i] >= 0;
        return n * 48000.0 / static_cast<double>(t.size() / 2);
    }

    // --- files built here --------------------------------------------------------------------------------

    /// A PSID: load and init $1000, play $1000 + `play_at` (0: none), PAL, VBI.
    std::vector<uint8_t> psid(const std::vector<uint8_t> &code, uint16_t play_at)
    {
        std::vector<uint8_t> b(0x7C, 0);
        b[0] = 'P', b[1] = 'S', b[2] = 'I', b[3] = 'D', b[5] = 2, b[7] = 0x7C;
        b[0x08] = 0x10, b[0x0A] = 0x10;
        if (play_at)
            b[0x0C] = uint8_t(0x10 + (play_at >> 8)), b[0x0D] = uint8_t(play_at);
        b[0x0F] = 1, b[0x11] = 1, b[0x77] = 0x14;
        const char name[] = "DP TUNE";
        std::memcpy(&b[0x16], name, sizeof name - 1);
        b.insert(b.end(), code.begin(), code.end());
        return b;
    }
    /// init: volume up, voice 1 a gated sawtooth, RTS; play: INC $C001, RTS.
    const std::vector<uint8_t> TUNE = {0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0xA9, 0x20, 0x8D, 0x01, 0xD4, 0xA9, 0xF0,
                                       0x8D, 0x06, 0xD4, 0xA9, 0x21, 0x8D, 0x04, 0xD4, 0x60, 0xEE, 0x01, 0xC0, 0x60};
    constexpr uint16_t TUNE_PLAY_AT = 21;

    /// A square wave of `n` unsigned bytes ($C0/$40), one period every `period` bytes.
    std::vector<uint8_t> square(size_t n, size_t period)
    {
        std::vector<uint8_t> v(n);
        for (size_t i = 0; i < n; ++i)
            v[i] = (i % period) < period / 2 ? 0xC0 : 0x40;
        return v;
    }

    /// A MOD's cell: a period, a sample, an effect and its parameter.
    struct Cell
    {
        unsigned row, ch;
        uint16_t period;
        uint8_t smp, eff, par;
    };
    /// A four-channel MOD (`tag`, "" for a 15-sample file) with sample 1 a looped 32-byte square of `vol`, its
    /// patterns `pats` (cells in them), its order `order`.
    std::vector<uint8_t> mod(const std::vector<std::vector<Cell>> &pats, const std::vector<uint8_t> &order,
                             const char *tag = "M.K.", uint8_t vol = 64)
    {
        const unsigned samples = *tag ? 31 : 15;
        std::vector<uint8_t> f(20, 0);
        std::memcpy(f.data(), "OUR OWN SONG", 12);
        for (unsigned s = 0; s < samples; ++s)
        {
            std::vector<uint8_t> h(30, 0);
            if (s == 0)
            {
                h[23] = 16; // 16 words
                h[25] = vol;
                h[29] = 16; // the loop: from 0, 16 words
            }
            f.insert(f.end(), h.begin(), h.end());
        }
        f.push_back(uint8_t(order.size()));
        f.push_back(0);
        std::vector<uint8_t> ord(128, 0);
        std::copy(order.begin(), order.end(), ord.begin());
        f.insert(f.end(), ord.begin(), ord.end());
        if (*tag)
            f.insert(f.end(), tag, tag + 4);
        for (const auto &cells : pats)
        {
            std::vector<uint8_t> p(1024, 0);
            for (const Cell &c : cells)
            {
                uint8_t *b = &p[c.row * 16 + c.ch * 4];
                b[0] = uint8_t((c.smp & 0xF0) | (c.period >> 8));
                b[1] = uint8_t(c.period);
                b[2] = uint8_t((c.smp & 0x0F) << 4 | c.eff);
                b[3] = c.par;
            }
            f.insert(f.end(), p.begin(), p.end());
        }
        for (unsigned i = 0; i < 32; ++i)
            f.push_back(i < 16 ? 100 : uint8_t(-100));
        return f;
    }
    /// Two positions: C-3 (428) on channel 1 at speed 3, then C-4 (214) on channel 2; each pattern broken at row 15.
    std::vector<uint8_t> two_patterns()
    {
        return mod({{{0, 0, 428, 1, 0xF, 3}, {15, 0, 0, 0, 0xD, 0}}, {{0, 1, 214, 1, 0, 0}, {15, 0, 0, 0, 0xD, 0}}}, {0, 1});
    }
    std::vector<uint8_t> mod_play_args(uint16_t h, uint8_t first, uint8_t flags, uint8_t blend = 0, uint32_t len = 0,
                                       uint16_t fade = 0)
    {
        return cat({le16(h), {first, flags, blend}, le32(len), le16(fade)});
    }
} // namespace

// --- the card and the protocol ---------------------------------------------------------------------------

TEST(the_identity_features_and_info)
{
    S c;
    CHECK_EQ(c.peek(dp::OWN_SIZE - 1), 0xA3);
    CHECK_EQ(c.peek(0x000), 0xFF); // no registers of its own
    CHECK_EQ(c.peek(0x07E), 0xFF);
    CHECK_EQ(c.peek(dp::MAGIC) | c.peek(dp::MAGIC + 1) << 8, dp::MAGIC_V);
    CHECK_EQ(c.peek(dp::CLASS), dp::CLASS_SOUND);
    CHECK_EQ(c.peek(dp::DEVICE) | c.peek(dp::DEVICE + 1) << 8, 0x00A3);
    CHECK_EQ(c.peek(dp::MEMSIZE), 128);
    CHECK_EQ(c.peek(dp::FEATURES), 0x15); // FWUPDATE, WIDE, SELFTEST: no READ, no APERTURE
    CHECK_EQ(c.peek(dp::FEATURES + 2), 0xFF);
    CHECK_EQ(c.peek(dp::FEATURES + 3), 0x0F); // TONE, SIDMODEL, FWUPDATE, MOD; SNES 0
    CHECK(!(c.peek(dp::STATUS) & dp::ST_READY));
    CHECK(up(c));
    CHECK(c.peek(dp::STATUS) & dp::ST_READY);
    Card k;
    const auto id = k.call(dp::IDENTIFY);
    REQUIRE(id.data.size() == dp::IDENT_LEN);
    CHECK_EQ(std::string(reinterpret_cast<const char *>(&id.data[32])), std::string("OO-2 sound"));
    const auto info = k.call(F::DP_INFO);
    REQUIRE(info.data.size() == 16u);
    CHECK(info.data == std::vector<uint8_t>({255, 2, 32, 6, 32, 1, 1, 4, 0, 0, 0, 0, 0, 0, 0, 0}));
    const auto mem = k.call(dp::MEM_INFO);
    CHECK_EQ(u32(mem.data, 0), 0x800000u - 0x10000u); // the top 64 KB the card's own
    CHECK_EQ(k.status(dp::SELFTEST, le32(0x0F)), 0);
}

TEST(handles_typed_and_plain_and_the_protocols_memory_commands)
{
    Card k;
    // A sample loaded under handle 2: XFERDONE, and its checksum of the bytes as they came (signed, $00 kept).
    const std::vector<uint8_t> bytes = {0x00, 0x7F, 0x80, 0xFF, 0x00, 0x10};
    auto done = k.load(F::DP_SAMPLE_LOAD, cat({le16(2), le32(6), {1, 0}, le16(8000), le32(0), le32(0)}), bytes);
    CHECK_EQ(done.status, 0);
    CHECK_EQ(u32(done.data, 0), 6u);
    CHECK_EQ(k.fw().dp_kind(2), F::K_SAMPLE);
    const auto sum = k.call(dp::CHECKSUM, cat({le16(2), le32(0), le32(0)}));
    CHECK_EQ(u32(sum.data, 4), 6u); // the object's bytes, not the handle's 256
    CHECK_EQ(u32(sum.data, 0), Crc32::of(bytes.data(), bytes.size()));
    CHECK(k.c.handle_read(2, 0, 6) == bytes); // as they came
    // A load into a handle in use, and a write into a typed object, refused; MEM_READ isn't the card's.
    CHECK_EQ(k.status(F::DP_SAMPLE_LOAD, cat({le16(2), le32(6), {0, 0}, le16(8000), le32(0), le32(0)})), dp::E_HANDLE);
    CHECK_EQ(k.status(dp::MEM_WRITE, cat({le16(2), le32(0), le32(1)})), F::DP_E_KIND);
    CHECK_EQ(k.status(dp::MEM_FILL, cat({le16(2), le32(0), le32(1), {1, 0}})), F::DP_E_KIND);
    CHECK_EQ(k.status(dp::MEM_ALLOC, cat({le16(3), le32(256), {0}})), 0);
    CHECK_EQ(k.status(dp::MEM_COPY, cat({le16(3), le32(0), le16(2), le32(0), le32(1)})), F::DP_E_KIND);
    CHECK_EQ(k.status(dp::MEM_WRITE, cat({le16(3), le32(0), le32(1)})), 0); // a plain handle takes bytes
    k.c.write(dp::DATA, 0x55);
    CHECK(k.until_event(dp::EV_XFERDONE));
    CHECK_EQ(k.status(dp::MEM_READ, cat({le16(3), le32(0), le32(1)})), dp::E_UNKNOWN);
    CHECK_EQ(k.status(dp::MEM_ALLOC, cat({le16(4), le32(256), {dp::MA_MAPPABLE}})), dp::E_PARAM); // no aperture
    // A plain handle played: E_KIND; one that isn't: E_HANDLE.
    CHECK_EQ(k.status(F::DP_TUNE_PLAY, cat({le16(3), {0, 0}, le32(0), le16(0)})), F::DP_E_KIND);
    CHECK_EQ(k.status(F::DP_TUNE_PLAY, cat({le16(2), {0, 0}, le32(0), le16(0)})), F::DP_E_KIND); // a sample's
    CHECK_EQ(k.status(F::DP_MOD_PLAY, mod_play_args(9, 0, 0)), dp::E_HANDLE);
    // MEM_FREE frees an object; a load that fails (E_DATA at XFERDONE) or is aborted leaves its handle free.
    CHECK_EQ(k.status(dp::MEM_FREE, le16(2)), 0);
    CHECK(k.c.handle(2) == nullptr);
    CHECK_EQ(k.fw().dp_kind(2), F::K_NONE);
    std::vector<uint8_t> junk(0x80, 0x11);
    done = k.load(F::DP_TUNE_LOAD, cat({le16(5), le32(0x80)}), junk);
    CHECK_EQ(done.status, dp::E_DATA);
    CHECK(k.c.handle(5) == nullptr);
    CHECK_EQ(k.status(F::DP_MUSIC_LOAD, cat({le16(6), le32(64)}), 3), 0);
    k.c.write(dp::DATA, 1);
    k.c.write(dp::CTRL, dp::CTRL_XABORT);
    CHECK(k.until_event(dp::EV_XFERDONE));
    CHECK_EQ(k.first(dp::EV_XFERDONE).status, dp::E_ABORTED);
    CHECK(k.c.handle(6) == nullptr);
    // FREEALL: every object.
    k.load(F::DP_MOD_LOAD, cat({le16(7), le32(uint32_t(two_patterns().size()))}), two_patterns());
    CHECK_EQ(k.fw().dp_kind(7), F::K_MOD);
    CHECK_EQ(k.status(dp::FREEALL), 0);
    CHECK_EQ(k.c.handles(), 0u);
    CHECK_EQ(k.fw().dp_kind(7), F::K_NONE);
}

TEST(the_commands_answer_at_their_class_numbers)
{
    Card k;
    CHECK_EQ(k.call(F::DP_TUNE_STATUS).data.size(), 18u);
    CHECK_EQ(k.call(F::DP_MUSIC_STATUS).data.size(), 24u);
    CHECK_EQ(k.call(F::DP_MOD_STATUS).data.size(), 16u);
    CHECK_EQ(k.call(F::DP_VIS).data.size(), 98u);
    CHECK_EQ(k.call(F::DP_SIDREGS).data.size(), 50u);
    CHECK_EQ(k.call(F::DP_LEVELS).data.size(), 10u);
    CHECK_EQ(k.status(F::DP_VOLUME, {200, 100}), 0);
    CHECK_EQ(k.fw().volume_left(), 200);
    CHECK_EQ(k.fw().volume_right(), 100);
    CHECK_EQ(k.status(F::DP_EQ, {3, 10}), 0);
    CHECK_EQ(k.fw().eq_gain(3), 10);
    CHECK_EQ(k.status(F::DP_EQ_ON, {1}), 0);
    CHECK(k.fw().eq_enabled());
    CHECK_EQ(k.status(F::DP_MIX, {5, 128}), 0); // MOD's source
    CHECK_EQ(k.status(F::DP_MIX, {6, 128}), dp::E_PARAM);
    CHECK_EQ(k.status(0x27, le16(1)), dp::E_UNKNOWN); // revision 3's TUNE_FREE goes: MEM_FREE
    CHECK_EQ(k.status(0x9F), dp::E_UNKNOWN);          // the SNES core's range: reserved
    // BEEP: its reply, then BEEP_DONE with its tag when it ends.
    CHECK_EQ(k.status(F::DP_BEEP, cat({le16(1000), le16(30), {0}}), 0x42), 0);
    CHECK(k.fw().beeping());
    const auto t = k.tap(F::TAP_OUT, 20);
    CHECK(peak(t, 0) > 1000);
    CHECK(k.until_event(F::EV_BEEP_DONE));
    const auto done = k.first(F::EV_BEEP_DONE);
    CHECK_EQ(done.kind, F::EV_BEEP_DONE);
    CHECK_EQ(done.tag, 0x42);
    // RESET: every sound stops, the volumes 255, the EQ off; the handles stay. It acts as it is written (the base's
    // reset_card(), the firmware's dp_reset()), so all of it is checked at once, with no time for a late stop to
    // hide in; READY stays set across it.
    CHECK_EQ(k.status(dp::MEM_ALLOC, cat({le16(1), le32(256), {0}})), 0);
    CHECK_EQ(k.status(F::DP_BEEP, cat({le16(500), le16(2000), {0}})), 0);
    REQUIRE(k.fw().beeping());
    k.c.write(dp::CTRL, dp::CTRL_RESET);
    CHECK(k.c.peek(dp::STATUS) & dp::ST_READY);
    CHECK(!k.fw().beeping());
    CHECK_EQ(k.fw().volume_left(), 255);
    CHECK(!k.fw().eq_enabled());
    CHECK(k.c.handle(1) != nullptr);
}

// --- the players ------------------------------------------------------------------------------------------

TEST(a_sid_tune_plays_through_the_6510)
{
    Card k;
    const auto file = psid(TUNE, TUNE_PLAY_AT);
    const auto done = k.load(F::DP_TUNE_LOAD, cat({le16(10), le32(uint32_t(file.size()))}), file);
    CHECK_EQ(done.status, 0);
    REQUIRE(done.data.size() == 4u + 7u);
    CHECK_EQ(u16(done.data, 4), 1u); // songs
    CHECK_EQ(done.data[9], 1);       // one SID
    const auto info = k.call(F::DP_TUNE_INFO, le16(10));
    REQUIRE(info.data.size() == 104u);
    CHECK_EQ(std::string(reinterpret_cast<const char *>(&info.data[8])), std::string("DP TUNE"));
    CHECK_EQ(k.status(F::DP_TUNE_PLAY, cat({le16(10), {0, 0}, le32(0), le16(0)}), 0x21), 0);
    CHECK(k.until_event(F::EV_TUNE_STARTED));
    // Five play calls made, as TUNE_STATUS counts them (one a frame).
    CHECK(run_until(k.c, [&] { return u32(k.call(F::DP_TUNE_STATUS).data, 10) >= 5u; }, "5 play calls"));
    const auto started = k.first(F::EV_TUNE_STARTED);
    CHECK_EQ(started.tag, 0x21);
    CHECK_EQ(u16(started.data, 0), 10u);
    CHECK_EQ(k.c.engine().chips().sid(0)[0x18], 0x0F); // init ran on the 6510
    const auto st = k.call(F::DP_TUNE_STATUS);
    CHECK_EQ(st.data[0], F::T_PLAYING);
    CHECK_EQ(u16(st.data, 2), 10u);
    CHECK(u32(st.data, 10) >= 5u); // play calls, one a frame
    CHECK(peak(k.tap(F::SRC_TUNES, 50), 0) > 500);
    // MEM_FREE of what plays stops it.
    CHECK_EQ(k.status(dp::MEM_FREE, le16(10)), 0);
    CHECK_EQ(k.call(F::DP_TUNE_STATUS).data[0], F::T_STOPPED);
}

TEST(a_sample_effect_plays_on_the_es5503)
{
    Card k;
    const auto wave = square(4096, 32); // 32 bytes a period: at 8,000 Hz, 250 Hz
    CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(20), le32(4096), {0, 0}, le16(8000), le32(0), le32(0)}), wave).status, 0);
    // A sample effect: the handle where revision 3 had a slot; 11 bytes.
    CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{5, 1}, le16(20), le16(0), {0}, le16(0), le16(0), le16(0)})), 0);
    const auto r = k.call(F::DP_PLAY, {5, 255, 128, 1, 0, 0, 2}, 0x33);
    CHECK_EQ(r.status, 0);
    REQUIRE(r.data.size() == 1u);
    const uint8_t voice = r.data[0];
    CHECK(voice >= 1);
    const auto t = k.tap(F::SRC_EFFECTS, 200);
    CHECK(peak(t, 0) > 500);
    const double hz = crossings_hz(t, 0);
    CHECK(hz > 235 && hz < 265);
    CHECK(k.until_event(F::EV_VOICE_DONE)); // 4,096 bytes at 8 kHz: half a second
    const auto vd = k.first(F::EV_VOICE_DONE);
    CHECK_EQ(vd.tag, 0x33);
    REQUIRE(vd.data.size() == 2u);
    CHECK_EQ(vd.data[0], voice);
    CHECK_EQ(vd.data[1], 5);
    // An effect naming a plain handle: E_KIND at PLAY.
    CHECK_EQ(k.status(dp::MEM_ALLOC, cat({le16(21), le32(256), {0}})), 0);
    CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{6, 1}, le16(21), le16(0), {0}, le16(0), le16(0), le16(0)})), 0);
    CHECK_EQ(k.status(F::DP_PLAY, {6, 255, 128, 1, 0, 0, 2}), F::DP_E_KIND);
    // BANK_FREE 1: every sample, its handle with it.
    CHECK_EQ(k.status(F::DP_BANK_FREE, {1}), 0);
    CHECK(k.c.handle(20) == nullptr);
    CHECK(k.c.handle(21) != nullptr);
}

TEST(a_stream_plays_its_chunks_and_ends)
{
    Card k;
    // Raw PCM, 48 kHz, 16-bit stereo; a 64 KB ring, 16 KB chunks, a 50 ms prebuffer.
    CHECK_EQ(k.status(F::DP_STREAM_OPEN, cat({le16(30), {0}, le16(48000), {3}, le32(0x10000), {0, 0x40, 0}, le16(50)}), 0x50), 0);
    CHECK_EQ(k.fw().dp_kind(30), F::K_STREAM);
    std::vector<uint8_t> pcm;
    for (unsigned i = 0; i < 4096; ++i) // 4,096 frames of 375 Hz (128 a period)
    {
        const auto v = int16_t(std::lround(12000 * std::sin(2 * 3.14159265358979 * i / 128.0)));
        for (int ch = 0; ch < 2; ++ch)
            pcm.push_back(uint8_t(v)), pcm.push_back(uint8_t(uint16_t(v) >> 8));
    }
    CHECK_EQ(k.load(F::DP_STREAM_DATA, cat({le16(30), le32(uint32_t(pcm.size()))}), pcm).status, 0);
    CHECK_EQ(k.status(F::DP_STREAM_END, le16(30)), 0);
    const auto t = k.tap(F::SRC_STREAMS, 60);
    CHECK(peak(t, 0) > 1000);
    CHECK(std::abs(crossings_hz(t, 0) - 375.0) < 30);
    CHECK(k.until_event(F::EV_STREAM_ENDED));
    const auto ended = k.first(F::EV_STREAM_ENDED);
    CHECK_EQ(ended.tag, 0x50);
    CHECK_EQ(u16(ended.data, 0), 30u);
    CHECK_EQ(u32(ended.data, 2), 4096u);
    const auto st = k.call(F::DP_STREAM_STATUS, le16(30));
    CHECK_EQ(st.data[0], F::S_ENDED);
    CHECK_EQ(k.status(F::DP_STREAM_CLOSE, le16(30)), 0);
    CHECK(k.c.handle(30) == nullptr);
}

TEST(music_names_its_samples_by_handle_and_frees_its_block_when_done)
{
    Card k;
    // A block: voice 0 a SID sawtooth, one note of 50 ms (A at 440 Hz), then the block is done.
    std::vector<uint8_t> blk = cat({{1, 0x01, 0, 0}, le32(1), {0, 0x20, 0x00, 0xF0, 0, 0, 255, 128}});
    blk.insert(blk.end(), {0x00, 69});
    for (uint32_t us : {50000u, 40000u})
    {
        const auto b = le32(us);
        blk.insert(blk.end(), b.begin(), b.end());
    }
    const auto done = k.load(F::DP_MUSIC_LOAD, cat({le16(40), le32(uint32_t(blk.size()))}), blk);
    CHECK_EQ(done.status, 0);
    CHECK_EQ(u32(done.data, 4), 1u); // entries
    CHECK_EQ(k.status(F::DP_MUSIC_PLAY, cat({le16(40), {2}}), 0x41), 0); // its handle freed when done
    CHECK_EQ(k.fw().music_state(), F::M_PLAYING);
    CHECK(k.until_event(F::EV_MUSIC_DONE));
    const auto md = k.first(F::EV_MUSIC_DONE);
    CHECK_EQ(md.tag, 0x41);
    CHECK_EQ(u16(md.data, 0), 40u);
    CHECK(k.c.handle(40) == nullptr);
    // A sample instrument naming a plain handle: E_KIND at MUSIC_PLAY.
    CHECK_EQ(k.status(dp::MEM_ALLOC, cat({le16(42), le32(256), {0}})), 0);
    std::vector<uint8_t> b2 = cat({{1, 0x01, 0, 0}, le32(1), {1, 42, 0, 69, 0, 0, 255, 128}, {0x20}, le32(1000)});
    CHECK_EQ(k.load(F::DP_MUSIC_LOAD, cat({le16(41), le32(uint32_t(b2.size()))}), b2).status, 0);
    CHECK_EQ(k.status(F::DP_MUSIC_PLAY, cat({le16(41), {0}})), F::DP_E_KIND);
}

// --- MOD playback ---------------------------------------------------------------------------------------------

TEST(a_mod_plays_its_notes_positions_and_end)
{
    Card k;
    const auto file = two_patterns();
    const auto done = k.load(F::DP_MOD_LOAD, cat({le16(50), le32(uint32_t(file.size()))}), file);
    CHECK_EQ(done.status, 0);
    REQUIRE(done.data.size() == 8u);
    CHECK(std::vector<uint8_t>(done.data.begin() + 4, done.data.end()) == std::vector<uint8_t>({31, 2, 2, 0}));
    const auto info = k.call(F::DP_MOD_INFO, le16(50));
    REQUIRE(info.data.size() == 28u);
    CHECK_EQ(std::string(info.data.begin() + 4, info.data.begin() + 8), std::string("M.K."));
    CHECK_EQ(std::string(reinterpret_cast<const char *>(&info.data[8])), std::string("OUR OWN SONG"));
    CHECK_EQ(k.status(F::DP_MOD_PLAY, mod_play_args(50, 0, 0), 0x81), 0);
    // Position 0: C-3 on channel 1 (left), 3,546,895 / 428 Hz through a 32-byte loop, 259 Hz.
    auto t = k.tap(F::SRC_MOD, 400);
    CHECK(peak(t, 0) > 1000);
    CHECK(peak(t, 1) == 0);
    CHECK(std::abs(crossings_hz(t, 0) - 259.0) < 8);
    const auto st = k.call(F::DP_MOD_STATUS);
    CHECK_EQ(st.data[0], 1); // playing
    CHECK_EQ(u16(st.data, 2), 50u);
    CHECK_EQ(st.data[4], 0); // position
    CHECK_EQ(st.data[7], 3); // speed
    CHECK_EQ(st.data[8], 125);
    auto pos = k.first(F::EV_MOD_POSITION, true);
    CHECK_EQ(pos.tag, 0x81);
    CHECK(pos.data == std::vector<uint8_t>({50, 0, 0, 0}));
    // Position 1 at 960 ms (16 rows x 3 ticks x 20 ms): C-4 on channel 2 (right), an octave up.
    CHECK(k.until_event(F::EV_MOD_POSITION));
    pos = k.first(F::EV_MOD_POSITION, true);
    CHECK(pos.data == std::vector<uint8_t>({50, 0, 1, 1}));
    t = k.tap(F::SRC_MOD, 400);
    CHECK(std::abs(crossings_hz(t, 1) - 518.0) < 12);
    // The end at 1,920 ms: MOD_ENDED with its time, then silence.
    CHECK(k.until_event(F::EV_MOD_ENDED));
    const auto end = k.first(F::EV_MOD_ENDED);
    CHECK_EQ(end.tag, 0x81);
    CHECK_EQ(u16(end.data, 0), 50u);
    CHECK(u32(end.data, 2) >= 1915u && u32(end.data, 2) <= 1925u);
    CHECK_EQ(k.call(F::DP_MOD_STATUS).data[0], 3); // ended
    // Nothing sounds after the end: 50 ms (two and a half of the player's 20 ms ticks), a span with no state to end it.
    CHECK_EQ(peak(k.tap(F::SRC_MOD, 50), 0), 0);
}

TEST(a_mod_loops_pauses_mixes_mono_and_stops_at_its_length)
{
    Card k;
    const auto file = two_patterns();
    k.load(F::DP_MOD_LOAD, cat({le16(51), le32(uint32_t(file.size()))}), file);
    // LOOP from position 1, mono, 300 ms long with a 100 ms fade.
    CHECK_EQ(k.status(F::DP_MOD_PLAY, mod_play_args(51, 1, ModPlayer::LOOP | ModPlayer::SMOOTH, 255, 300, 100)), 0);
    auto t = k.tap(F::SRC_MOD, 100);
    CHECK(peak(t, 0) > 1000 && peak(t, 1) > 1000); // mono: both sides
    CHECK_EQ(k.status(F::DP_MOD_PAUSE), 0);
    // Nothing sounds while paused: 50 ms (two and a half ticks), a span with no state to end it.
    CHECK_EQ(peak(k.tap(F::SRC_MOD, 50), 0), 0);
    CHECK_EQ(k.status(F::DP_MOD_PAUSE), dp::E_STATE);
    CHECK_EQ(k.status(F::DP_MOD_RESUME), 0);
    CHECK(k.until_event(F::EV_MOD_ENDED));
    const auto end = k.first(F::EV_MOD_ENDED);
    CHECK(u32(end.data, 2) >= 299u && u32(end.data, 2) <= 301u);
    // LOOP over the song's end: back to the restart position, no MOD_ENDED.
    k.seen.clear();
    CHECK_EQ(k.status(F::DP_MOD_PLAY, mod_play_args(51, 1, ModPlayer::LOOP)), 0);
    // Position 1 at speed 6 (the speed is set in position 0): 1,920 ms, then back to 0 (its second MOD_POSITION):
    // the song's end passed, and no MOD_ENDED.
    CHECK(k.until_event(F::EV_MOD_POSITION, 2));
    CHECK_EQ(k.count(F::EV_MOD_ENDED), 0u);
    CHECK_EQ(k.count(F::EV_MOD_POSITION), 2u); // 1, then 0
    CHECK_EQ(k.status(F::DP_MOD_STOP), 0);
    CHECK_EQ(k.call(F::DP_MOD_STATUS).data[0], 0);
    // More channels than four, and no MOD at all: E_DATA at XFERDONE, the handle free.
    const auto eight = mod({{}}, {0}, "8CHN");
    CHECK_EQ(k.load(F::DP_MOD_LOAD, cat({le16(52), le32(uint32_t(eight.size()))}), eight).status, dp::E_DATA);
    CHECK(k.c.handle(52) == nullptr);
    // A 15-sample file (no tag) plays.
    const auto old = mod({{{0, 0, 428, 1, 0, 0}}}, {0}, "");
    CHECK_EQ(k.load(F::DP_MOD_LOAD, cat({le16(53), le32(uint32_t(old.size()))}), old).status, 0);
    CHECK_EQ(k.call(F::DP_MOD_INFO, le16(53)).data[0], 15);
}

TEST(the_mod_players_effects)
{
    // ProTracker 2's effects on the player alone, a tick at a time (tempo 125: 960 frames a tick).
    struct P
    {
        std::vector<uint8_t> file;
        ModSong song;
        ModPlayer p;
        explicit P(std::vector<uint8_t> f) : file(std::move(f))
        {
            song = *parse_mod(file.data(), file.size());
            p.start(song, file.data(), 0, 0, 0);
        }
        void ticks(unsigned n)
        {
            float out[2];
            for (unsigned i = 0; i < n * 960; ++i)
                p.frame(out);
        }
    };
    const uint16_t c3 = 428, c4 = 214;
    {
        P a(mod({{{0, 0, c3, 1, 0x0, 0x37}}}, {0})); // arpeggio: the note, +3, +7 semitones
        CHECK_EQ(a.p.channel_period(0), c3);
        a.ticks(1);
        CHECK_EQ(a.p.channel_period(0), ModPlayer::period_of(15, 0));
        a.ticks(1);
        CHECK_EQ(a.p.channel_period(0), ModPlayer::period_of(19, 0));
        a.ticks(1);
        CHECK_EQ(a.p.channel_period(0), c3);
    }
    {
        P s(mod({{{0, 0, c3, 1, 0x1, 0x10}}}, {0})); // slide up 16 a tick, after tick 0
        s.ticks(2);
        CHECK_EQ(s.p.channel_period(0), c3 - 32);
    }
    {
        // A slide to a note: 64 a tick, from C-3 to C-4, reached and held.
        P s(mod({{{0, 0, c3, 1, 0xF, 3}, {1, 0, c4, 0, 0x3, 0x40}, {2, 0, 0, 0, 0x3, 0}, {3, 0, 0, 0, 0x3, 0}}}, {0}));
        s.ticks(3 + 2);
        CHECK_EQ(s.p.channel_period(0), c3 - 128);
        s.ticks(4);
        CHECK_EQ(s.p.channel_period(0), c4);
    }
    {
        P v(mod({{{0, 0, c3, 1, 0x4, 0x48}}}, {0})); // vibrato moves the period heard, not the note's
        v.ticks(3);
        CHECK(v.p.channel_period(0) != c3);
    }
    {
        // Volume, then a cut at tick 2 and a note delayed to tick 2 on another channel.
        P x(mod({{{0, 0, c3, 1, 0xC, 32}, {0, 1, c4, 1, 0xE, 0xD2}, {1, 0, 0, 0, 0xE, 0xC2}}}, {0}));
        CHECK_EQ(x.p.channel_volume(0), 32);
        CHECK_EQ(x.p.channel_period(1), 0);
        x.ticks(2);
        CHECK_EQ(x.p.channel_period(1), c4);
        x.ticks(4 + 2);
        CHECK_EQ(x.p.channel_volume(0), 0);
    }
    {
        // A pattern loop (E60 at row 1, E62 at row 3: rows 1-3 three times), then F00, the end.
        P l(mod({{{0, 0, c3, 1, 0xF, 1}, {1, 0, 0, 0, 0xE, 0x60}, {3, 0, 0, 0, 0xE, 0x62}, {4, 0, 0, 0, 0xF, 0}}}, {0}));
        std::vector<uint8_t> rows;
        for (int i = 0; i < 20 && l.p.state() == ModPlayer::PLAYING; ++i)
        {
            rows.push_back(l.p.row());
            l.ticks(1);
        }
        CHECK(rows == std::vector<uint8_t>({0, 1, 2, 3, 1, 2, 3, 1, 2, 3}));
        CHECK_EQ(l.p.row(), 4); // its F00 ended the song as it began
        CHECK_EQ(l.p.state(), ModPlayer::ENDED);
    }
    {
        // A tempo of 250: a tick 10 ms; a position jump back to 0 ends a song with no LOOP.
        P t(mod({{{0, 0, c3, 1, 0xF, 250}, {0, 1, 0, 0, 0xF, 1}, {1, 0, 0, 0, 0xB, 0}}}, {0}));
        CHECK_EQ(t.p.tempo(), 250);
        float out[2];
        unsigned frames = 0;
        while (t.p.state() == ModPlayer::PLAYING && frames < 48000)
            t.p.frame(out), ++frames;
        CHECK_EQ(frames, 2u * 480u); // two rows of one tick
    }
}

// --- the boot sound -------------------------------------------------------------------------------------------

/// The boot sound's object (mkbootsound.py's, as the ROM keeps it in its flash's pages 9-10), loaded under `h`.
DpCard::Event load_boot(Card &k, uint16_t h, std::vector<uint8_t> bytes = {})
{
    if (bytes.empty())
        bytes.assign(bootsound::IMAGE, bootsound::IMAGE + bootsound::SIZE);
    return k.load(F::DP_BOOT_LOAD, cat({le16(h), le32(uint32_t(bytes.size()))}), bytes);
}

TEST(bootsound_plays_the_handle_the_rom_loaded)
{
    // The splash's sound (oo-2's hw/design.md, the owner's option A): BOOT_LOAD's object, then BOOTSOUND with its
    // handle. Sound at once, gone by about 2.4 s (the thunk's tail by 2.6 s), the sequence over at its 300th frame
    // (5 s) within a frame.
    Card k;
    const auto done = load_boot(k, 9);
    CHECK_EQ(done.status, 0);
    CHECK_EQ(k.fw().dp_kind(9), F::K_BOOT);
    CHECK(!k.fw().boot_sound_playing());
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(9)), 0);
    CHECK(k.fw().boot_sound_playing());
    CHECK(peak(k.tap(F::TAP_OUT, 500), 0) > 500); // the bikes
    run_ms(k.c, 2200);                            // 2.7 s
    const auto after = k.tap(F::TAP_OUT, 2200);   // 2.7-4.9 s: the rest of the splash is quiet
    CHECK(peak(after, 0) < 64 && peak(after, 1) < 64);
    CHECK(k.fw().boot_sound_playing()); // 4.9 s: its last frames still to come
    run_ms(k.c, 100 - 17);
    CHECK(k.fw().boot_sound_playing()); // a frame short of 5 s
    run_ms(k.c, 2 * 17);
    CHECK(!k.fw().boot_sound_playing()); // a frame past
    k.take();
    for (const Event &e : k.seen) // its end sends nothing
        CHECK(e.kind < 0x20);
    // A reset (the Break key's) and freeing its handle each stop it; the handle stays loaded across the reset.
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(9)), 0);
    k.c.write(dp::CTRL, dp::CTRL_RESET);
    CHECK(!k.fw().boot_sound_playing());
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(9)), 0);
    CHECK_EQ(k.status(dp::MEM_FREE, le16(9)), 0);
    CHECK(!k.fw().boot_sound_playing());
    CHECK_EQ(k.fw().dp_kind(9), F::K_NONE);
}

TEST(bootsound_refuses_no_handle_another_kind_and_a_bad_object)
{
    Card k;
    CHECK_EQ(k.status(F::DP_BOOTSOUND), F::E_PARAM);          // no handle named: the OO-1's form
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(4)), F::DP_E_HANDLE); // a free handle
    CHECK_EQ(k.status(dp::MEM_ALLOC, cat({le16(4), le32(256), {0}})), 0);
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(4)), F::DP_E_KIND); // a plain handle
    const auto wave = square(64, 8);
    CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(5), le32(64), {0, 0}, le16(8000), le32(0), le32(0)}), wave).status, 0);
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(5)), F::DP_E_KIND); // a sample
    CHECK(!k.fw().boot_sound_playing());
    // A bad object is refused at its load's end (E_DATA, the handle left free): a byte of its samples changed
    // (the CRC-32), and its magic.
    std::vector<uint8_t> bad(bootsound::IMAGE, bootsound::IMAGE + bootsound::SIZE);
    bad[bootsound::WAVE_AT + 1000] ^= 0x40;
    CHECK_EQ(load_boot(k, 6, bad).status, F::E_DATA);
    CHECK_EQ(k.fw().dp_kind(6), F::K_NONE);
    CHECK_EQ(k.status(F::DP_BOOTSOUND, le16(6)), F::DP_E_HANDLE);
    bad.assign(bootsound::IMAGE, bootsound::IMAGE + bootsound::SIZE);
    bad[0] = 'X';
    CHECK_EQ(load_boot(k, 6, bad).status, F::E_DATA);
    CHECK_EQ(load_boot(k, 6).status, 0); // the handle free for a good one
    CHECK_EQ(k.status(F::DP_BOOT_LOAD, cat({le16(7), le32(10)})), F::E_PARAM); // shorter than a header
    CHECK(!k.fw().boot_sound_playing());
}

// --- the beep's and MOD's ends -----------------------------------------------------------------------------

TEST(a_beep_of_no_length_answers_with_its_own_tag)
{
    // A BEEP replaced by one of no length: each BEEP_DONE carries its own BEEP's tag.
    Card k;
    CHECK_EQ(k.status(F::DP_BEEP, cat({le16(1000), le16(100), {0}}), 0x21), 0);
    CHECK_EQ(k.status(F::DP_BEEP, cat({le16(1000), le16(0), {0}}), 0x22), 0);
    CHECK(k.until_event(F::EV_BEEP_DONE, 2));
    k.take();
    std::vector<uint8_t> tags;
    for (const Event &e : k.seen)
        if (e.kind == F::EV_BEEP_DONE)
            tags.push_back(e.tag);
    CHECK(tags == std::vector<uint8_t>({0x21, 0x22}));
}

TEST(a_mod_that_ends_on_its_first_row_says_so)
{
    // F00 on the first row: the song is over inside MOD_PLAY's start, and MOD_ENDED still comes.
    Card k;
    const auto file = mod({{{0, 0, 428, 1, 0xF, 0}}}, {0});
    CHECK_EQ(k.load(F::DP_MOD_LOAD, cat({le16(51), le32(uint32_t(file.size()))}), file).status, 0);
    CHECK_EQ(k.status(F::DP_MOD_PLAY, mod_play_args(51, 0, 0), 0x83), 0);
    CHECK(k.until_event(F::EV_MOD_ENDED));
    CHECK_EQ(k.count(F::EV_MOD_ENDED), 1u);
    CHECK_EQ(k.first(F::EV_MOD_ENDED).tag, 0x83);
    CHECK_EQ(u16(k.first(F::EV_MOD_ENDED).data, 0), 51u);
    CHECK_EQ(k.call(F::DP_MOD_STATUS).data[0], 3); // ended
}

// --- on the machine ----------------------------------------------------------------------------------------

// --- long samples (firmware 1.1, oo-2's hw/design.md, "Long samples"; ooe-6502 issue 185) ----------------------

TEST(a_long_sample_plays_whole)
{
    // Firmware 1.1's LONG: a sample over 32 KB, the ES5503's largest table, plays whole. 40 KB at 16,000 Hz is
    // 2.56 s: its first 32 KB (2.048 s) a square of 64 bytes a period (250 Hz), its tail a square of 32 (500 Hz), which
    // firmware 1.0 never plays (its first 32 KB only). Then a looped one, its loop from 36 KB to its end (a square of
    // 16 bytes, 1,000 Hz), past 32 KB: its start plays first, then its loop and only its loop, on past its end.
    Card k(S::FW_1_1);
    CHECK_EQ(k.c.peek(dp::FEATURES + 3) & F::FEAT2_LONG, F::FEAT2_LONG);
    auto head = square(32768, 64);
    const auto tail = square(8192, 32);
    auto once = head;
    once.insert(once.end(), tail.begin(), tail.end());
    CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(20), le32(40960), {0, 0}, le16(16000), le32(0), le32(0)}), once).status,
             0);
    CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{5, 1}, le16(20), le16(0), {0}, le16(0), le16(0), le16(0)})), 0);
    CHECK_EQ(k.call(F::DP_PLAY, {5, 255, 128, 1, 0, 0, 2}, 0x33).status, 0);
    auto t = k.tap(F::SRC_EFFECTS, 200); // its start
    CHECK(peak(t, 0) > 500);
    double hz = crossings_hz(t, 0);
    CHECK(hz > 235 && hz < 265);
    run_ms(k.c, 1900); // to 2.1 s: into the tail
    CHECK_EQ(k.count(F::EV_VOICE_DONE), 0u);
    t = k.tap(F::SRC_EFFECTS, 300); // 2.1-2.4 s
    CHECK(peak(t, 0) > 500);
    hz = crossings_hz(t, 0);
    CHECK(hz > 470 && hz < 530);
    if (!(hz > 470 && hz < 530))
        std::printf("  the tail: %.1f Hz\n", hz);
    CHECK(k.until_event(F::EV_VOICE_DONE)); // at its end, 2.56 s
    CHECK_EQ(k.first(F::EV_VOICE_DONE).tag, 0x33);
    t = k.tap(F::SRC_EFFECTS, 50);
    CHECK(peak(t, 0) < 50); // and silent after it

    // Looped: 36 KB of 250 Hz, then the loop, 4 KB of 1,000 Hz, from 36,864 to 40,960.
    auto looped = square(36864, 64);
    const auto loop = square(4096, 16);
    looped.insert(looped.end(), loop.begin(), loop.end());
    CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(21), le32(40960), {0, 0}, le16(16000), le32(36864), le32(40960)}),
                    looped)
                 .status,
             0);
    CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{6, 1}, le16(21), le16(0), {1}, le16(0), le16(0), le16(0)})), 0);
    CHECK_EQ(k.call(F::DP_PLAY, {6, 255, 128, 1, 0, 0, 2}, 0x34).status, 0);
    t = k.tap(F::SRC_EFFECTS, 200); // its start, not its loop
    hz = crossings_hz(t, 0);
    CHECK(hz > 235 && hz < 265);
    run_ms(k.c, 2800); // to 3 s: past its end (2.56 s), three times round its loop (0.256 s)
    t = k.tap(F::SRC_EFFECTS, 300);
    CHECK(peak(t, 0) > 500);
    hz = crossings_hz(t, 0);
    CHECK(hz > 950 && hz < 1050); // the loop's alone: a loop from anywhere else would mix in the start's 250 Hz
    if (!(hz > 950 && hz < 1050))
        std::printf("  the loop: %.1f Hz\n", hz);
    CHECK_EQ(k.count(F::EV_VOICE_DONE), 1u); // the first's alone: the looped one plays on

    // A loop that ends before the sample does: 36 KB of 250 Hz, the loop 2 KB of 1,000 Hz (36,864 to 38,912, its end
    // not played: the short samples' rule), then a 2 KB tail of 125 Hz (64 bytes high, 64 low) that is never played.
    // Played after the loop's first pass it would come at 38,912 of the sample (2.432 s at 16,000 Hz), one 125 Hz
    // half-period a run of 192 frames of one sign at 48 kHz; the loop's half-periods are 24. So from 2.35 s, past the
    // start's last 250 Hz, to 2.95 s no run of one sign is longer than the loop's (a margin for the edges: 40).
    Card k2(S::FW_1_1);
    auto tailed = square(36864, 64);
    const auto loop2 = square(2048, 16), never = square(2048, 128);
    tailed.insert(tailed.end(), loop2.begin(), loop2.end());
    tailed.insert(tailed.end(), never.begin(), never.end());
    CHECK_EQ(k2.load(F::DP_SAMPLE_LOAD, cat({le16(22), le32(40960), {0, 0}, le16(16000), le32(36864), le32(38912)}),
                     tailed)
                 .status,
             0);
    CHECK_EQ(k2.status(F::DP_EFFECT_DEF, cat({{7, 1}, le16(22), le16(0), {1}, le16(0), le16(0), le16(0)})), 0);
    CHECK_EQ(k2.call(F::DP_PLAY, {7, 255, 128, 1, 0, 0, 2}, 0x35).status, 0);
    run_ms(k2.c, 2350);
    t = k2.tap(F::SRC_EFFECTS, 600);
    CHECK(peak(t, 0) > 500);
    size_t longest = 0, run = 0;
    for (size_t i = 2; i < t.size(); i += 2) // the left channel's runs of one sign
    {
        run = (t[i] >= 0) == (t[i - 2] >= 0) ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    CHECK(longest < 40);
    if (longest >= 40)
        std::printf("  a run of %zu frames of one sign: the tail played\n", longest);
    hz = crossings_hz(t, 0);
    CHECK(hz > 950 && hz < 1050);
}

TEST(a_looped_sample_plays_its_start_then_its_loop)
{
    // Firmware 1.1: a looped sample well under 32 KB, its loop starting after its first byte, plays its opening once,
    // then its loop and only its loop, as a long one does (oo-2's hw/design.md, "Long samples"; ooe-6502 issue 187).
    // 8 KB at 16,000 Hz: its opening 4 KB a square of 64 bytes a period (250 Hz, 0.256 s), its loop from 4,096 to
    // its end a square of 16 (1,000 Hz). A table of the loop alone starts in the loop and never plays the opening.
    Card k(S::FW_1_1);
    auto wave = square(4096, 64);
    const auto loop = square(4096, 16);
    wave.insert(wave.end(), loop.begin(), loop.end());
    CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(20), le32(8192), {0, 0}, le16(16000), le32(4096), le32(8192)}), wave)
                 .status,
             0);
    CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{5, 1}, le16(20), le16(0), {1}, le16(0), le16(0), le16(0)})), 0);
    CHECK_EQ(k.call(F::DP_PLAY, {5, 255, 128, 1, 0, 0, 2}, 0x33).status, 0);
    auto t = k.tap(F::SRC_EFFECTS, 200); // its opening's first 200 ms
    CHECK(peak(t, 0) > 500);
    double hz = crossings_hz(t, 0);
    CHECK(hz > 235 && hz < 265);
    if (!(hz > 235 && hz < 265))
        std::printf("  the opening: %.1f Hz\n", hz);
    // From 0.3 s, past the opening, a second: nearly four times round the loop. The opening's half-periods are runs of
    // 96 frames of one sign at 48 kHz, the loop's 24: no run longer than the loop's (a margin for the edges: 40) says
    // the opening never came back, and the crossings say the loop is what plays.
    run_ms(k.c, 100);
    t = k.tap(F::SRC_EFFECTS, 1000);
    CHECK(peak(t, 0) > 500);
    size_t longest = 0, run = 0;
    for (size_t i = 2; i < t.size(); i += 2) // the left channel's runs of one sign
    {
        run = (t[i] >= 0) == (t[i - 2] >= 0) ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    CHECK(longest < 40);
    if (longest >= 40)
        std::printf("  a run of %zu frames of one sign: the opening played again\n", longest);
    hz = crossings_hz(t, 0);
    CHECK(hz > 950 && hz < 1050);
    if (!(hz > 950 && hz < 1050))
        std::printf("  the loop: %.1f Hz\n", hz);
    CHECK_EQ(k.count(F::EV_VOICE_DONE), 0u); // looped: it plays on
}

namespace
{
    /// What a run of PLAYs came to: each one's status, in order, and the voices taken over for them.
    struct Plays
    {
        std::vector<uint8_t> status;
        size_t stolen{0};
    };
    /// On firmware `fw`: three one-shots of three 30 KB samples playing (a 32 KB table each), then eight looped
    /// plays of a 1 KB sample whose loop starts after its first byte (512 to 1,024); then, with the card's 16 sample
    /// voices all playing that one looped, 20 more of it, each taking a voice over.
    Plays looped_short_plays(S::Firmware fw)
    {
        Card k(fw);
        Plays out;
        for (uint16_t n = 0; n < 3; ++n)
        {
            CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(30 + n), le32(30720), {0, 0}, le16(8000), le32(0), le32(0)}),
                            square(30720, 64))
                         .status,
                     0);
            CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{uint8_t(1 + n), 1}, le16(30 + n), le16(0), {0}, le16(0), le16(0),
                                                     le16(0)})),
                     0);
            CHECK_EQ(k.status(F::DP_PLAY, {uint8_t(1 + n), 255, 128, 1, 0, 0, 2}), 0); // 3.84 s each at 8,000 Hz
        }
        CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(40), le32(1024), {0, 0}, le16(8000), le32(512), le32(1024)}),
                        square(1024, 32))
                     .status,
                 0);
        CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{9, 1}, le16(40), le16(0), {1}, le16(0), le16(0), le16(0)})), 0);
        for (int i = 0; i < 8; ++i)
            out.status.push_back(k.status(F::DP_PLAY, {9, 255, 128, 1, 0, 0, 2}));
        CHECK_EQ(k.status(F::DP_VOICE_STOP, {0}), 0); // every voice
        run_ms(k.c, 20);
        k.take();
        k.drop(F::EV_VOICE_STOLEN);
        for (int i = 0; i < 16 + 20; ++i)
            out.status.push_back(k.status(F::DP_PLAY, {9, 255, 128, 1, 0, 0, 2}));
        out.stolen = k.count(F::EV_VOICE_STOLEN);
        return out;
    }
} // namespace

TEST(looped_short_samples_fit_as_before)
{
    // Firmware 1.1 plays a looped short sample whose loop starts after its first byte on a ring of the voice's own
    // (issue 187), so it must fit where firmware 1.0's one table of it does: the plays that succeed, and the voices
    // taken over for them, are 1.0's.
    const Plays one = looped_short_plays(S::FW_1_0), two = looped_short_plays(S::FW_1_1);
    CHECK_EQ(one.status.size(), two.status.size());
    for (size_t i = 0; i < std::min(one.status.size(), two.status.size()); ++i)
        if (one.status[i] != two.status[i])
        {
            std::printf("  play %zu: firmware 1.0 says %u, 1.1 %u\n", i, unsigned{one.status[i]}, unsigned{two.status[i]});
            CHECK(false);
            break;
        }
    CHECK(one.stolen > 0); // the case takes voices over at all
    CHECK_EQ(one.stolen, two.stolen);
}

TEST(a_one_shot_long_sample_ends_at_its_end)
{
    // Firmware 1.1: a one-shot play of a long sample that has loop points plays to its last byte and ends there, with
    // VOICE_DONE; its loop is for looped plays. 40 KB at 16,000 Hz: 2.56 s, its loop 36,864 to 40,960.
    Card k(S::FW_1_1);
    CHECK_EQ(k.load(F::DP_SAMPLE_LOAD, cat({le16(20), le32(40960), {0, 0}, le16(16000), le32(36864), le32(40960)}),
                    square(40960, 64))
                 .status,
             0);
    CHECK_EQ(k.status(F::DP_EFFECT_DEF, cat({{5, 1}, le16(20), le16(0), {0}, le16(0), le16(0), le16(0)})), 0);
    CHECK_EQ(k.call(F::DP_PLAY, {5, 255, 128, 1, 0, 0, 2}, 0x33).status, 0);
    auto t = k.tap(F::SRC_EFFECTS, 200);
    CHECK(peak(t, 0) > 500);
    CHECK(k.until_event(F::EV_VOICE_DONE)); // at its end, 2.56 s
    CHECK_EQ(k.first(F::EV_VOICE_DONE).tag, 0x33);
    t = k.tap(F::SRC_EFFECTS, 200);
    CHECK(peak(t, 0) < 50); // and silent after it
}

TEST(the_machine_line)
{
    std::string error;
    const std::string oo2 = "cpu w65c816s\nnorthbridge oo2\nram 000000-1FFFFF\n";
    auto m = Machine::build(oo2 + "dpsound A000-AFFF space=io name=sound irq drq\n", "s.machine", {}, error);
    REQUIRE(m != nullptr);
    CHECK(m->find<S>() != nullptr);
    CHECK(Machine::build(oo2 + "dpsound A000-A07F space=io\n", "s.machine", {}, error) == nullptr);
    CHECK(error.find("dpsound: want a module's 4 KB block") != std::string::npos);
    CHECK(Machine::build(oo2 + "dpsound A000-AFFF space=io memsize=8\n", "s.machine", {}, error) == nullptr);
    const std::string oo1 = "cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n";
    CHECK(Machine::build(oo1 + "dpsound A000-AFFF space=io\n", "s.machine", {}, error) == nullptr);
}

int main() { return run_all(); }
