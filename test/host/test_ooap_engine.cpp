/**
 * @file test_ooap_engine.cpp
 * @brief The OO-AP's microcode engine (ooap_engine.h) against ooap's own simulator, microcycle by microcycle.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * test/host/ooap_traces/ holds traces that ooap's tools/usim.py wrote at the pinned release (tools/ooap_traces.py),
 * over the vendored bank-0 image, ooap/<release>/ap.mc. Each trace's comments carry the run that made it: the host's
 * steps (`# > `) and what the host saw after them (`# = `). The engine runs the same steps from the same image here,
 * writes its own trace, and the two must agree on every microcycle: the address, the word, the D bus, both groups'
 * F and the flags, and then on what the host sees. The runs are bank 0's kernel (every scalar command group 1 has,
 * FLD and FST in each format and mode, the traps, SYNC) and ooap's example overlay (a walk by LDPTR with a scalar
 * command served at a jnext, an add through the call table, a probe outside its handle), the deepest call path uasm
 * allows, and cover.mc, a bank-0 image of its own that runs every code of every field the others leave out
 * (ooe-6502 issue 143; ooap_traces/README.md), firmware 0.3's new codes among them (ooe-6502 issue 159). The
 * failure it guards: the emulator's engine and ooap's differing on any microcycle (ooe-6502 issue 136; ooap issue 29,
 * D9). What either engine does is compared, never a count of cycles.
 */

#include "harness.h"
#include "ooap_engine.h"

#include "../../ooap/0.7/microword.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

using namespace ooe::emu::ooap;

namespace
{
    std::vector<uint8_t> read_file(const std::string &path)
    {
        std::ifstream f(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    }

    std::vector<uint8_t> unhex(const std::string &s)
    {
        std::vector<uint8_t> out;
        for (size_t i = 0; i + 1 < s.size(); i += 2)
            out.push_back(static_cast<uint8_t>(std::stoul(s.substr(i, 2), nullptr, 16)));
        return out;
    }

    std::string hex(const uint8_t *b, size_t n)
    {
        std::string out;
        char t[3];
        for (size_t i = 0; i < n; ++i)
        {
            std::snprintf(t, sizeof t, "%02x", static_cast<unsigned>(b[i]));
            out += t;
        }
        return out;
    }

    /// The run's host: vector memory and its handles, one after another from slot 0, as usim.py's model gives them.
    struct Host
    {
        std::vector<uint8_t> vmem = std::vector<uint8_t>(VMEM_SLOTS * SLOT_BYTES);
        std::map<unsigned, std::pair<uint32_t, uint32_t>> handles; ///< handle: (first slot, slots)
        uint32_t next = 0;
        Engine engine;
        std::string trace;
        std::string seen; ///< the `# = ` lines

        /// A JOB's 44 bytes handed over as the front end does (usim.py's job_units): each operand's first element,
        /// in elements of its width, its stride, its handle's bounds (handle 0 has none, so its unit starts
        /// outside) and its pitch; and each unit's mode from a built-in operation, as the step's `units` gives it.
        Engine::JobStart start(const std::vector<uint8_t> &j, std::istringstream &in)
        {
            static constexpr unsigned WIDTH_BYTES[4] = {8, 4, 2, 1};
            auto u16 = [&](size_t at) { return static_cast<uint16_t>(j[at] | j[at + 1] << 8); };
            auto u24 = [&](size_t at) { return static_cast<uint32_t>(j[at] | j[at + 1] << 8 | j[at + 2] << 16); };
            Engine::JobStart s;
            s.op = j[0], s.flags = j[1], s.widths = j[2], s.fmt = j[3];
            s.count = u16(4), s.rows = u16(6), s.scalar = j[8], s.modes = j[9], s.param = u16(10);
            std::string word;
            in >> word; // "units"
            for (unsigned k = 0; k < 3; ++k)
            {
                const size_t at = 12 + 10 * k;
                const unsigned h = u16(at);
                const int64_t w = WIDTH_BYTES[(s.widths >> (2 * k)) & 3];
                const auto it = handles.find(h);
                const bool named = h && it != handles.end();
                auto &u = s.units[k];
                u.lo = named ? int64_t{it->second.first} * SLOT_BYTES / w : 0;
                u.size = named ? int64_t{it->second.second} * SLOT_BYTES / w : 0;
                u.index = h ? u.lo + u24(at + 2) : 0;
                u.stride = static_cast<int16_t>(u16(at + 5));
                const uint32_t pitch = u24(at + 7);
                u.pitch = static_cast<int64_t>(pitch) - (pitch & 0x800000 ? int64_t{1} << 24 : 0);
                std::string mode; // W,O,I
                in >> mode;
                unsigned gw = 1, own = 0, indexed = 0;
                std::sscanf(mode.c_str(), "%u,%u,%u", &gw, &own, &indexed);
                u.w = gw, u.own_rows = own, u.indexed = indexed != 0;
            }
            return s;
        }

        void see(const std::string &line) { seen += "# = " + line + "\n"; }

        /// One `# > ` step. @return false, having said why, if it couldn't be taken
        bool take(const std::string &line, const std::string &folder)
        {
            std::istringstream in(line);
            std::string word;
            in >> word;
            constexpr uint64_t MAX = uint64_t{1} << 22;
            if (word == "overlay")
            {
                std::string name;
                in >> name;
                McFile mc;
                std::string why;
                if (!McFile::parse(read_file(folder + "/" + name), 1, mc, &why) || !engine.load_overlay(mc))
                {
                    std::printf("  %s: %s\n", name.c_str(), why.c_str());
                    return false;
                }
            }
            else if (word == "boot")
            {
                std::string name;
                in >> name;
                McFile mc;
                std::string why;
                if (!McFile::parse(read_file(folder + "/" + name), 0, mc, &why) || !engine.boot(mc))
                {
                    std::printf("  %s: %s\n", name.c_str(), why.c_str());
                    return false;
                }
                std::fill(vmem.begin(), vmem.end(), uint8_t{0}); // power-on empties vector memory, frees every handle
                handles.clear();
                next = 0;
            }
            else if (word == "until-halt")
            {
                engine.run([](const Engine &) { return false; }, MAX);
                if (!engine.halted())
                {
                    std::printf("  %s: no halt\n", line.c_str());
                    return false;
                }
            }
            else if (word == "control")
            {
                std::string v;
                in >> v;
                engine.set_control(static_cast<uint8_t>(std::stoul(v, nullptr, 16)));
            }
            else if (word == "alloc")
            {
                unsigned h = 0, slots = 0;
                in >> h >> slots;
                handles[h] = {next, slots};
                next += slots;
            }
            else if (word == "write")
            {
                unsigned h = 0;
                std::string v;
                in >> h >> v;
                const auto b = unhex(v);
                const auto at = static_cast<std::ptrdiff_t>(handles[h].first * SLOT_BYTES);
                std::copy(b.begin(), b.end(), vmem.begin() + at);
            }
            else if (word == "cmd")
            {
                std::string cmd, regsel, fmt, opbuf;
                in >> cmd >> regsel >> fmt >> opbuf;
                const auto b = unhex(opbuf);
                engine.command(static_cast<uint8_t>(std::stoul(cmd, nullptr, 16)),
                               static_cast<uint8_t>(std::stoul(regsel, nullptr, 16)),
                               static_cast<uint8_t>(std::stoul(fmt, nullptr, 16)), b.data());
                engine.run([](const Engine &e) { return !e.busy(); }, MAX);
                if (engine.busy())
                {
                    std::printf("  %s: no DONE\n", line.c_str());
                    return false;
                }
                char t[64];
                std::snprintf(t, sizeof t, " errcode %02X", static_cast<unsigned>(engine.errcode()));
                see("opbuf " + hex(engine.opbuf().data(), 8) + t);
            }
            else if (word == "job")
            {
                std::string v;
                in >> v;
                engine.clear_job_ends();
                if (!engine.submit_job(start(unhex(v), in)))
                {
                    std::printf("  %s: refused\n", line.c_str());
                    return false;
                }
            }
            else if (word == "until-done")
            {
                unsigned n = 0;
                in >> n;
                engine.run([n](const Engine &e) { return !e.job_running() || e.job_done() >= n; }, MAX);
            }
            else if (word == "until-end")
            {
                engine.run([](const Engine &e) { return !e.job_running(); }, MAX);
                if (engine.job_running())
                {
                    std::printf("  %s: no REPLY\n", line.c_str());
                    return false;
                }
                for (const auto &r : engine.job_ends())
                {
                    char t[64];
                    std::snprintf(t, sizeof t, "reply %02X %02X %u %04X", static_cast<unsigned>(r.op),
                                  static_cast<unsigned>(r.status), static_cast<unsigned>(r.done),
                                  static_cast<unsigned>(r.first));
                    see(t);
                }
            }
            else
            {
                std::printf("  %s: no such step\n", line.c_str());
                return false;
            }
            return true;
        }

        void the_end()
        {
            for (const auto &[h, place] : handles)
                see("mem " + std::to_string(h) + " " +
                    hex(vmem.data() + place.first * SLOT_BYTES, place.second * SLOT_BYTES));
            for (unsigned i = 0; i < 16; ++i)
            {
                char t[64];
                std::snprintf(t, sizeof t, "reg %u %010llX %03llX %u", i,
                              static_cast<unsigned long long>(engine.mantissa().reg(i)),
                              static_cast<unsigned long long>(engine.exponent().reg(i)), engine.sign(i));
                see(t);
            }
        }
    };

    std::vector<std::string> lines_of(const std::string &text)
    {
        std::vector<std::string> out;
        std::istringstream in(text);
        for (std::string l; std::getline(in, l);)
            out.push_back(l);
        return out;
    }

    /// One reference trace run again on the engine and compared: the trace's lines, then what the host saw.
    void compare(const std::string &name)
    {
        const std::string folder = EMU_OOAP_TRACES;
        const auto bytes = read_file(folder + "/" + name);
        const auto want = lines_of(std::string(bytes.begin(), bytes.end()));
        CHECK(!want.empty());
        if (want.empty())
            return;
        CHECK_EQ(want[0], std::string("# ooap trace 1"));

        Host host;
        McFile image;
        std::string why;
        CHECK(McFile::parse(read_file(EMU_OOAP_DIR "/ap.mc"), 0, image, &why));
        CHECK(host.engine.boot(image));
        host.engine.attach_memory(host.vmem.data(), host.vmem.size());
        host.engine.set_trace(&host.trace);

        std::vector<std::string> want_trace, want_seen;
        bool stuck = false; // a step that couldn't be taken: the traces are still compared, to show where they part
        for (const auto &l : want)
        {
            if (l.rfind("# > ", 0) == 0)
            {
                if (!stuck && !host.take(l.substr(4), folder))
                {
                    std::printf("  %s: a step couldn't be taken\n", name.c_str());
                    CHECK(false);
                    stuck = true;
                }
            }
            else if (l.rfind("# = ", 0) == 0)
                want_seen.push_back(l);
            else if (l.empty() || l[0] != '#')
                want_trace.push_back(l);
        }
        if (!stuck)
            host.the_end();

        std::vector<std::string> got_trace;
        for (const auto &l : lines_of(host.trace))
            if (l.empty() || l[0] != '#')
                got_trace.push_back(l);
        const auto got_seen = lines_of(host.seen);

        size_t first = 0;
        while (first < want_trace.size() && first < got_trace.size() && want_trace[first] == got_trace[first])
            ++first;
        if (first < want_trace.size() || first < got_trace.size())
        {
            std::printf("  %s: %zu microcycles, usim.py's %zu; they part at microcycle %zu:\n", name.c_str(),
                        got_trace.size(), want_trace.size(), first);
            std::printf("    usim.py: %s\n    engine:  %s\n",
                        first < want_trace.size() ? want_trace[first].c_str() : "(the end)",
                        first < got_trace.size() ? got_trace[first].c_str() : "(the end)");
        }
        CHECK_EQ(got_trace.size(), want_trace.size());
        CHECK_EQ(first, want_trace.size());
        if (stuck)
            return;

        CHECK_EQ(got_seen.size(), want_seen.size());
        for (size_t i = 0; i < want_seen.size() && i < got_seen.size(); ++i)
            if (got_seen[i] != want_seen[i])
            {
                std::printf("  %s: usim.py's host saw\n    %s\n  and the engine's\n    %s\n", name.c_str(),
                            want_seen[i].c_str(), got_seen[i].c_str());
                CHECK(false); // the host sees what usim.py's does
                break;
            }
    }
} // namespace

TEST(the_engine_matches_usim_trace_for_trace)
{
    for (const char *name : {"kernel.trace", "example.trace", "deep.trace", "cover.trace"})
        compare(name);
}

namespace
{
    /// A trace's microcycle lines' words, as they ran: (the upc, the word).
    std::vector<Microword> words_run(const std::string &name)
    {
        const auto bytes = read_file(std::string(EMU_OOAP_TRACES) + "/" + name);
        std::vector<Microword> out;
        for (const auto &l : lines_of(std::string(bytes.begin(), bytes.end())))
            if (!l.empty() && l[0] != '#' && l.size() > 34)
                out.push_back(Microword::from_bytes(unhex(l.substr(16, 18)).data()));
        return out;
    }

    unsigned field(const Microword &w, unsigned shift, unsigned width) { return w.field(shift, width); }
#define FIELD(w, NAME) field((w), OOAP_UW_##NAME##_SHIFT, OOAP_UW_##NAME##_WIDTH)
} // namespace

// Firmware 0.3's new codes (ooap-0.7; ooap issue 46), each in a word cover.trace runs, and the engine agreeing with
// usim.py on that trace: the product's parts (HI40, FIX, LO32, HI32), the aligner's bit shifts (RIMM and LIMM by 0,
// 1, 7, 8, 39 and 40; REXP past 40), SGN DSTEP (with N clear and set, so both its add and its subtract) and TSTLT,
// the raw formats (RAWS and RAWU), INT32HI and ARGS2 loaded into the format latch, and COND AODD. Of these the other
// traces run only the aligner's bit shifts (kernel.trace, example.trace and deep.trace: RIMM and LLZC, the kernel's
// LIMM too, by the shifts bank 0's float words need), so cover.trace is the one that holds them. The failure it
// guards: the C++ engine and usim.py disagreeing on any of them (a product part's bits off, a shift off by one,
// DSTEP's fill or carry, TSTLT's N, a raw format's extension, ARGS2's bytes), and a cover.trace written again that
// no longer runs one, so that the comparison would prove nothing about it.
TEST(engine_new_codes_match_usim)
{
    const auto words = words_run("cover.trace");
    CHECK(!words.empty());
    auto ran = [&words](const std::function<bool(const Microword &)> &is) {
        return std::any_of(words.begin(), words.end(), is);
    };
    for (const unsigned part : {0u + OOAP_PROD_HI40, 0u + OOAP_PROD_FIX, 0u + OOAP_PROD_LO32, 0u + OOAP_PROD_HI32})
        CHECK(ran([part](const Microword &w) { return FIELD(w, DSRC) == OOAP_DSRC_PROD && FIELD(w, MSEL) == part; }));
    for (const unsigned mode : {0u + OOAP_ALIGN_RIMM, 0u + OOAP_ALIGN_LIMM})
        for (const unsigned k : {0u, 1u, 7u, 8u, 39u, 40u})
            CHECK(ran([mode, k](const Microword &w) {
                return FIELD(w, DSRC) == OOAP_DSRC_ALIGN && FIELD(w, ALIGN) == mode && FIELD(w, NEXT) == k;
            }));
    for (const unsigned sgn : {0u + OOAP_SGN_DSTEP, 0u + OOAP_SGN_TSTLT})
        CHECK(ran([sgn](const Microword &w) {
            return FIELD(w, DSRC) != OOAP_DSRC_PROD && FIELD(w, MSEL) == sgn && (FIELD(w, HOST) & OOAP_HOST_FLAGS);
        }));
    for (const unsigned fmt : {0u + OOAP_FMT_INT32HI, 0u + OOAP_FMT_RAWS, 0u + OOAP_FMT_RAWU, 0u + OOAP_FMT_ARGS2})
        CHECK(ran([fmt](const Microword &w) {
            return FIELD(w, DSRC) == OOAP_DSRC_IMM && FIELD(w, VMEM) == OOAP_VMEM_LDFMT && FIELD(w, NEXT) == fmt;
        }));
    CHECK(ran([](const Microword &w) { return FIELD(w, COND) == OOAP_COND_AODD; }));
    compare("cover.trace");
}

namespace
{
    Engine booted(Host &host)
    {
        McFile image;
        CHECK(McFile::parse(read_file(EMU_OOAP_DIR "/ap.mc"), 0, image));
        Engine e;
        CHECK(e.boot(image));
        e.attach_memory(host.vmem.data(), host.vmem.size());
        return e;
    }

    /// The cycle column of a trace's first microcycle line after `from` (a byte offset), or -1 for none.
    long first_cycle(const std::string &trace, size_t from)
    {
        for (const auto &l : lines_of(trace.substr(from)))
            if (!l.empty() && l[0] != '#')
                return std::stol(l.substr(0, 10));
        return -1;
    }
} // namespace

// ooap's docs/trace.md: a trace numbers its first microcycle 0, at power-on or wherever it starts, so that a capture
// diffs line for line. The failure it guards: a trace started mid-run, or running across FWRESTART, that keeps
// power-on's count, and so parts from every other build's at its first line (R142-5).
TEST(a_trace_numbers_from_0_at_its_start_and_at_fwrestart)
{
    Host host;
    Engine e = booted(host);
    e.command(0x00, 0, 0); // NOP, untraced
    e.run([](const Engine &x) { return !x.busy(); }, 1000);
    CHECK(e.cycle() > 0);
    std::string trace;
    e.set_trace(&trace);
    e.command(0x00, 0, 0);
    e.run([](const Engine &x) { return !x.busy(); }, 1000);
    CHECK_EQ(first_cycle(trace, 0), 0L);

    McFile image;
    CHECK(McFile::parse(read_file(EMU_OOAP_DIR "/ap.mc"), 0, image));
    const size_t at = trace.size();
    CHECK(e.boot(image)); // FWRESTART, the trace still on
    CHECK_EQ(trace.substr(at, 15), std::string("# ooap trace 1\n"));
    e.command(0x00, 0, 0);
    e.run([](const Engine &x) { return !x.busy(); }, 1000);
    CHECK_EQ(first_cycle(trace, at), 0L);
}

// contracts/host.md, STATUS: IRQ is "set by a scalar command's DONE or ERR". BADOP's routine is HOST ERR, then CRTN
// with DONE: after its ERR word, still BUSY, STATUS has ERR and IRQ. The failure it guards: IRQ held back to DONE,
// so a host with IEN set isn't interrupted at the error of a routine that runs on past it (R142-8).
TEST(a_scalar_err_sets_irq_at_once)
{
    Host host;
    Engine e = booted(host);
    e.command(0x06, 0, 0); // BADOP
    for (unsigned n = 0; n < 100 && !(e.status() & Engine::ST_ERR); ++n)
        e.step();
    CHECK(e.busy());
    CHECK(e.status() & Engine::ST_ERR);
    CHECK(e.status() & Engine::ST_IRQ);
    e.run([](const Engine &x) { return !x.busy(); }, 100);
    CHECK(e.status() & Engine::ST_DONE);
    CHECK(e.status() & Engine::ST_IRQ);
}

int main() { return ooe::test::run_all(); }
