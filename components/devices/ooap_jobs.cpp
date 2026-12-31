/**
 * @file ooap_jobs.cpp
 * @brief The OO-AP's JOB in the ring: a built-in job over the card's memory (ooap_builtin.cpp), or an overlay's on
 *        the microcode engine (ooap.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The HLE runs a built-in job at once, as its command is taken: its REPLY is the next event. The scalar unit's
 * registers are the job's R[s]; a scalar command running at the time keeps its own results, and the job's go to the
 * registers after it as well (the spec leaves their order to the host). An overlay's operation ($80-$BF) runs on the
 * microcode engine instead (ooap.cpp, ooap.h), after the front end's checks here (contracts/host.md, "JOB" on an
 * overlay op). Every JOB waits while UCLOAD's transfer is open (ooap issue 29, D4, RD29-1), and while a direct
 * program's JOB step holds the address units (host 0.4; spec, section 7). The reserved handle $FFFF, the vector
 * registers, is a program step's alone: a JOB in the ring that names it is E_HANDLE, as any unknown handle is.
 */

#include "ooap.h"

#include "ooap_job.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace ooe::emu
{
    namespace
    {
        constexpr uint8_t OVERLAY_FIRST = 0x80, OVERLAY_LAST = 0xBF;

        bool same(const ooap::Value &a, const ooap::Value &b)
        {
            return a.neg == b.neg && a.exp == b.exp && a.mant == b.mant;
        }
    } // namespace

    DpCard::Outcome Ooap::class_command(const Command &c, Reply &r)
    {
        if (c.op == UCLOAD)
            return ucload(c, r);
        if (c.op == PROG_DEF)
            return prog_def(c, r);
        if (c.op == PROG_FREE)
            return prog_free(c, r);
        if (c.op != JOB)
            return DpCard::class_command(c, r);
        if (loading_ || overlay_ == Overlay::Running)
            return Outcome::Wait; // behind UCLOAD's transfer until its XFERDONE; or the overlay job holds the ring
        if (overlay_ == Overlay::Ended)
        {
            overlay_ = Overlay::Idle;
            r.status = ended_.status;
            r.u16(ended_.done);
            r.u16(ended_.first);
            return Outcome::Done;
        }
        if (job_step_holds() || (run_.on && run_.waiting))
            return Outcome::Wait; // a direct program's JOB step holds the address units, or goes first
        if (c.args[0] >= OVERLAY_FIRST && c.args[0] <= OVERLAY_LAST)
        {
            r.status = start_overlay_job(c.args.data(), false);
            if (!r.status)
                return Outcome::Wait; // it runs, and holds the ring until its last microcycle
            r.u16(0);
            r.u16(0xFFFF);
            return Outcome::Done;
        }
        const ooap::Job j = ooap::Job::parse(c.args.data());
        const ooap::Memory mem = [this](uint16_t h, ooap::Span &out) {
            const Handle *hd = h == VREG_HANDLE ? nullptr : handle(h);
            if (!hd)
                return false;
            out = {memory() + hd->addr, hd->size};
            return true;
        };
        const ooap::Mode mode{(control_ & CT_ROUND) != 0, (control_ & CT_SINGLE) != 0};
        std::array<ooap::Value, 8> regs = state_.r;
        const ooap::JobReply jr = ooap::run_job(j, mode, regs, mem);
        for (size_t i = 0; i < regs.size(); ++i)
            if (!same(regs[i], state_.r[i]))
            {
                state_.r[i] = regs[i];
                if (busy_)
                    next_.r[i] = regs[i];
            }
        r.status = jr.status;
        r.u16(jr.done);
        r.u16(jr.first);
        return Outcome::Done;
    }

    uint8_t Ooap::start_overlay_job(const uint8_t *rec, bool direct, bool check_only)
    {
        // JOB's 44 bytes (contracts/host.md, "JOB"): +0 OP, +1 FLAGS, +2 WIDTHS, +3 FMT, +4-5 COUNT, +6-7 ROWS,
        // +8 SCALAR, +9 MODES, +10-11 PARAM, then A, B and D at +12, +22 and +32 (each its handle +0-1, its first
        // element +2-4, its stride +5-6 signed and its pitch +7-9 signed, in elements), +42-43 reserved
        const auto u16 = [rec](unsigned at) { return static_cast<uint16_t>(rec[at] | rec[at + 1] << 8); };
        const uint8_t op = rec[0], flags = rec[1], widths = rec[2], fmt = rec[3], scalar = rec[8], modes = rec[9];
        const uint16_t count = u16(4), rows = u16(6), param = u16(10);
        static constexpr unsigned FORMAT_BYTES[8] = {5, 4, 1, 2, 4, 4, 4, 8}; // each format's bytes
        static constexpr unsigned WIDTH_BYTES[4] = {8, 4, 2, 1};              // WIDTHS's codes
        auto u24 = [rec](unsigned at) {
            return static_cast<uint32_t>(rec[at] | rec[at + 1] << 8 | rec[at + 2] << 16);
        };
        auto s24 = [&u24](unsigned at) {
            const uint32_t v = u24(at);
            return static_cast<int64_t>(v) - (v & 0x800000 ? int64_t{1} << 24 : 0);
        };
        auto width = [widths](unsigned k) { return WIDTH_BYTES[(widths >> (2 * k)) & 3]; };
        auto mode = [modes](unsigned k) { return (modes >> (2 * k)) & 3u; };

        // the front end's checks, in contracts/host.md's order ("An overlay's operation"), nothing run if one fails
        if (!engine_.named(0x100u + op))
            return E_NOUCODE;
        if (u16(42) || !count || scalar > 7 || fmt > 7 || (widths >> 6) || (modes >> 6))
            return E_BADJOB;
        for (unsigned k = 0; k < 3; ++k)
            if (mode(k) == 3 || (u16(12 + 10 * k) && FORMAT_BYTES[fmt] > width(k)))
                return E_BADJOB;
        // a handle's first byte in the engine's view and its bytes: the reserved handle, a program step's alone, is
        // the vector registers, which the engine addresses after vector memory
        const auto span = [&](uint16_t h, uint32_t &addr, uint32_t &size) {
            if (direct && h == VREG_HANDLE)
            {
                addr = static_cast<uint32_t>(memory_size());
                size = VREGS * VREG_SIZE;
                return true;
            }
            const Handle *hd = h == VREG_HANDLE ? nullptr : handle(h);
            if (!hd)
                return false;
            addr = hd->addr;
            size = hd->size;
            return true;
        };
        for (unsigned k = 0; k < 3; ++k)
        {
            uint32_t addr = 0, size = 0;
            if (u16(12 + 10 * k) && !span(u16(12 + 10 * k), addr, size))
                return dp::E_HANDLE;
        }

        ooap::Engine::JobStart js;
        js.op = op, js.flags = flags, js.widths = widths, js.fmt = fmt, js.scalar = scalar, js.modes = modes;
        js.count = count, js.rows = rows, js.param = param;
        const int64_t last_row = std::max<int64_t>(rows, 1) - 1;
        for (unsigned k = 0; k < 3; ++k)
        {
            const unsigned at = 12 + 10 * k;
            const uint16_t h = u16(at);
            uint32_t addr = 0, bytes = 0;
            const bool hd = h && span(h, addr, bytes);
            const int64_t w = width(k);
            ooap::AddressUnit &u = js.units[k];
            u.lo = hd ? addr / w : 0;    // the handle's first element, in elements of the unit's width
            u.size = hd ? bytes / w : 0; // and its elements; handle 0 has none, so its unit starts outside
            u.index = hd ? u.lo + u24(at + 2) : 0;
            u.stride = static_cast<int16_t>(u16(at + 5));
            u.pitch = s24(at + 7);
            if (!hd || mode(k) == ooap::AddressUnit::CIRCULAR)
                continue; // a circular unit never runs past its handle
            // every row of COUNT elements by the stride, rows apart by the pitch, inside its handle
            int64_t lo_end = INT64_MAX, hi_end = INT64_MIN;
            for (const int64_t r : {int64_t{0}, last_row})
                for (const int64_t n : {int64_t{0}, int64_t{count} - 1})
                {
                    const int64_t e = u.index - u.lo + r * u.pitch + n * u.stride;
                    lo_end = std::min(lo_end, e), hi_end = std::max(hi_end, e);
                }
            if (lo_end < 0 || hi_end >= u.size)
                return dp::E_RANGE;
        }
        if (check_only)
            return 0;
        to_engine();
        engine_.set_control(control_);
        if (!engine_.submit_job(js))
            return E_NOUCODE;
        if (direct)
            direct_engine_ = true;
        else
            overlay_ = Overlay::Running;
        engine_at_ = edge() + 1; // its first microcycle from the card's next clock edge
        return 0;
    }

    void Ooap::class_names(const Command &c, std::vector<uint16_t> &out) const
    {
        if (c.op == UCLOAD || c.op == PROG_FREE)
            return;
        if (c.op == PROG_DEF)
            return; // its steps' handles are checked as JOB's are, at the PROG_DEF
        if (c.op != JOB)
            return DpCard::class_names(c, out);
        for (unsigned at : {12u, 22u, 32u})
            if (c.u16(at) && c.u16(at) != VREG_HANDLE)
                out.push_back(c.u16(at));
    }
} // namespace ooe::emu
