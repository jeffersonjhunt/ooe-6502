/**
 * @file main.cpp
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief Phase B's safety net: fixed OO-1 runs, their every bus cycle digested, for before and after.
 * @version 0.1.0
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 *   trace_probe SCENARIO OUT [--window FROM TO]
 *   trace_probe SCENARIO --bench
 *
 * B-3 moves the devices' time from CPU cycles to the master tick (timebase.h), one device a commit, and each
 * move must leave what the CPU sees unchanged, or change it by an amount that can be explained. This runs the
 * OO-1 1.0 kit's machine through fixed scenarios on a Session, with no host pacing, and records every bus
 * cycle the Session's trace ring sees (docs/BUS_TRACE.md's fields). A whole boot is hundreds of millions of
 * cycles, too many to keep as text, so OUT gets one digest line for each 2^20 cycles (FNV-1a over the rows)
 * and the serial line's text at the end. Two builds agree on a scenario when their OUT files are equal; where
 * they don't, the first differing `seg` line names the megacycle to look at, and `--window FROM TO` writes
 * that span's cycles in full, in the bus trace's format, for tools/trace_diff.py.
 *
 * The scenarios, each from power-on with the RTC set to a fixed time:
 *
 *   splash  no card: the BIOS's greeting and the monitor, a memory dump typed, on through the splash to 8 s
 *   oodos   OODOS 1.0's frozen card (test/host/sd/oodos.sparse) in at power-on: OOLDR, OODOS, A>; DIR, HELLO
 *   diag    the ROM diagnostics (switch 19, CONT) with the card in the slot, stages 0-14 to the result
 *   timer   the monitor runs a loop at $0300 reading the bridge's MS0, TBSUB and the VIA's timers 1 and 2
 *           (timer 1 free-running) into RAM: the timebase and the VIA at every phase
 *
 * Input is driven by the output: a scenario waits for a line of text, then sends its keys, at a boundary of
 * the 2^16-cycle step it runs in. A build whose timing moves sends them at the same cycle unless the text
 * came in a different step; either way the first digest that differs is at or before the move.
 *
 * --bench runs the scenario with no trace and says how fast it ran, in emulated MHz (the speed before and
 * after a change to the scheduler; by hand: the host's figure, so not in B-6's ledger, docs/testing.md).
 *
 * A developer's tool, not shipped: it is built with the tests (EMU_BUILD_TESTS) and not for the web. It goes
 * when B-3 is done (the plan's answers: trace_diff is B-3's safety net only).
 */

#include "session.h"
#include "console_card.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::emu;

namespace
{
    constexpr uint64_t STEP = 1u << 16;   ///< cycles a run() call, and where input may come
    constexpr uint64_t SEGMENT = 1u << 20; ///< cycles a digest line covers
    constexpr size_t RING = 1u << 18;      ///< the trace ring: more rows than a step can make

    /// The sparse card dump (test/host/sd_images.h's format): "oo1-sparse 1", "sectors N", then LBA and hex lines.
    std::vector<uint8_t> sparse_image(const std::string &path)
    {
        constexpr size_t SECTOR = 512;
        std::ifstream in(path);
        std::string magic, word;
        uint64_t sectors = 0;
        std::getline(in, magic);
        in >> word >> sectors;
        if (magic != "oo1-sparse 1" || word != "sectors" || sectors == 0)
            return {};
        std::vector<uint8_t> bytes(static_cast<size_t>(sectors) * SECTOR);
        uint64_t lba = 0;
        std::string hex;
        while (in >> lba >> hex)
        {
            if (lba >= sectors || hex.size() != 2 * SECTOR)
                return {};
            for (size_t i = 0; i < SECTOR; ++i)
                bytes[static_cast<size_t>(lba) * SECTOR + i] =
                    static_cast<uint8_t>(std::stoul(hex.substr(2 * i, 2), nullptr, 16));
        }
        return bytes;
    }

    /// Runs a session in steps, digesting every row of its trace ring, or writing a window of them.
    class Probe
    {
    public:
        Probe(Session &s, std::FILE *out, uint64_t win_from, uint64_t win_to)
            : s_(s), out_(out), from_(win_from), to_(win_to), rows_(out ? RING : 0)
        {
            if (out_)
                s_.set_trace(true, RING);
        }

        /// Run to cycle `end` (absolute), or until `done` says so at a step's boundary.
        void run_to(uint64_t end, const std::function<bool()> &done = {})
        {
            while (s_.cycles() < end)
            {
                const uint64_t target = std::min(end, (s_.cycles() / STEP + 1) * STEP);
                s_.run(target - s_.cycles());
                drain();
                text_ += s_.take_output();
                if (done && done())
                    return;
            }
        }
        /// Run until the serial line has `text` after `from`, at most to `limit`. @return whether it came
        bool until(const std::string &text, size_t from, uint64_t limit)
        {
            run_to(limit, [&] { return text_.find(text, from) != std::string::npos; });
            const bool seen = text_.find(text, from) != std::string::npos;
            if (!seen)
                std::fprintf(stderr, "trace_probe: never saw '%s' by cycle %llu\n", text.c_str(),
                             static_cast<unsigned long long>(limit));
            return seen;
        }
        /// The digest's last segment, the serial line's text, the totals.
        void finish()
        {
            if (!out_)
                return;
            flush_segment();
            if (from_ == to_)
            {
                std::fprintf(out_, "# end cycles %llu rows %llu\n", static_cast<unsigned long long>(s_.cycles()),
                             static_cast<unsigned long long>(total_));
                std::fprintf(out_, "# text ");
                for (const char c : text_)
                    std::fprintf(out_, c >= 0x20 && c < 0x7F && c != '\\' ? "%c" : "\\x%02X",
                                 static_cast<unsigned>(static_cast<uint8_t>(c)));
                std::fprintf(out_, "\n");
            }
        }
        const std::string &text() const { return text_; }
        Session &session() { return s_; }

    private:
        void drain()
        {
            if (!out_)
                return;
            const size_t n = s_.trace(rows_.data(), rows_.size());
            size_t first = n;
            for (size_t i = 0; i < n; ++i)
                if (!any_ || rows_[i].cycle > last_)
                {
                    first = i;
                    break;
                }
            if (n == rows_.size() && first == 0 && any_)
                std::fprintf(stderr, "trace_probe: the ring overran at cycle %llu\n",
                             static_cast<unsigned long long>(rows_[0].cycle));
            for (size_t i = first; i < n; ++i)
                take(rows_[i]);
        }
        void take(const Session::TraceRow &r)
        {
            any_ = true;
            last_ = r.cycle;
            ++total_;
            if (from_ != to_)
            {
                if (r.cycle >= from_ && r.cycle < to_)
                {
                    char ps = r.module == NO_MODULE ? '-' : "0123456789ABCDEF"[r.module & 0xF];
                    std::fprintf(out_, "%llu %05X %02X %c %c%c %c\n", static_cast<unsigned long long>(r.cycle),
                                 static_cast<unsigned>(r.physical), r.data,
                                 r.flags & Session::TRACE_WRITE ? 'W' : 'R', r.flags & Session::TRACE_SYNC ? 'S' : '-',
                                 r.flags & Session::TRACE_VPB ? 'V' : '-', ps);
                }
                return;
            }
            while (r.cycle >= (segment_ + 1) * SEGMENT)
                flush_segment();
            mix(r.cycle);
            mix(r.physical);
            mix(r.cpu);
            mix(r.data);
            mix(r.module);
            mix(r.flags);
            ++seg_rows_;
        }
        void mix(uint64_t v)
        {
            for (int i = 0; i < 8; ++i, v >>= 8)
                hash_ = (hash_ ^ (v & 0xFF)) * 0x100000001B3ull;
        }
        void flush_segment()
        {
            if (from_ == to_ && seg_rows_)
                std::fprintf(out_, "# seg %llu rows %llu fnv %016llX\n", static_cast<unsigned long long>(segment_),
                             static_cast<unsigned long long>(seg_rows_), static_cast<unsigned long long>(hash_));
            ++segment_;
            seg_rows_ = 0;
            hash_ = 0xCBF29CE484222325ull;
        }

        Session &s_;
        std::FILE *out_;
        uint64_t from_, to_;
        std::vector<Session::TraceRow> rows_;
        bool any_{false};
        uint64_t last_{0}, total_{0};
        uint64_t segment_{0}, seg_rows_{0};
        uint64_t hash_{0xCBF29CE484222325ull};
        std::string text_;
    };

    uint64_t one_second = 0; ///< the machine's own CPU clock (Session::own_cpu_hz()), for the scenarios' limits

    const std::string GREETING = "BACKPLANE BIOS 0.26\r";
    const std::string MONITOR = "\\\r"; // the monitor's prompt after the greeting

    /// Type `keys` and give the line a step to echo.
    void type(Probe &p, const std::string &keys)
    {
        p.session().send(keys);
        p.run_to(p.session().cycles() + STEP);
    }

    bool splash(Probe &p)
    {
        if (!p.until(GREETING + MONITOR, 0, 10 * one_second))
            return false;
        const size_t from = p.text().size();
        type(p, "F800.F83F\r");
        if (!p.until("F838:", from, p.session().cycles() + one_second))
            return false;
        p.run_to(8 * one_second); // through the splash, which the video card plays on after the greeting
        return true;
    }

    bool oodos(Probe &p)
    {
        if (!p.until("\nA>", 0, 150 * one_second))
            return false;
        size_t from = p.text().size();
        type(p, "DIR\r");
        if (!p.until("\nA>", from, p.session().cycles() + 30 * one_second))
            return false;
        from = p.text().size();
        type(p, "HELLO\r");
        return p.until("\nA>", from, p.session().cycles() + 30 * one_second);
    }

    bool diag(Probe &p)
    {
        if (!p.until("DIAGNOSTICS: PRESS CONT OR Y WITHIN 5 S", 0, 10 * one_second))
            return false;
        p.session().press(ConsoleCard::CONT);
        return p.until("EXAM OR ESC: MONITOR\r", 0, p.session().cycles() + 120 * one_second);
    }

    bool timer(Probe &p)
    {
        if (!p.until(GREETING + MONITOR, 0, 10 * one_second))
            return false;
        // $0300: timer 1 free-running from $1234 (ACR 7-6 = 01, the rest kept), then forever: MS0 (latching
        // MS1-MS3 and TBSUB), TBSUBL, TBSUBH, T1CL, T2CL, each into its own page at $1000-$14FF by X.
        static const uint8_t code[] = {
            0xAD, 0x4B, 0xC3,       // LDA ACR
            0x29, 0x3F, 0x09, 0x40, // AND #$3F, ORA #$40
            0x8D, 0x4B, 0xC3,       // STA ACR
            0xA9, 0x34, 0x8D, 0x44, 0xC3, // LDA #$34, STA T1CL (the latch)
            0xA9, 0x12, 0x8D, 0x45, 0xC3, // LDA #$12, STA T1CH (load and start)
            0xA2, 0x00,             // LDX #0
            0xAD, 0xA9, 0xC6,       // loop: LDA MS0
            0x9D, 0x00, 0x10,       // STA $1000,X
            0xAD, 0xAD, 0xC6,       // LDA TBSUBL
            0x9D, 0x00, 0x11,       // STA $1100,X
            0xAD, 0xAE, 0xC6,       // LDA TBSUBH
            0x9D, 0x00, 0x12,       // STA $1200,X
            0xAD, 0x44, 0xC3,       // LDA T1CL
            0x9D, 0x00, 0x13,       // STA $1300,X
            0xAD, 0x48, 0xC3,       // LDA T2CL
            0x9D, 0x00, 0x14,       // STA $1400,X
            0xE8,                   // INX
            0x4C, 0x16, 0x03,       // JMP loop
        };
        for (size_t i = 0; i < sizeof code; ++i)
            p.session().write_physical(static_cast<uint32_t>(0x300 + i), code[i]);
        type(p, "300R\r");
        p.run_to(p.session().cycles() + 2 * one_second);
        return true;
    }
} // namespace

int main(int argc, char **argv)
{
    if (argc != 3 && !(argc == 6 && std::strcmp(argv[3], "--window") == 0))
    {
        std::fprintf(stderr, "usage: trace_probe splash|oodos|diag|timer OUT [--window FROM TO] | --bench\n");
        return 2;
    }
    const std::string scenario = argv[1];
    const uint64_t from = argc == 6 ? std::strtoull(argv[4], nullptr, 10) : 0;
    const uint64_t to = argc == 6 ? std::strtoull(argv[5], nullptr, 10) : 0;

    std::string error;
    auto s = Session::create({EMU_MACHINE_DIR "/backplane.machine", EMU_BIOS_ROM, ""}, error);
    if (!s)
    {
        std::fprintf(stderr, "trace_probe: %s\n", error.c_str());
        return 2;
    }
    one_second = s->own_cpu_hz();
    s->set_rtc_time(Ds3231::Time{2026, 12, 1, 12, 0, 0, 3}, 0);
    if (scenario == "oodos" || scenario == "diag")
    {
        std::vector<uint8_t> card = sparse_image(EMU_SD_DIR "/oodos.sparse");
        if (card.empty() || !s->insert_sd(std::move(card), "card", error))
        {
            std::fprintf(stderr, "trace_probe: no card: %s\n", error.c_str());
            return 2;
        }
    }
    if (scenario == "diag")
    {
        s->set_switches(1u << 19); // switch 19 up: the diagnostics' prompt at the reset
        s->start();
    }

    const bool bench = std::strcmp(argv[2], "--bench") == 0;
    std::FILE *out = bench ? nullptr : std::fopen(argv[2], "w");
    if (!out && !bench)
    {
        std::fprintf(stderr, "trace_probe: cannot write %s\n", argv[2]);
        return 2;
    }
    if (out)
        std::fprintf(out, "# ooe-bus-trace 1\n# trace_probe %s%s\n", scenario.c_str(),
                     from != to ? " (a window)" : " (digests)");
    Probe p(*s, out, from, to);
    const auto start = std::chrono::steady_clock::now();
    bool ok = false;
    if (scenario == "splash")
        ok = splash(p);
    else if (scenario == "oodos")
        ok = oodos(p);
    else if (scenario == "diag")
        ok = diag(p);
    else if (scenario == "timer")
        ok = timer(p);
    else
        std::fprintf(stderr, "trace_probe: no scenario '%s'\n", scenario.c_str());
    p.finish();
    if (out)
        std::fclose(out);
    if (bench)
    {
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("%s: %llu cycles in %.2f s: %.1f emulated MHz\n", scenario.c_str(),
                    static_cast<unsigned long long>(s->cycles()), secs, static_cast<double>(s->cycles()) / secs / 1e6);
    }
    return ok ? 0 : 1;
}
