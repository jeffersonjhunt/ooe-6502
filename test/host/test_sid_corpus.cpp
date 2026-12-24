/**
 * @file test_sid_corpus.cpp
 * @brief Real `.sid` tunes, from the owner's fixtures, on the card.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A sample of the `.sid` files under fixtures/SIDs, subfolders included
 * (gitignored: the tunes are their composers'; the owner's HVSC copy is
 * tens of thousands), is played: SID_COUNT of them (12; 0 for all), picked
 * by SID_SEED (printed; 1 if unset, so every run plays the same sample: set it to sample others).
 * SID_SHARD=i/n keeps every n-th of those from the i-th (0-based), so a
 * sweep of them all (SID_COUNT=0) can run as n processes.
 * A PSID with a play routine must be called first within two frames of
 * init's return for a VBI song (a CIA song's timer is the tune's to set, so
 * its first call only has to come); the test sees init return as the 6510
 * fetching the stub's instruction after its JSR (SidPlan::returned). Then
 * play must be called on time for two seconds from that call (VBI: 50 or
 * 60 a second, less one for the host's polling and at most two over; CIA:
 * at least once). Init's own length isn't the card's doing (some take over
 * a second, as on a C64), and the window starts at the first call, not at
 * the start, because the frames init spans with interrupts held off fold
 * into one. Its 6510 must not jam, and it must be heard within ten seconds (some open with seconds of silence): the card's audio,
 * in windows of 1,024 samples at 22,050 Hz, must swing by more than 0.01
 * RMS about its mean in five windows anywhere in the run, so a single click
 * (the volume turned up) isn't a sound but a voice gated apart from its
 * waveform is, and so are volume-register writes repeated (a 6581 plays
 * digis that way) and short staccato notes. RSIDs and
 * PSIDs that install their own interrupt are run too, to show they don't
 * jam; many need more of the VIC-II than the card has, so silence isn't a
 * failure for them. Nor for a PSID that turns the VIC-II's raster interrupt
 * on itself (a write of bit 0 to $D01A, seen on the 6510's bus) and is then
 * never played by the stub, as long as it takes no more than 8 interrupts a
 * frame (a storm, which the card's frame makes of a tune that took $FFFE and
 * can't acknowledge it, fails): it is judged as a play-0 tune, and counted;
 * one the stub does play is judged as any other. RSIDs that are BASIC
 * programs, which plan_sid refuses, are skipped and counted. The rule
 * itself is checked on synthetic tunes and on made-up results, fixtures or
 * not; without the fixtures only the sample is skipped. SID_DIR names
 * another folder of tunes instead of fixtures/SIDs.
 *
 * SID_RECORD=path records each tune of the sample (the baseline the sound
 * device's corpus is compared with: hw/oodos.md, "Sound card revision 3, as built", S0 and
 * answer 2) into `path`, a line a tune, outside the repo since it names the
 * tunes. Over the run's first two seconds of the 6510's clock from its reset
 * (every run lasts that long unless it jams): a hash of the 6510's SID writes
 * (each its cycle from the reset, address and value), their count, the play
 * calls (the stub's $DE00 writes), a hash of each chip's own output (the
 * card's chip tap at 22,050 Hz, before the output stage) and one of the final
 * mix, and whether the spec's 6510 map would send any of those writes to
 * another chip than today's decode does. The audio is kept on for the two
 * seconds, which changes no result (a chip clocked with or without its
 * output stage runs alike).
 *
 * The device mode (hw/oodos.md, "Sound card revision 3, as built", S4): each tune of the
 * sample played on the sound card's revision 3 (sound_card3.h) by its
 * records, TUNE_LOAD with the file through DATA and TUNE_PLAY, and judged by
 * the same rule. Both modes run the sample by default; SID_DEVICE=1 runs the
 * device's alone and SID_DEVICE=0 the register path's alone. With
 * SID_COMPARE=path (SID_RECORD's file from the register path), each tune's
 * device record is compared with it in the owner's answer 2's sense: the
 * 6510's SID writes, their count, the play calls and SID A's output the same,
 * and SID B's for a two-SID tune (a one-SID tune leaves it to effects now);
 * the final mix is new by decision, so its hash is counted, not compared.
 */

#include "harness.h"
#include "test_support.h"

#include "bus_cycle.h"
#include "sid_file.h"
#include "sound_card.h"
#include "sound_card3.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    /// Where the tunes are: SID_DIR, else fixtures/SIDs.
    const std::string FOLDER = [] {
        const char *dir = std::getenv("SID_DIR");
        return dir && *dir ? std::string(dir) : std::string(EMU_FIXTURE_DIR) + "/SIDs";
    }();

    /// Every tune under FOLDER, as paths relative to it, sorted.
    std::vector<std::string> tunes()
    {
        namespace fs = std::filesystem;
        std::vector<std::string> names;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(FOLDER, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec))
        {
            const std::string n = it->path().filename().string();
            if (it->is_regular_file(ec) && n.size() > 4 &&
                (n.substr(n.size() - 4) == ".sid" || n.substr(n.size() - 4) == ".SID"))
                names.push_back(fs::relative(it->path(), FOLDER, ec).string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    /// A tune's id: FNV-1a (64 bits) of its path relative to FOLDER, 16 hex digits. The lists and the logs say
    /// this, never the tune's name (AGENTS.md: the fixtures are never named).
    std::string tune_id(const std::string &name)
    {
        uint64_t h = 0xcbf29ce484222325ull;
        for (const unsigned char c : name)
            h = (h ^ c) * 0x100000001b3ull;
        char id[17];
        std::snprintf(id, sizeof id, "%016llx", static_cast<unsigned long long>(h));
        return id;
    }

    unsigned long env_or(const char *name, unsigned long dflt)
    {
        const char *v = std::getenv(name);
        return v && *v ? std::strtoul(v, nullptr, 0) : dflt;
    }

    /// SID_COUNT of `all` (0: every one), chosen by SID_SEED, in path order.
    std::vector<std::string> sample(std::vector<std::string> all)
    {
        const unsigned long count = env_or("SID_COUNT", 12);
        const unsigned long seed = env_or("SID_SEED", 1); // fixed by default: another only when asked
        std::printf("  %zu tunes; SID_SEED=%lu SID_COUNT=%lu\n", all.size(), seed, count);
        if (count != 0 && count < all.size())
        {
            std::mt19937 rng(static_cast<std::mt19937::result_type>(seed));
            std::shuffle(all.begin(), all.end(), rng);
            all.resize(count);
            std::sort(all.begin(), all.end());
        }
        unsigned long i = 0, n = 1;
        if (const char *shard = std::getenv("SID_SHARD"); shard && *shard)
        {
            if (std::sscanf(shard, "%lu/%lu", &i, &n) != 2 || n == 0 || i >= n)
            {
                std::printf("  SID_SHARD=%s: not i/n with i < n\n", shard);
                return {};
            }
            std::vector<std::string> kept;
            for (size_t k = i; k < all.size(); k += n)
                kept.push_back(all[k]);
            all = std::move(kept);
            std::printf("  SID_SHARD=%lu/%lu: %zu of them\n", i, n, all.size());
        }
        return all;
    }

    /// One tune's record (SID_RECORD): FNV-1a hashes over the run's first `window` clocks of the 6510.
    struct Record
    {
        static constexpr uint64_t BASIS = 0xCBF29CE484222325ull, PRIME = 0x100000001B3ull;
        uint64_t window{0};           ///< SID clocks from the 6510's reset
        uint64_t writes_hash{BASIS};  ///< (cycle from the reset, address, value) of each SID write
        uint64_t writes{0};
        uint64_t calls{0};            ///< the stub's play calls: its writes to the mailbox ($DE00)
        uint64_t chip_hash[2]{BASIS, BASIS};
        uint64_t mix_hash{BASIS};
        size_t chip_samples{0}, mix_samples{0}; ///< audio samples hashed
        bool map_moves{false};        ///< the spec's 6510 map would send a write to another chip
        bool reset_seen{false};
        uint64_t reset_at{0};         ///< the 6510's cycle at its reset's vector read
        static void mix_in(uint64_t &h, const void *p, size_t n)
        {
            const auto *b = static_cast<const unsigned char *>(p);
            for (size_t i = 0; i < n; ++i)
                h = (h ^ b[i]) * PRIME;
        }
    };

    /// Under the spec's map (hw/design.md, "How the firmware shares the chips"): with one SID,
    /// $D400-$D7FF all SID A; with two, the second at the header's address, the rest SID A. Today's decode
    /// (SoundCard::sid_at): SID B at $D420 (or $D500 for a header that names it) whatever the tune.
    bool spec_map_moves(const SidFile &f, uint16_t addr)
    {
        const uint16_t today_b = f.sid2 == 0xD500 ? 0xD500 : 0xD420;
        const bool today = addr >= today_b && addr < today_b + 0x20;
        const bool spec = f.sid2 != 0 && addr >= f.sid2 && addr < f.sid2 + 0x20;
        return today != spec;
    }

    struct Result
    {
        std::string error;
        bool jammed{false};
        unsigned frames{0}; ///< in the `on_time` clocks from the first
        uint64_t from{0};   ///< the first frame, in clocks from the start (0: none); printed only
        int64_t late{-1};   ///< SID clocks from init's return to the first frame (0: it came first; -1: no frame)
        bool sounded{false};
        bool own_raster{false}; ///< it turned the VIC-II's raster interrupt on ($D01A bit 0) itself
        uint64_t irqs{0};       ///< interrupt entries: reads of the vector at $FFFE
        uint64_t clocks{0};     ///< how long it ran
    };

    /// Watches the 6510: a write of bit 0 to $D01A with I/O in, each IRQ
    /// vector pull, and init's return: the opcode fetch at the address in the
    /// stub that init's RTS lands on (SidPlan::returned).
    struct Watch : CycleObserver
    {
        const SoundCard &card;
        const uint16_t returned_to;
        bool raster{false};
        uint64_t irqs{0};
        bool returned{false};
        uint64_t returned_at{0}; ///< in SID clocks
        Record *rec{nullptr};    ///< SID_RECORD's, or none
        const SidFile *file{nullptr};
        uint64_t mailbox{0};     ///< the stub's writes to the mailbox ($DE00): a play call each
        Watch(const SoundCard &c, uint16_t at) : card(c), returned_to(at) {}
        void on_cycle(const BusCycle &c) override
        {
            if (rec)
                record(c);
            if (c.write && c.addr == 0xD01A && (c.data & 0x01) && card.io_visible())
                raster = true;
            if (!c.write && c.vector_pull && c.addr == 0xFFFE)
                ++irqs;
            if (c.write && c.addr == 0xDE00 && card.io_visible())
                ++mailbox;
            if (c.sync && c.addr == returned_to && !returned)
                returned = true, returned_at = card.sid_clocks();
        }
        void record(const BusCycle &c)
        {
            if (!c.write && c.vector_pull && c.addr == 0xFFFC)
                rec->reset_seen = true, rec->reset_at = c.cycle;
            if (!rec->reset_seen || !c.write || !card.io_visible() || c.cycle - rec->reset_at >= rec->window)
                return;
            if (c.addr >= 0xD400 && c.addr < 0xD800)
            {
                const uint64_t at = c.cycle - rec->reset_at;
                Record::mix_in(rec->writes_hash, &at, sizeof at);
                Record::mix_in(rec->writes_hash, &c.addr, sizeof c.addr);
                Record::mix_in(rec->writes_hash, &c.data, sizeof c.data);
                ++rec->writes;
                rec->map_moves = rec->map_moves || spec_map_moves(*file, c.addr);
            }
            else if (c.addr == 0xDE00)
                ++rec->calls;
        }
    };

    /// The audio's samples so far into `rec`, to its window: each chip's (the chip tap) and the mix's.
    void record_audio(const std::vector<float> &chips, Record &rec, const float *mix, size_t frames, size_t most)
    {
        for (size_t i = 0; i + 1 < chips.size() && rec.chip_samples < most; i += 2, ++rec.chip_samples)
            for (unsigned n = 0; n < 2; ++n)
                Record::mix_in(rec.chip_hash[n], &chips[i + n], sizeof(float));
        for (size_t i = 0; i < frames && rec.mix_samples < most; ++i, ++rec.mix_samples)
            Record::mix_in(rec.mix_hash, mix + 2 * i, 2 * sizeof(float));
    }
    bool recorded(const Record *rec, size_t most) { return !rec || (rec->chip_samples >= most && rec->mix_samples >= most); }

    /// Audio: windows of WINDOW samples at RATE; a tune has sounded once LOUD
    /// of them, anywhere in the run, swing by more than LEVEL RMS about their
    /// mean. One click (the volume turned up) makes one or two, so isn't a
    /// sound; volume writes repeated are, as on a 6581 (digis), and so are
    /// staccato notes, whose windows are loud a few at a time.
    constexpr uint32_t RATE = 22050;
    constexpr size_t WINDOW = 1024;
    constexpr unsigned LOUD = 5;
    constexpr double LEVEL = 0.01;

    /// To `on_time` clocks past the first frame (or past the start, without
    /// one), then on until it sounds, to `most`.
    /// With `rec`, the run is also recorded (SID_RECORD), over rec->window clocks.
    Result play(const SidFile &f, uint64_t on_time, uint64_t most, Record *rec = nullptr)
    {
        Result r;
        const auto plan = plan_sid(f, 0, r.error);
        if (!plan)
            return r;
        SoundCard card; // run by its own clocks (advance_clocks()): a host's at the tune's crystal
        card.set_audio_rate(RATE);
        Watch watch(card, plan->returned);
        watch.rec = rec, watch.file = &f;
        const uint32_t hz = f.ntsc() ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ;
        const size_t rec_samples = rec ? static_cast<size_t>(rec->window * RATE / hz) : 0;
        if (rec)
            card.set_chip_tap(true);
        card.set_cpu_observer(&watch);
        start_sid(card, *plan);
        bool first = false;
        std::vector<float> buf(2 * WINDOW);
        std::vector<double> window;
        unsigned loud = 0;
        uint64_t t = 0;
        for (; (t < r.from + on_time || (!r.sounded && t < most)) && !r.jammed; t += 256)
        {
            card.advance_clocks(256);
            if (card.peek(SoundCard::STATUS) & SoundCard::STATUS_TO_HOST)
            {
                card.read(SoundCard::MBIN);
                if (!first)
                {
                    first = true, r.from = t;
                    const uint64_t now = card.sid_clocks();
                    r.late = watch.returned ? static_cast<int64_t>(now - watch.returned_at) : 0;
                }
                r.frames += t < r.from + on_time ? 1 : 0;
            }
            r.jammed = card.cpu().state() == Cpu6502::State::Stopped;
            const bool recording = !recorded(rec, rec_samples);
            for (size_t n; (!r.sounded || recording) && (n = card.take_audio(buf.data(), WINDOW)) > 0;)
            {
                if (recording)
                    record_audio(card.take_chip_tap(), *rec, buf.data(), n, rec_samples);
                for (size_t i = 0; i < n && !r.sounded; ++i)
                {
                    window.push_back(double{buf[2 * i]} + buf[2 * i + 1]); // both SIDs: some 2SID tunes start on B alone
                    if (window.size() < WINDOW)
                        continue;
                    double mean = 0, sq = 0;
                    for (const double v : window)
                        mean += v;
                    mean /= WINDOW;
                    for (const double v : window)
                        sq += (v - mean) * (v - mean);
                    loud += std::sqrt(sq / WINDOW) > LEVEL ? 1 : 0;
                    window.clear();
                    r.sounded = loud >= LOUD;
                }
            }
            if (r.sounded && card.audio_rate() && recorded(rec, rec_samples))
                card.set_audio_rate(0); // heard (and recorded): the rest needs no sound, which costs
        }
        card.set_cpu_observer(nullptr);
        r.own_raster = watch.raster;
        r.irqs = watch.irqs;
        r.clocks = t;
        return r;
    }

    /// The device mode's play(): the same run and rule, on revision 3 by its records. The 6510's reset is the
    /// run's start, as start_sid()'s is play()'s.
    Result play_device(const SidFile &f, const std::vector<uint8_t> &file, uint64_t on_time, uint64_t most,
                       Record *rec = nullptr)
    {
        Result r;
        const auto plan = plan_sid(f, 0, r.error); // what the card plans too: for init's return address
        if (!plan)
            return r;
        const uint32_t hz = f.ntsc() ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ;
        SoundCard3 dev;
        BareClock host(hz); // a host whose cycle is a SID clock
        dev.set_adc_rate(RATE); // the chips' samples at the recorder's rate, as play()'s card makes them
        dev.set_audio_rate(RATE);
        dev.set_adc_copy(rec != nullptr);
        // Waits on the card, a SID clock at a time; a second of them at most (only how long before it counts as never).
        auto until = [&](auto done) {
            for (uint64_t i = 0; i < hz && !done(); ++i)
                host.run(dev, 1);
            return done();
        };
        // The events as they come: each one's kind and body; a reply's tag first in its body, XFERDONE's status at 6.
        std::vector<std::pair<uint8_t, std::vector<uint8_t>>> events;
        auto drain = [&] {
            while (dev.peek(SoundCard3::EVTLEN))
            {
                const uint8_t kind = dev.read(SoundCard3::EVT), n = dev.read(SoundCard3::EVT);
                std::vector<uint8_t> body(n);
                for (uint8_t &b : body)
                    b = dev.read(SoundCard3::EVT);
                events.emplace_back(kind, std::move(body));
            }
        };
        auto event = [&](uint8_t kind) -> const std::vector<uint8_t> * {
            drain();
            for (const auto &[k, body] : events)
                if (k == kind && body.size() >= 2)
                    return &body;
            return nullptr;
        };
        if (!until([&] { return (dev.peek(SoundCard3::STATUS) & SoundCard3::STATUS_READY) != 0; }))
        {
            r.error = "the card not up";
            return r;
        }
        auto put = [&](std::initializer_list<uint8_t> rec_bytes) {
            for (const uint8_t b : rec_bytes)
                dev.write(SoundCard3::CMD, b);
        };
        const uint32_t len = static_cast<uint32_t>(file.size());
        put({SoundFw::TUNE_LOAD, 4, 1, 0, static_cast<uint8_t>(len), static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len >> 16)});
        // TUNE_LOAD's reply (tag 1): its transfer open with it, or the load refused.
        if (!until([&] { return event(SoundFw::EV_REPLY) != nullptr; }))
        {
            r.error = "no reply to TUNE_LOAD";
            return r;
        }
        if (const uint8_t st = (*event(SoundFw::EV_REPLY))[1]; st != 0 || !(dev.peek(SoundCard3::STATUS) & SoundCard3::STATUS_XFER))
        {
            r.error = "TUNE_LOAD refused, status " + std::to_string(st);
            return r;
        }
        for (const uint8_t b : file)
            dev.write(SoundCard3::DATA, b);
        if (dev.data_dropped())
        {
            r.error = "DATA dropped";
            return r;
        }
        // XFERDONE: the file checked and taken, or refused (its status).
        if (!until([&] { return event(SoundFw::EV_XFERDONE) != nullptr; }))
        {
            r.error = "no XFERDONE";
            return r;
        }
        if (const std::vector<uint8_t> &done = *event(SoundFw::EV_XFERDONE); done.size() < 7 || done[6] != 0)
        {
            r.error = "the load refused at XFERDONE, status " + std::to_string(done.size() < 7 ? 0xFF : done[6]);
            return r;
        }
        SoundCard &card = dev.chips();
        Watch watch(card, plan->returned);
        watch.rec = rec, watch.file = &f;
        const size_t rec_samples = rec ? static_cast<size_t>(rec->window * RATE / hz) : 0;
        dev.set_cpu_observer(&watch);
        const uint64_t starts = dev.tune_starts();
        put({SoundFw::TUNE_PLAY, 9, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        for (int i = 0; i < 1000 && dev.tune_starts() == starts; ++i)
            host.run(dev, 1);
        if (dev.tune_starts() == starts)
        {
            r.error = "TUNE_PLAY didn't start it";
            dev.set_cpu_observer(nullptr);
            return r;
        }
        dev.take_adc_copy(); // before the start: not the tune's
        std::vector<float> buf(2 * WINDOW);
        while (dev.take_audio(buf.data(), WINDOW) > 0)
        {
        }
        bool first = false;
        uint64_t seen = 0;
        std::vector<double> window;
        unsigned loud = 0;
        uint64_t t = 0;
        for (; (t < r.from + on_time || (!r.sounded && t < most)) && !r.jammed; t += 256)
        {
            host.run(dev, 256);
            if (watch.mailbox != seen)
            {
                seen = watch.mailbox;
                if (!first)
                {
                    first = true, r.from = t;
                    const uint64_t now = card.sid_clocks();
                    r.late = watch.returned ? static_cast<int64_t>(now - watch.returned_at) : 0;
                }
                r.frames += t < r.from + on_time ? 1 : 0;
            }
            r.jammed = card.cpu().state() == Cpu6502::State::Stopped;
            const bool recording = !recorded(rec, rec_samples);
            for (size_t n; (!r.sounded || recording) && (n = dev.take_audio(buf.data(), WINDOW)) > 0;)
            {
                if (recording)
                    record_audio(dev.take_adc_copy(), *rec, buf.data(), n, rec_samples);
                for (size_t i = 0; i < n && !r.sounded; ++i)
                {
                    window.push_back(double{buf[2 * i]} + buf[2 * i + 1]);
                    if (window.size() < WINDOW)
                        continue;
                    double mean = 0, sq = 0;
                    for (const double v : window)
                        mean += v;
                    mean /= WINDOW;
                    for (const double v : window)
                        sq += (v - mean) * (v - mean);
                    loud += std::sqrt(sq / WINDOW) > LEVEL ? 1 : 0;
                    window.clear();
                    r.sounded = loud >= LOUD;
                }
            }
            if (r.sounded && dev.adc_rate() && recorded(rec, rec_samples))
            {
                dev.set_adc_rate(0); // heard (and recorded): the rest needs no sound
                dev.set_audio_rate(0);
            }
        }
        dev.set_cpu_observer(nullptr);
        r.own_raster = watch.raster;
        r.irqs = watch.irqs;
        r.clocks = t;
        return r;
    }

    /// Interrupts a frame a tune may take when judged only on running: a
    /// multi-speed player or a raster split takes a few (8 covers an 8x
    /// tune); a source no one acknowledges, such as the card's frame for a
    /// tune that has taken $FFFE, takes hundreds.
    constexpr uint64_t IRQS_A_FRAME = 8;

    /// Frames the card may take, from init's return, to a VBI song's first
    /// play call: the frame then pending, and play's own run. A CIA song is
    /// judged only on being called: its rate is the tune's timer and play
    /// together (one in the samples keeps the KERNAL's 60 Hz timer but runs
    /// a play of about 8.7 frames, so is called about every 9.2), and CIA 1's
    /// timer itself is checked in test_sound.
    constexpr uint64_t LATE_FRAMES = 2;

    /// The rule. A PSID with a play routine must be called first within
    /// LATE_FRAMES frames of init's return (a VBI song; a CIA song at all) (however long init itself runs, as
    /// on a C64), then on time for the window (a VBI song neither late nor
    /// more than twice over), and must sound; unless the stub never called
    /// it because it took the raster interrupt itself (like a play-0 tune,
    /// which needs more VIC-II than the card has) and its interrupts stayed
    /// in bounds. Every tune must start and not jam.
    bool passes(const SidFile &f, const Result &r)
    {
        if (!r.error.empty() || r.jammed)
            return false;
        const uint32_t frame = f.ntsc() ? SoundCard::FRAME_NTSC : SoundCard::FRAME_PAL;
        if (!f.play)
            return true;
        if (r.own_raster && r.frames == 0)
            return r.irqs <= IRQS_A_FRAME * (r.clocks / frame + 1);
        const bool cia = f.cia_timed(f.start_song);
        const unsigned rate = f.ntsc() ? 60 : 50;
        const unsigned want = cia ? 1 : 2 * rate - 1;
        const bool started = r.late >= 0 && (cia || static_cast<uint64_t>(r.late) <= LATE_FRAMES * frame);
        return r.frames >= want && (cia || r.frames <= 2 * rate + 2) && started && r.sounded;
    }

    /// A PSID: load and init $1000, play $1000 + `play_at`, PAL; VBI, or on the CIA.
    SidFile synthetic(std::vector<uint8_t> code, uint16_t play_at, bool cia = false)
    {
        std::vector<uint8_t> b(0x7C, 0);
        b[0] = 'P', b[1] = 'S', b[2] = 'I', b[3] = 'D', b[5] = 2, b[7] = 0x7C;
        b[0x08] = 0x10, b[0x0A] = 0x10, b[0x0C] = static_cast<uint8_t>(0x10 + (play_at >> 8)), b[0x0D] = static_cast<uint8_t>(play_at);
        b[0x0F] = 1, b[0x11] = 1, b[0x15] = cia ? 1 : 0, b[0x77] = 0x14;
        b.insert(b.end(), code.begin(), code.end());
        std::string error;
        const auto f = parse_sid(b, error);
        CHECK(f.has_value());
        return f ? *f : SidFile{};
    }

    void run_rule(const char *what, const SidFile &f, bool want_pass)
    {
        const Result r = play(f, 2ull * SoundCard::PAL_HZ, 10ull * SoundCard::PAL_HZ);
        std::printf("  %s: %u frames from %.2f s (%.2f frames after init), %llu IRQs, %s, %s\n", what, r.frames,
                    static_cast<double>(r.from) / SoundCard::PAL_HZ, static_cast<double>(r.late) / SoundCard::FRAME_PAL,
                    static_cast<unsigned long long>(r.irqs),
                    r.sounded ? "sounded" : "silent", passes(f, r) ? "passes" : "fails");
        CHECK_EQ(passes(f, r), want_pass);
    }

    /// init's start: volume up, voice 1 a gated sawtooth (sustain 15).
    const std::vector<uint8_t> SAW = {0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0xA9, 0x20, 0x8D, 0x01, 0xD4,
                                      0xA9, 0xF0, 0x8D, 0x06, 0xD4, 0xA9, 0x21, 0x8D, 0x04, 0xD4};

    std::vector<uint8_t> operator+(std::vector<uint8_t> a, const std::vector<uint8_t> &b)
    {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    }
} // namespace

TEST(the_rule_fails_a_silent_tune_and_passes_a_sounding_one)
{
    // init: volume up, RTS; play (at $1006): RTS. On time, never a voice:
    // one click, which must not count as a sound.
    run_rule("volume up, no voice", synthetic({0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0x60, 0x60}, 6), false);
    run_rule("a gated sawtooth", synthetic(SAW + std::vector<uint8_t>{0x60, 0x60}, 21), true);
    // Gate and waveform never written together: init gates voice 1 with no
    // waveform (attack 0, sustain 15, release 15); from the third play call,
    // when the attack has long reached full, play writes a sawtooth without
    // the gate, so the voice sounds through its slow release.
    // play: INC $C000, LDA $C000, CMP #3, BCC out, LDA #$20, STA $D404, out: RTS.
    run_rule("gate and waveform written apart",
             synthetic({0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0xA9, 0x20, 0x8D, 0x01, 0xD4, 0xA9, 0x00, 0x8D, 0x05, 0xD4, 0xA9, 0xFF,
                        0x8D, 0x06, 0xD4, 0xA9, 0x01, 0x8D, 0x04, 0xD4, 0x60, //
                        0xEE, 0x00, 0xC0, 0xAD, 0x00, 0xC0, 0xC9, 0x03, 0x90, 0x05, 0xA9, 0x20, 0x8D, 0x04, 0xD4, 0x60},
                       26),
             true);
    // init runs about 8 frames (LDX #123: DEY 256 times each) before it
    // returns: the window starts at the first call, so it is on time.
    run_rule("an init of 8 frames",
             synthetic(SAW + std::vector<uint8_t>{0xA2, 0x7B, 0xA0, 0x00, 0x88, 0xD0, 0xFD, 0xCA, 0xD0, 0xF8, 0x60, 0x60}, 31),
             true);
    // ...and so is one of 1.3 s (LDX #0 x 4), as such an init would be on a C64.
    run_rule("an init of 1.3 s",
             synthetic(SAW + std::vector<uint8_t>{0xA9, 0x04, 0x85, 0x40, 0xA2, 0x00, 0xA0, 0x00, 0x88, 0xD0, 0xFD, 0xCA,
                                                  0xD0, 0xF8, 0xC6, 0x40, 0xD0, 0xF2, 0x60, 0x60},
                       39),
             true);
    // A CIA song whose init sets the timer to $FFFF (3.3 frames): its first
    // call comes when its timer says, past the VBI limit. LDA #$FF STA $DC04 STA $DC05,
    // LDA #$11 STA $DC0E (loaded now, so the first period is the slow one).
    run_rule("a CIA song with a slow timer",
             synthetic(SAW + std::vector<uint8_t>{0xA9, 0xFF, 0x8D, 0x04, 0xDC, 0x8D, 0x05, 0xDC, 0xA9, 0x11, 0x8D, 0x0E, 0xDC,
                                                  0x60, 0x60},
                       34, true),
             true);
    // A card that never starts the frames after init: here init turns FRAMEEN off ($DE04 = 0).
    run_rule("no frame after init (FRAMEEN off)", synthetic(SAW + std::vector<uint8_t>{0xA9, 0x00, 0x8D, 0x04, 0xDE, 0x60, 0x60}, 26),
             false);
    // Twice a frame, as the host sees it: play also writes the mailbox and waits
    // 600 clocks for the host to take it. STA $DE00, LDX #120, DEX, BNE, RTS.
    run_rule("two sync points a frame",
             synthetic(SAW + std::vector<uint8_t>{0x60, 0x8D, 0x00, 0xDE, 0xA2, 0x78, 0xCA, 0xD0, 0xFD, 0x60}, 21), false);
    // A tune that takes the raster interrupt itself: init sets $D01A and its
    // own $FFFE (an RTI) and stays with I set, so the stub never plays and no
    // interrupt comes; it runs, so passes.
    run_rule("its own raster interrupt",
             synthetic({0xA9, 0x01, 0x8D, 0x1A, 0xD0, 0xA9, 0x12, 0x8D, 0xFE, 0xFF, 0xA9, 0x10, 0x8D, 0xFF, 0xFF, 0x4C,
                        0x0F, 0x10, 0x40, 0x60},
                       0x13),
             true);
    // A tune with its own $FFFE entry that passes on KERNAL-style: PHA TXA
    // PHA TYA PHA, JMP ($0314), the stub's handler. It plays once a frame.
    // init: the saw, $FFFE -> $1020, RTS. play ($101F): RTS.
    run_rule("chained $FFFE",
             synthetic(SAW + std::vector<uint8_t>{0xA9, 0x20, 0x8D, 0xFE, 0xFF, 0xA9, 0x10, 0x8D, 0xFF, 0xFF, 0x60, 0x60,
                                                  0x48, 0x8A, 0x48, 0x98, 0x48, 0x6C, 0x14, 0x03},
                       31),
             true);
    // A tune whose own $FFFE handler (an RTI) neither passes on to $0314 nor
    // clears $DE03: the pending frame storms it, a limit of the card.
    run_rule("its own raster interrupt, storming",
             synthetic({0xA9, 0x01, 0x8D, 0x1A, 0xD0, 0xA9, 0x13, 0x8D, 0xFE, 0xFF, 0xA9, 0x10, 0x8D, 0xFF, 0xFF, 0x58, 0x4C,
                        0x10, 0x10, 0x40, 0x60},
                       0x14),
             false);
    run_rule("its own raster interrupt, jamming",
             synthetic({0xA9, 0x01, 0x8D, 0x1A, 0xD0, 0xA9, 0x11, 0x8D, 0xFE, 0xFF, 0xA9, 0x10, 0x8D, 0xFF, 0xFF, 0x02,
                        0x40, 0x60},
                       0x12),
             false);
    run_rule("$D01A on, played, silent", synthetic({0xA9, 0x01, 0x8D, 0x1A, 0xD0, 0x60, 0x60}, 6), false);
}

TEST(the_rule_bounds_a_vbi_songs_first_call_after_init)
{
    // Results as play() would make them: on time, heard; only `late` differs.
    const SidFile f = synthetic({0x60, 0x60}, 1);
    Result r;
    r.frames = 101, r.sounded = true, r.irqs = 101, r.clocks = 2 * SoundCard::PAL_HZ;
    r.late = static_cast<int64_t>(1.9 * SoundCard::FRAME_PAL);
    CHECK(passes(f, r));
    r.late = 3 * SoundCard::FRAME_PAL;
    CHECK(!passes(f, r));
    r.late = -1; // never a call after init
    CHECK(!passes(f, r));
    r.late = 3 * SoundCard::FRAME_PAL; // a CIA song: its timer's doing
    SidFile cia = f;
    cia.speed = 1;
    CHECK(passes(cia, r));
}

namespace
{
    Record record_of(const SidFile &f)
    {
        Record rec;
        rec.window = 2ull * SoundCard::PAL_HZ;
        play(f, 2ull * SoundCard::PAL_HZ, 10ull * SoundCard::PAL_HZ, &rec);
        return rec;
    }
} // namespace

TEST(the_recorder_hashes_each_write_with_its_cycle_and_each_chip_s_output)
{
    // Two runs of one tune record alike; a write changed, or the same writes later, records differently.
    // init: the saw, then (play at $1015 + n) RTS; the late one waits about 1,280 clocks first (LDX #0: DEX, BNE).
    const SidFile saw = synthetic(SAW + std::vector<uint8_t>{0x60, 0x60}, 21);
    const SidFile later = synthetic(std::vector<uint8_t>{0xA2, 0x00, 0xCA, 0xD0, 0xFD} + SAW + std::vector<uint8_t>{0x60, 0x60}, 26);
    std::vector<uint8_t> tri = SAW;
    tri[16] = 0x11; // a triangle, not a sawtooth
    const SidFile other = synthetic(tri + std::vector<uint8_t>{0x60, 0x60}, 21);
    const Record a = record_of(saw), b = record_of(saw), c = record_of(later), d = record_of(other);
    std::printf("  %llu writes, %llu play calls, %zu samples; writes %016llx, A %016llx, mix %016llx\n",
                static_cast<unsigned long long>(a.writes), static_cast<unsigned long long>(a.calls), a.chip_samples,
                static_cast<unsigned long long>(a.writes_hash), static_cast<unsigned long long>(a.chip_hash[0]),
                static_cast<unsigned long long>(a.mix_hash));
    CHECK(a.reset_seen);
    CHECK_EQ(a.writes, 4u);
    CHECK(a.calls >= 99 && a.calls <= 101); // 50 a second for two seconds
    CHECK_EQ(a.chip_samples, static_cast<size_t>(2 * RATE));
    CHECK_EQ(a.mix_samples, static_cast<size_t>(2 * RATE));
    CHECK_EQ(a.writes_hash, b.writes_hash);
    CHECK_EQ(a.chip_hash[0], b.chip_hash[0]);
    CHECK_EQ(a.chip_hash[1], b.chip_hash[1]);
    CHECK_EQ(a.mix_hash, b.mix_hash);
    CHECK_EQ(c.writes, a.writes);
    CHECK(c.writes_hash != a.writes_hash); // the same writes, later
    CHECK(d.writes_hash != a.writes_hash); // another value
    CHECK(d.chip_hash[0] != a.chip_hash[0]);
    CHECK(d.mix_hash != a.mix_hash);
    // A one-SID tune: the card copies SID A to SID B (BOTH), so B's own output is A's.
    CHECK_EQ(a.chip_hash[1], a.chip_hash[0]);
    CHECK(!a.map_moves);
    // Under the spec's map a one-SID tune's write to $D420 is SID A's; today it is SID B's.
    CHECK(spec_map_moves(saw, 0xD420));
    CHECK(!spec_map_moves(saw, 0xD440));
}

TEST(the_device_records_a_tune_as_the_register_path_does)
{
    // A synthetic tune, both ways: the 6510's writes, their cycles, the play calls and SID A's output alike.
    // play ($1015): an INC of $D401 (the frequency's high byte) each frame, so the writes move with time.
    const std::vector<uint8_t> code = SAW + std::vector<uint8_t>{0x60, 0xEE, 0x01, 0xD4, 0x60};
    const SidFile f = synthetic(code, 21);
    std::vector<uint8_t> file(0x7C, 0);
    {
        std::vector<uint8_t> b(0x7C, 0);
        b[0] = 'P', b[1] = 'S', b[2] = 'I', b[3] = 'D', b[5] = 2, b[7] = 0x7C;
        b[0x08] = 0x10, b[0x0A] = 0x10, b[0x0C] = 0x10, b[0x0D] = 21, b[0x0F] = 1, b[0x11] = 1, b[0x77] = 0x14;
        b.insert(b.end(), code.begin(), code.end());
        file = b;
    }
    Record a, d;
    a.window = d.window = 2ull * SoundCard::PAL_HZ;
    const Result ra = play(f, 2ull * SoundCard::PAL_HZ, 10ull * SoundCard::PAL_HZ, &a);
    const Result rd = play_device(f, file, 2ull * SoundCard::PAL_HZ, 10ull * SoundCard::PAL_HZ, &d);
    std::printf("  registers: %llu writes %016llx, %llu calls, A %016llx, %zu samples, %u frames, late %lld\n",
                static_cast<unsigned long long>(a.writes), static_cast<unsigned long long>(a.writes_hash),
                static_cast<unsigned long long>(a.calls), static_cast<unsigned long long>(a.chip_hash[0]), a.chip_samples,
                ra.frames, static_cast<long long>(ra.late));
    std::printf("  device:    %llu writes %016llx, %llu calls, A %016llx, %zu samples, %u frames, late %lld%s\n",
                static_cast<unsigned long long>(d.writes), static_cast<unsigned long long>(d.writes_hash),
                static_cast<unsigned long long>(d.calls), static_cast<unsigned long long>(d.chip_hash[0]), d.chip_samples,
                rd.frames, static_cast<long long>(rd.late), rd.error.c_str());
    CHECK(d.reset_seen);
    CHECK_EQ(d.writes, a.writes);
    CHECK_EQ(d.writes_hash, a.writes_hash);
    CHECK_EQ(d.calls, a.calls);
    CHECK_EQ(d.chip_hash[0], a.chip_hash[0]);
    CHECK_EQ(d.chip_samples, a.chip_samples);
    CHECK_EQ(rd.frames, ra.frames);
    CHECK_EQ(rd.late, ra.late);
    CHECK_EQ(passes(f, rd), passes(f, ra));
    CHECK(d.chip_hash[1] != a.chip_hash[1]); // SID B: BOTH's copy on the register path, silent on the device
}

namespace
{
    /// One tune, read from FOLDER and judged by passes(): `why` says what it did when it fails.
    struct Outcome
    {
        std::optional<SidFile> f;
        Result r;
        bool basic{false}; ///< an RSID that needs C64 BASIC, refused by plan_sid (so not played)
        bool ok{false};
        std::string why;
        Record rec;
    };

    /// The record's window: two seconds of the tune's clock, which every run lasts unless it jams.
    uint64_t record_window(const SidFile &f) { return 2ull * (f.ntsc() ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ); }

    /// `o`'s record as SID_RECORD's line: the tune's tune_id(), then tab-separated fields.
    std::string record_line(const std::string &name, const Outcome &o)
    {
        const Record &k = o.rec;
        char line[400];
        std::snprintf(line, sizeof line,
                      "%s\t%s\tsids=%u\tok=%d\twrites=%llu\twh=%016llx\tcalls=%llu\ta=%016llx\tb=%016llx\tmix=%016llx"
                      "\tsamples=%zu\tmap=%d",
                      tune_id(name).c_str(), o.f ? (o.f->rsid ? "RSID" : "PSID") : "-", o.f && o.f->sid2 ? 2u : 1u, o.ok ? 1 : 0,
                      static_cast<unsigned long long>(k.writes), static_cast<unsigned long long>(k.writes_hash),
                      static_cast<unsigned long long>(k.calls), static_cast<unsigned long long>(k.chip_hash[0]),
                      static_cast<unsigned long long>(k.chip_hash[1]), static_cast<unsigned long long>(k.mix_hash),
                      std::min(k.chip_samples, k.mix_samples), k.map_moves ? 1 : 0);
        return line;
    }

    Outcome judge(const std::string &name, bool record = false, bool device = false)
    {
        Outcome o;
        std::ifstream in(FOLDER + "/" + name, std::ios::binary);
        if (!in)
        {
            o.why = "not in " + FOLDER;
            return o;
        }
        const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        std::string error;
        o.f = parse_sid(bytes, error);
        if (!o.f)
        {
            o.why = error;
            return o;
        }
        if (o.f->rsid && (o.f->flags & SidFile::FLAG_BASIC)) // the card has no C64 BASIC
        {
            o.basic = true;
            o.ok = !plan_sid(*o.f, 0, error); // refused, so skipping it hides nothing
            o.why = o.ok ? "" : "a BASIC tune plan_sid takes";
            return o;
        }
        const uint32_t hz = o.f->ntsc() ? SoundCard::NTSC_HZ : SoundCard::PAL_HZ;
        o.rec.window = record_window(*o.f);
        o.r = device ? play_device(*o.f, bytes, 2ull * hz, 10ull * hz, record ? &o.rec : nullptr)
                     : play(*o.f, 2ull * hz, 10ull * hz, record ? &o.rec : nullptr);
        o.ok = passes(*o.f, o.r);
        char line[200];
        std::snprintf(line, sizeof line, "%u frames from %.2f s (%.2f frames after init), %llu IRQs, %s", o.r.frames,
                      static_cast<double>(o.r.from) / hz,
                      static_cast<double>(o.r.late) / (o.f->ntsc() ? SoundCard::FRAME_NTSC : SoundCard::FRAME_PAL),
                      static_cast<unsigned long long>(o.r.irqs), o.r.sounded ? "sounded" : "silent");
        const std::string err = o.r.error + (o.r.jammed ? "jammed" : "");
        o.why = err.empty() ? line : err + ", " + line;
        return o;
    }

    /// sid_known_failures.txt (or `path`, sid_device_known_failures.txt for the device's): the tunes passes()
    /// fails today, tune_id() to what they did (a tab between; '#' a comment). The sample leaves them out;
    /// the_known_failures_still_fail plays them.
    std::map<std::string, std::string> known_failures(const char *path = EMU_SID_KNOWN_FAILURES)
    {
        std::map<std::string, std::string> known;
        std::ifstream in(path);
        for (std::string line; std::getline(in, line);)
        {
            if (line.empty() || line[0] == '#')
                continue;
            const size_t tab = line.find('\t');
            known[line.substr(0, tab)] = tab == std::string::npos ? "" : line.substr(tab + 1);
        }
        return known;
    }
} // namespace

namespace
{
    /// SID_DEVICE: unset both modes, 1 the device's alone, 0 the register path's alone.
    bool mode_runs(bool device)
    {
        const char *v = std::getenv("SID_DEVICE");
        if (!v || !*v)
            return true;
        return (std::string(v) == "1") == device;
    }

    /// A record line's fields, by name ("wh", "a", ...), and its first two (the name, PSID or RSID).
    std::map<std::string, std::string> fields(const std::string &line)
    {
        std::map<std::string, std::string> out;
        size_t at = 0;
        for (int i = 0; at != std::string::npos; ++i)
        {
            const size_t tab = line.find('\t', at);
            const std::string f = line.substr(at, tab == std::string::npos ? std::string::npos : tab - at);
            const size_t eq = f.find('=');
            if (i == 0)
                out["name"] = f;
            else if (eq != std::string::npos)
                out[f.substr(0, eq)] = f.substr(eq + 1);
            at = tab == std::string::npos ? tab : tab + 1;
        }
        return out;
    }

    void run_sample(bool device)
    {
    std::vector<std::string> all = tunes();
    if (all.empty())
    {
        std::printf("  SKIP: no .sid files in %s\n", FOLDER.c_str());
        return;
    }
    const std::map<std::string, std::string> known = known_failures();
    REQUIRE(!known.empty()); // the list read: an empty one would let them all into the sample
    all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string &n) { return known.count(tune_id(n)) != 0; }),
              all.end());
    std::printf("  %zu known failures left out (sid_known_failures.txt)\n", known.size());
    if (device) // and the device's own (T1: the owner's decided ones)
    {
        const std::map<std::string, std::string> dev = known_failures(EMU_SID_DEVICE_KNOWN_FAILURES);
        REQUIRE(!dev.empty());
        all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string &n) { return dev.count(tune_id(n)) != 0; }),
                  all.end());
        std::printf("  %zu more on the device (sid_device_known_failures.txt)\n", dev.size());
    }
    std::printf("  %s\n", device ? "on the device (revision 3, by its records)" : "on the chips' registers (sound_card.h)");
    std::map<std::string, std::map<std::string, std::string>> baseline; // SID_COMPARE's, by tune_id()
    if (const char *path = std::getenv("SID_COMPARE"); device && path && *path)
    {
        std::ifstream in(path);
        for (std::string line; std::getline(in, line);)
        {
            auto f = fields(line);
            baseline[f["name"]] = f;
        }
        REQUIRE(!baseline.empty());
        std::printf("  comparing with %zu records (SID_COMPARE)\n", baseline.size());
    }
    unsigned compared = 0, same = 0, mix_moved = 0, absent = 0;
    std::FILE *out = nullptr;
    if (const char *path = std::getenv("SID_RECORD"); path && *path)
    {
        out = std::fopen(path, "w");
        REQUIRE(out != nullptr);
        std::printf("  recording into SID_RECORD\n");
    }
    unsigned played = 0, ran = 0, basic = 0, raster = 0, moved = 0;
    double latest_vbi = 0, latest_cia = 0; // frames from init's return to the first call
    std::string latest_vbi_name, latest_cia_name;
    for (const std::string &name : sample(all))
    {
        const Outcome o = judge(name, out != nullptr || !baseline.empty(), device);
        if (!o.ok)
            std::printf("  %s\t%s\n", tune_id(name).c_str(), o.why.c_str()); // a line for sid_known_failures.txt
        CHECK(o.ok);
        if (out)
        {
            std::fprintf(out, "%s\n", record_line(name, o).c_str());
            moved += o.rec.map_moves;
        }
        if (!baseline.empty() && o.f && !o.basic)
        {
            const auto it = baseline.find(tune_id(name));
            if (it == baseline.end())
                ++absent;
            else
            {
                auto now = fields(record_line(name, o));
                const auto &was = it->second;
                bool alike = now["wh"] == was.at("wh") && now["writes"] == was.at("writes") &&
                             now["calls"] == was.at("calls") && now["a"] == was.at("a") && now["ok"] == was.at("ok");
                if (was.at("sids") == "2" || now["sids"] == "2")
                    alike = alike && now["b"] == was.at("b");
                ++compared;
                same += alike;
                mix_moved += now["mix"] != was.at("mix");
                if (!alike)
                    std::printf("  %s\tdiffers from its baseline record\n", tune_id(name).c_str());
                CHECK(alike);
            }
        }
        if (!o.f || o.basic)
        {
            basic += o.basic;
            continue;
        }
        const SidFile &f = *o.f;
        const Result &r = o.r;
        if (f.play && r.late >= 0 && !(r.own_raster && r.frames == 0))
        {
            const double frames = static_cast<double>(r.late) / (f.ntsc() ? SoundCard::FRAME_NTSC : SoundCard::FRAME_PAL);
            double &most = f.cia_timed(f.start_song) ? latest_cia : latest_vbi;
            if (frames > most)
                most = frames, (f.cia_timed(f.start_song) ? latest_cia_name : latest_vbi_name) = tune_id(name);
        }
        if (!f.play)
            ++ran;
        else if (r.own_raster && r.frames == 0)
            ++raster;
        else
            ++played;
    }
    std::printf("  %u tunes played, %u run on their own interrupt, %u PSIDs on their own raster interrupt, %u skipped as BASIC programs\n",
                played, ran, raster, basic);
    std::printf("  the first call after init's return: VBI at most %.2f frames (%s), CIA %.2f (%s)\n", latest_vbi,
                latest_vbi_name.c_str(), latest_cia, latest_cia_name.c_str());
    if (out)
    {
        std::fclose(out);
        std::printf("  recorded; %u whose writes the spec's 6510 map would send to another chip\n", moved);
    }
    if (!baseline.empty())
        std::printf("  compared %u: %u alike (writes, play calls, the chips), %u not in the baseline; the final mix new in %u\n",
                    compared, same, absent, mix_moved);
    }
} // namespace

TEST(a_sample_of_the_tunes_plays_or_at_least_runs)
{
    if (!mode_runs(false))
    {
        std::printf("  SKIP: SID_DEVICE=1 (the device's alone)\n");
        return;
    }
    run_sample(false);
}

TEST(a_sample_of_the_tunes_plays_on_the_device)
{
    if (!mode_runs(true))
    {
        std::printf("  SKIP: SID_DEVICE=0 (the register path's alone)\n");
        return;
    }
    run_sample(true);
}

TEST(the_known_failures_still_fail)
{
    // Every tune on the list still fails, until it's fixed: one that passes now is taken off the list, and
    // one that isn't in the collection is said (the list is of the owner's HVSC copy). Only when asked
    // (SID_KNOWN_FAILURES=1), for work on them: the tiers don't play tunes known to fail.
    if (const char *on = std::getenv("SID_KNOWN_FAILURES"); !on || std::string(on) != "1")
    {
        std::printf("  SKIP: the known failures are played only with SID_KNOWN_FAILURES=1\n");
        return;
    }
    if (tunes().empty())
    {
        std::printf("  SKIP: no .sid files in %s\n", FOLDER.c_str());
        return;
    }
    std::map<std::string, std::string> named; // tune_id() to the tune, for the lists' ids
    for (const std::string &n : tunes())
        named[tune_id(n)] = n;
    const std::map<std::string, std::string> known = known_failures();
    REQUIRE(!known.empty());
    unsigned failing = 0;
    for (const auto &[id, was] : known)
    {
        const auto it = named.find(id);
        if (it == named.end())
        {
            std::printf("  %s: not in the collection; take it off sid_known_failures.txt\n", id.c_str());
            CHECK(it != named.end());
            continue;
        }
        const Outcome o = judge(it->second);
        if (o.ok)
        {
            std::printf("  %s: passes now (it was: %s); take it off sid_known_failures.txt\n", id.c_str(), was.c_str());
            CHECK(!o.ok);
        }
        else
            ++failing;
    }
    std::printf("  %u of %zu known failures still fail\n", failing, known.size());
    // The device's own: each still fails there.
    const std::map<std::string, std::string> dev = known_failures(EMU_SID_DEVICE_KNOWN_FAILURES);
    REQUIRE(!dev.empty());
    unsigned dev_failing = 0;
    for (const auto &[id, was] : dev)
    {
        const auto it = named.find(id);
        if (it == named.end())
        {
            std::printf("  %s: not in the collection; take it off sid_device_known_failures.txt\n", id.c_str());
            CHECK(it != named.end());
            continue;
        }
        const Outcome o = judge(it->second, false, true);
        if (o.ok)
            std::printf("  %s: passes on the device now (it was: %s); take it off sid_device_known_failures.txt\n",
                        id.c_str(), was.c_str());
        CHECK(!o.ok);
        dev_failing += !o.ok;
    }
    std::printf("  %u of %zu of the device's still fail\n", dev_failing, dev.size());
}

int main() { return run_all(); }
