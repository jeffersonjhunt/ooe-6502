/**
 * @file ooap_direct.cpp
 * @brief The OO-AP's direct mode: the vector registers, DIN, DSEEK, DWIN, DOP and the prepared programs (ooap.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooap's contracts/host.md (host 0.4, "The direct mode", "PROG_DEF and PROG_FREE") and docs/spec.md (section 7, the
 * direct mode and the lane unit) are the card's. A run (a lone DOP's, or a program's) is a list of steps that start
 * one after another in the card's microcycles: the issue 3 (DOP's or DRUN's write, or an AUTO start), a DOP step a
 * microcycle a slot of its lanes, a JOB step the hand-off 10, the job's start 20 and 2 an element. Each step's effects
 * are made as it starts, and its microcycles pass after; BUSY holds to the run's end, and every direct register but
 * DCTL refuses a write until then (E_BUSY), so what a host sees is what the card's would be, but for the time.
 *
 * A DOP is computed lane by lane by the lane unit (ooap_lanes.h), a slot at a time, on VL lanes of the registers; a
 * JOB step is the built-in job (ooap_builtin.cpp) on vector memory and the registers, the reserved handle $FFFF. A
 * JOB step waits while an overlay's ring job runs, and goes first when it ends; a ring JOB waits while a JOB step's
 * microcycles run (ooap_jobs.cpp). DOP steps never wait.
 */

#include "ooap.h"

#include "ooap_job.h"
#include "ooap_lanes.h"

#include <algorithm>
#include <cstring>

namespace ooe::emu
{
    namespace
    {
        // DOP's operations (contracts/host.md, "Job operations": the L ones and the DOP-only ones)
        enum DopOp : uint8_t
        {
            VCOPY = 0x01,
            VFILL = 0x02,
            VLD = 0x04,
            VST = 0x05,
            VSHUF = 0x06,
            VLUT = 0x07,
            VADD = 0x10,
            VSUB = 0x11,
            VMUL = 0x12,
            VSCALE = 0x14,
            VABS = 0x19,
            VNEG = 0x1A,
            VMIN2 = 0x1B,
            VMAX2 = 0x1C,
            VAVG = 0x1D,
            VSUM = 0x20,
            VDOT = 0x21,
            VMAX = 0x22,
            VMIN = 0x23,
            VGATHER = 0x24,
            VCMP = 0x28,
            VSHL = 0x38,
            VSAR = 0x39,
            VSHR = 0x3A,
            VAND = 0x3B,
            VOR = 0x3C,
            VXOR = 0x3D,
        };
        // DOP's +1 (ref.lanes' DOP_*)
        constexpr uint8_t D_SAT = 0x04, D_UNSIGNED = 0x08, D_CONST = 0x10, D_FIXED = 0x20;
        // the job flags the lane unit takes
        constexpr uint8_t J_SAT = 0x08, J_UNSIGNED = 0x10;
        constexpr uint8_t TAG_DOP = 1, TAG_JOB = 2, PD_AUTO = 0x01, PD_APPEND = 0x02, PD_NOOUT = 0xFF,
                          PF_CLEAR = 0x01;
        constexpr uint8_t OVERLAY_FIRST = 0x80, OVERLAY_LAST = 0xBF;
        constexpr unsigned ISSUE = 3, HAND_OFF = 10, JOB_START = 20, PER_ELEMENT = 2;
        constexpr uint8_t DPSTEP_NONE = 0xFF;
        constexpr uint16_t ELEM_NONE = 0xFFFF;

        bool dop_op(uint8_t op)
        {
            switch (op)
            {
            case VCOPY:
            case VFILL:
            case VLD:
            case VST:
            case VSHUF:
            case VLUT:
            case VADD:
            case VSUB:
            case VMUL:
            case VSCALE:
            case VABS:
            case VNEG:
            case VMIN2:
            case VMAX2:
            case VAVG:
            case VSUM:
            case VDOT:
            case VMAX:
            case VMIN:
            case VGATHER:
            case VCMP:
            case VSHL:
            case VSAR:
            case VSHR:
            case VAND:
            case VOR:
            case VXOR: return true;
            default: return false; // SAXPY, VLERP, VCLAMP, VSEL, VRAMP and VRAND are open: E_BADJOB until settled
            }
        }

        /// The lane width in bits by DOP's +1.
        unsigned lane_bits(uint8_t mode) { return 8u << (mode & 3); }

        uint8_t format_of(unsigned bits, bool fixed)
        {
            return fixed ? ooap::FIXED : bits == 8 ? ooap::INT8 : bits == 16 ? ooap::INT16 : ooap::INT32;
        }

        /// An exception's flags as one ERRCODE class bit, and its status: the first of OVF, UNF, DZ, OPERR.
        uint8_t class_of(uint8_t f)
        {
            return f & ooap::OVF ? ooap::OVF : f & ooap::UNF ? ooap::UNF : f & ooap::DZ ? ooap::DZ : f & ooap::OPERR;
        }
        uint8_t status_of(uint8_t cls)
        {
            return cls == ooap::OVF   ? Ooap::E_OVF
                   : cls == ooap::UNF ? Ooap::E_UNF
                   : cls == ooap::DZ  ? Ooap::E_DZ
                                      : Ooap::E_OPERR;
        }
        uint8_t class_of_status(uint8_t s)
        {
            return s == Ooap::E_OVF   ? ooap::OVF
                   : s == Ooap::E_UNF ? ooap::UNF
                   : s == Ooap::E_DZ  ? ooap::DZ
                                      : ooap::OPERR;
        }
        bool is_exception(uint8_t s) { return s >= Ooap::E_OVF && s <= Ooap::E_OPERR; }
        bool overlay_op(uint8_t op) { return op >= OVERLAY_FIRST && op <= OVERLAY_LAST; }

        /// A lane's bits of a register, as a signed or unsigned integer.
        int64_t lane_value(const uint8_t *p, unsigned bytes, bool uns)
        {
            uint64_t v = 0;
            for (unsigned i = 0; i < bytes; ++i)
                v |= uint64_t{p[i]} << (8 * i);
            const unsigned w = 8 * bytes;
            if (!uns && (v >> (w - 1) & 1))
                return static_cast<int64_t>(v | (~uint64_t{0} << w));
            return static_cast<int64_t>(v);
        }
        void put_lane(uint8_t *p, unsigned bytes, int64_t v)
        {
            for (unsigned i = 0; i < bytes; ++i)
                p[i] = static_cast<uint8_t>(static_cast<uint64_t>(v) >> (8 * i));
        }
        uint64_t slot_at(const uint8_t *p)
        {
            uint64_t v = 0;
            for (unsigned i = 0; i < 8; ++i)
                v |= uint64_t{p[i]} << (8 * i);
            return v;
        }
    } // namespace

    // ---- the registers ------------------------------------------------------------------------------------------

    uint8_t Ooap::direct_peek(uint32_t o) const
    {
        if (o >= DWIN && o < DWIN + DWIN_SIZE)
        {
            const unsigned b = dr_byte_ + (o - DWIN);
            return b < VREG_SIZE ? vregs_[dr_reg_][b] : 0xFF; // past the register's last byte, $FF
        }
        if (o >= DSEEK && o < DSEEK + seek_.size())
            return seek_[o - DSEEK];
        switch (o)
        {
        case DWPTR: return dw_byte_;
        case DWPTR + 1: return dw_reg_;
        case DRPTR: return dr_byte_;
        case DRPTR + 1: return dr_reg_;
        case DSTAT:
            return static_cast<uint8_t>((run_.on ? DS_BUSY : 0) | (ddone_ ? DS_DONE : 0) | (derr_ ? DS_ERR : 0) |
                                        (dirq_ ? DS_IRQ : 0) | dclass_);
        case DERR: return derr_;
        case VL: return vl_;
        case DELEM: return static_cast<uint8_t>(delem_);
        case DELEM + 1: return static_cast<uint8_t>(delem_ >> 8);
        case DPSTEP: return dpstep_;
        case DCTL: return dctl_;
        default: return 0xFF; // DIN, DOP and DRUN are write-only; $62-$63 and $79-$7A kept
        }
    }

    bool Ooap::direct_write(uint32_t o, uint8_t data)
    {
        if (o >= DWIN && o < DWIN + DWIN_SIZE)
            return true; // read-only
        if (o < DIN || o > DCTL)
            return false;
        if (o == DCTL)
        {
            dctl_ = data & DC_IEN;
            if (data & DC_IACK)
                dirq_ = false;
            return true;
        }
        if (o == DIN + 2 || o == DIN + 3)
            return true; // kept for the direct mode's growth
        if (o == DSTAT || o == DERR || o == DELEM || o == DELEM + 1 || o == DPSTEP)
            return true; // read-only
        if (run_.on)
        {
            direct_error(dp::E_BUSY); // ignored; the run goes on
            return true;
        }
        switch (o)
        {
        case DIN:
        case DIN + 1: din(data); break;
        case DWPTR:
        case DRPTR:
            if (data >= VREG_SIZE)
                direct_error(dp::E_PARAM);
            else
            {
                (o == DWPTR ? dw_byte_ : dr_byte_) = data;
                if (o == DWPTR)
                    din_full_ = false;
            }
            break;
        case DWPTR + 1:
        case DRPTR + 1:
            if (data >= VREGS)
                direct_error(dp::E_PARAM);
            else
            {
                (o == DWPTR + 1 ? dw_reg_ : dr_reg_) = data;
                if (o == DWPTR + 1)
                    din_full_ = false;
            }
            break;
        case DOP:
        case DOP + 1:
        case DOP + 2: dop_[o - DOP] = data; break;
        case DOP + 3:
        {
            dop_[3] = data;
            if (const uint8_t s = dop_refused(dop_.data()))
            {
                direct_error(s); // nothing changes
                break;
            }
            Step st;
            st.tag = TAG_DOP;
            std::copy(dop_.begin(), dop_.end(), st.body.begin());
            issue({st}, true, 0);
            break;
        }
        case DRUN:
            if (data == 0 || data > PROGS || !progs_[data].defined)
                direct_error(E_BADJOB);
            else
                issue(progs_[data].steps, false, data);
            break;
        case VL:
            if (data < 1 || data > VREG_SIZE)
                direct_error(dp::E_PARAM);
            else
                vl_ = data;
            break;
        default:
            if (o >= DSEEK && o < DSEEK + seek_.size())
            {
                seek_[o - DSEEK] = data;
                if (o == DSEEK + seek_.size() - 1)
                    write_seek(); // the seek is taken at its last byte
            }
            break;
        }
        return true;
    }

    void Ooap::write_seek()
    {
        const uint16_t h = static_cast<uint16_t>(seek_[0] | seek_[1] << 8);
        const uint32_t at = static_cast<uint32_t>(seek_[2] | seek_[3] << 8 | seek_[4] << 16);
        seek_on_ = seek_bad_ = false;
        if (!h)
            return; // off
        const Handle *hd = h == VREG_HANDLE ? nullptr : handle(h);
        if (!hd || at >= hd->size)
        {
            seek_bad_ = true; // DIN's writes are dropped until a good seek or the next issue's run ends
            direct_error(hd ? dp::E_RANGE : dp::E_HANDLE);
            return;
        }
        seek_on_ = true;
        seek_at_ = at;
    }

    void Ooap::din(uint8_t data)
    {
        if (seek_bad_)
            return;
        if (seek_on_)
        {
            const uint16_t h = static_cast<uint16_t>(seek_[0] | seek_[1] << 8);
            const Handle *hd = handle(h);
            if (!hd)
                direct_error(dp::E_HANDLE);
            else if (seek_at_ >= hd->size)
                direct_error(dp::E_RANGE); // dropped
            else
                memory()[hd->addr + seek_at_++] = data;
            return; // AUTO never fires while a seek is on
        }
        if (din_full_)
        {
            direct_error(dp::E_RANGE); // dropped; DWPTR stays at 63
            return;
        }
        const unsigned b = dw_byte_;
        vregs_[dw_reg_][b] = data;
        if (b == VREG_SIZE - 1)
            din_full_ = true;
        else
            ++dw_byte_;
        // AUTO: the write of the input register's byte VL x w - 1, at its first DOP step's lane width
        for (unsigned p = 1; p <= PROGS; ++p)
        {
            const Program &pg = progs_[p];
            if (!pg.defined || !pg.autorun || pg.in != dw_reg_)
                continue;
            const auto first = std::find_if(pg.steps.begin(), pg.steps.end(),
                                            [](const Step &s) { return s.tag == TAG_DOP; });
            if (first == pg.steps.end())
                continue;
            const unsigned w = lane_bits(first->body[1]) / 8;
            if (unsigned{vl_} * w - 1 == b)
            {
                issue(pg.steps, false, static_cast<uint8_t>(p));
                break;
            }
        }
    }

    // ---- the checks ---------------------------------------------------------------------------------------------

    uint8_t Ooap::dop_refused(const uint8_t *d)
    {
        const uint8_t mode = d[1];
        if (!dop_op(d[0]) || (mode & 0xC0) || (mode & 3) == 3)
            return E_BADJOB;
        if ((mode & D_FIXED) && (lane_bits(mode) != 32 || (mode & D_UNSIGNED)))
            return E_BADJOB;
        return 0;
    }

    ooap::Memory Ooap::direct_memory()
    {
        return [this](uint16_t h, ooap::Span &out) {
            if (h == VREG_HANDLE)
            {
                out = {vregs_[0].data(), VREGS * VREG_SIZE};
                return true;
            }
            const Handle *hd = handle(h);
            if (!hd)
                return false;
            out = {memory() + hd->addr, hd->size};
            return true;
        };
    }

    uint8_t Ooap::job_step_refused(const uint8_t *rec)
    {
        if (overlay_op(rec[0]))
            return start_overlay_job(rec, true, true); // the front end's checks, as a JOB's
        return ooap::check_job(ooap::Job::parse(rec), direct_memory());
    }

    // ---- PROG_DEF and PROG_FREE ---------------------------------------------------------------------------------

    DpCard::Outcome Ooap::prog_def(const Command &c, Reply &r)
    {
        if (run_.on || loading_)
            return Outcome::Wait; // for a run under way, and behind UCLOAD's transfer
        const unsigned len = c.len;
        r.status = dp::E_PARAM;
        if (len < 4)
            return Outcome::Done;
        const uint8_t n = c.args[0], in = c.args[1], out = c.args[2], fl = c.args[3];
        if (n == 0 || n > PROGS || in >= VREGS || (out >= VREGS && out != PD_NOOUT) || (fl & ~(PD_AUTO | PD_APPEND)))
            return Outcome::Done;
        const bool append = fl & PD_APPEND;
        if (append && !progs_[n].defined)
            return Outcome::Done;
        std::vector<Step> steps;
        for (unsigned at = 4; at < len;)
        {
            Step s;
            s.tag = c.args[at++];
            const unsigned body = s.tag == TAG_DOP ? 4 : s.tag == TAG_JOB ? JOB_LEN : 0;
            if (!body || at + body > len)
                return Outcome::Done; // an unknown tag, or a step cut off by LEN
            std::copy_n(c.args.data() + at, body, s.body.begin());
            at += body;
            steps.push_back(s);
        }
        if ((append ? progs_[n].steps.size() : 0) + steps.size() > PROG_STEPS)
            return Outcome::Done;
        Program p = append ? progs_[n] : Program{};
        if (!append)
        {
            p.in = in;
            p.out = out;
            p.autorun = fl & PD_AUTO;
        }
        p.steps.insert(p.steps.end(), steps.begin(), steps.end());
        p.defined = true;
        if (!append && p.autorun)
        {
            if (std::none_of(p.steps.begin(), p.steps.end(), [](const Step &s) { return s.tag == TAG_DOP; }))
                return Outcome::Done;
            for (unsigned q = 1; q <= PROGS; ++q)
                if (q != n && progs_[q].defined && progs_[q].autorun && progs_[q].in == in)
                    return Outcome::Done;
        }
        // each step checked as it would be at its run; the first failure is the status, nothing defined
        for (const Step &s : steps)
        {
            const uint8_t st = s.tag == TAG_DOP ? dop_refused(s.body.data()) : job_step_refused(s.body.data());
            if (st)
            {
                r.status = st;
                return Outcome::Done;
            }
        }
        progs_[n] = std::move(p);
        r.status = 0;
        return Outcome::Done;
    }

    DpCard::Outcome Ooap::prog_free(const Command &c, Reply &r)
    {
        if (run_.on)
            return Outcome::Wait;
        const uint8_t n = c.args[0], fl = c.args[1];
        if (n > PROGS || (fl & ~PF_CLEAR))
        {
            r.status = dp::E_PARAM;
            return Outcome::Done;
        }
        if (n)
            progs_[n] = Program{};
        else
            progs_.fill(Program{});
        if (fl & PF_CLEAR)
        {
            for (auto &v : vregs_)
                v.fill(0);
            reset_pointers();
            ddone_ = dirq_ = false;
            derr_ = dclass_ = 0;
            delem_ = 0; // the contract's AP_CLOSE row: DSTAT, DERR and DELEM 0
            dpstep_ = DPSTEP_NONE;
        }
        r.status = 0;
        return Outcome::Done;
    }

    uint8_t Ooap::class_free_refused(uint16_t h) const
    {
        for (const Program &p : progs_)
        {
            if (!p.defined)
                continue;
            for (const Step &s : p.steps)
            {
                if (s.tag != TAG_JOB)
                    continue;
                for (unsigned at : {12u, 22u, 32u})
                    if (static_cast<uint16_t>(s.body[at] | s.body[at + 1] << 8) == h)
                        return dp::E_BUSY;
            }
        }
        return 0;
    }

    // ---- a run --------------------------------------------------------------------------------------------------

    void Ooap::issue(std::vector<Step> steps, bool lone, uint8_t prog)
    {
        ddone_ = false;
        derr_ = dclass_ = 0;
        delem_ = ELEM_NONE;
        dpstep_ = DPSTEP_NONE;
        run_ = Run{};
        run_.on = true;
        run_.lone = lone;
        run_.prog = prog;
        run_.steps = std::move(steps);
        run_.at = edge() + ISSUE;
    }

    void Ooap::run_step()
    {
        const bool held = run_.job_step;
        run_.job_step = false;
        if (run_.next >= run_.steps.size())
        {
            end_run();
            return;
        }
        const Step &s = run_.steps[run_.next];
        uint8_t status = 0;
        unsigned cycles = 0;
        if (s.tag == TAG_JOB)
        {
            if (overlay_ == Overlay::Running || loading_)
            {
                run_.waiting = true; // until the ring's job (or UCLOAD's transfer) ends
                if (held)
                    pump();
                return;
            }
            if (overlay_op(s.body[0]))
            {
                // on the engine, over vector memory and the registers: the run goes on at its last microcycle
                status = start_overlay_job(s.body.data(), true);
                if (!status)
                {
                    run_.engine = true;
                    return;
                }
                cycles = 0;
            }
            else
            {
                cycles = exec_job_step(s.body.data(), status);
                run_.job_step = cycles != 0;
            }
        }
        else
            cycles = exec_dop(s.body.data(), status);
        if (!cycles)
        {
            // refused at its run: nothing of it written, the steps after it not run
            dpstep_ = run_.lone ? DPSTEP_NONE : static_cast<uint8_t>(run_.next);
            direct_error(status);
            end_run();
            return;
        }
        ++run_.next;
        run_.at += cycles;
        if (held && !run_.job_step)
            pump(); // a ring JOB that waited for the step's units
    }

    void Ooap::resume_direct()
    {
        if (!run_.on || !run_.waiting || overlay_ == Overlay::Running || loading_)
            return;
        run_.waiting = false;
        run_.at = edge();
        run_step(); // now, before a ring JOB waiting behind the load (the direct job goes first); an overlay step
                    // finds bank 1 as the load left it
    }

    void Ooap::direct_step_ended(const ooap::Engine::JobEnd &end)
    {
        run_.engine = false;
        run_.at = engine_at_ - 1; // the cycle its last microcycle ended
        if (end.status && !is_exception(end.status))
        {
            dpstep_ = static_cast<uint8_t>(run_.next);
            direct_error(end.status);
            end_run();
            return;
        }
        if (end.status)
            direct_exception(end.status, end.first);
        ++run_.next;
        if (run_.stopping)
        {
            run_ = Run{};
            direct_error(dp::E_ABORTED);
            ddone_ = true;
            reset_pointers();
            pump();
            return;
        }
        pump(); // a ring JOB that waited for the step's units
    }

    void Ooap::end_run()
    {
        const bool lone = run_.lone;
        const uint8_t prog = run_.prog;
        const uint8_t status = run_.status;
        run_ = Run{};
        if (status && !derr_)
            derr_ = status; // the run's own status, only if DERR is still 0
        ddone_ = dirq_ = true;
        if (!lone && prog)
        {
            const Program &p = progs_[prog];
            dw_reg_ = p.in;
            dw_byte_ = 0;
            din_full_ = false;
            if (p.out != PD_NOOUT)
            {
                dr_reg_ = p.out;
                dr_byte_ = 0;
            }
        }
        seek_.fill(0); // DSEEK goes off as the run ends
        seek_on_ = seek_bad_ = false;
        pump(); // a PROG_DEF, PROG_FREE or ring JOB that waited
    }

    void Ooap::direct_error(uint8_t status)
    {
        if (!derr_)
            derr_ = status; // the first error wins
        dirq_ = true;
    }

    void Ooap::direct_exception(uint8_t status, uint16_t element)
    {
        if (dclass_)
            return;
        dclass_ = class_of_status(status);
        delem_ = element;
        dpstep_ = run_.lone ? DPSTEP_NONE : static_cast<uint8_t>(run_.next);
        if (!run_.status)
            run_.status = status;
    }

    unsigned Ooap::exec_job_step(const uint8_t *rec, uint8_t &status)
    {
        const ooap::Job j = ooap::Job::parse(rec);
        const ooap::Mode mode{(control_ & CT_ROUND) != 0, (control_ & CT_SINGLE) != 0};
        std::array<ooap::Value, 8> regs = state_.r;
        const ooap::JobReply jr = ooap::run_job(j, mode, regs, direct_memory());
        if (jr.status && !is_exception(jr.status))
        {
            status = jr.status; // nothing written
            return 0;
        }
        for (size_t i = 0; i < regs.size(); ++i)
            if (regs[i].neg != state_.r[i].neg || regs[i].exp != state_.r[i].exp || regs[i].mant != state_.r[i].mant)
            {
                state_.r[i] = regs[i];
                if (busy_)
                    next_.r[i] = regs[i];
            }
        if (jr.status)
            direct_exception(jr.status, jr.first);
        return HAND_OFF + JOB_START + PER_ELEMENT * ooap::job_elements(j);
    }

    unsigned Ooap::exec_dop(const uint8_t *d, uint8_t &status)
    {
        const uint8_t op = d[0], mode = d[1];
        const unsigned bits = lane_bits(mode), bytes = bits / 8, lanes_in = VREG_SIZE / bytes;
        const bool fixed = mode & D_FIXED, uns = mode & D_UNSIGNED, cnst = mode & D_CONST;
        const uint8_t fmt = format_of(bits, fixed);
        const uint8_t flags = static_cast<uint8_t>((mode & D_SAT ? J_SAT : 0) | (uns ? J_UNSIGNED : 0));
        const unsigned dst = d[2] >> 4, src = d[2] & 15, src2 = d[3] & 15;
        const unsigned vl = vl_, n = vl * bytes;
        if (n > VREG_SIZE)
        {
            status = E_BADJOB; // VL lanes don't fit a register at this width
            return 0;
        }
        const unsigned slots = (n + 7) / 8;
        // B: the second source, or the constant in every lane
        std::array<uint8_t, VREG_SIZE> bsrc{};
        if (cnst)
        {
            int64_t k = uns ? int64_t{d[3]} : int64_t{static_cast<int8_t>(d[3])};
            if (fixed)
                k *= 65536; // the byte, sign-extended, in 16.16
            for (unsigned i = 0; i < lanes_in; ++i)
                put_lane(bsrc.data() + i * bytes, bytes, k);
        }
        else
            bsrc = vregs_[src2];
        const std::array<uint8_t, VREG_SIZE> a = vregs_[src];
        std::array<uint8_t, VREG_SIZE> out = vregs_[dst];
        uint8_t first_flags = 0;
        int first_lane = -1;
        const auto exception = [&](int lane, uint8_t f) {
            if (f && first_lane < 0)
            {
                first_lane = lane;
                first_flags = f;
            }
        };

        switch (op)
        {
        case VLD:
        case VST:
        case VGATHER:
        {
            const uint16_t h = static_cast<uint16_t>(seek_[0] | seek_[1] << 8);
            const Handle *hd = seek_on_ ? handle(h) : nullptr;
            if (!hd)
            {
                status = dp::E_HANDLE; // no seek on (the contract leaves it open)
                return 0;
            }
            if (seek_at_ >= hd->size)
            {
                status = dp::E_RANGE; // the handle, freed and allocated again, no longer holds the seek (R161-3)
                return 0;
            }
            uint8_t *m = memory() + hd->addr;
            if (op == VGATHER)
            {
                // the table: the handle as it is now, from the seek on; the sums in 64 bits
                const uint64_t entries = (uint64_t{hd->size} - seek_at_) / bytes;
                for (unsigned i = 0; i < vl; ++i)
                {
                    const int64_t idx = lane_value(a.data() + i * bytes, bytes, uns);
                    int64_t v = 0;
                    if (idx >= 0 && static_cast<uint64_t>(idx) < entries)
                        v = lane_value(m + uint64_t{seek_at_} + static_cast<uint64_t>(idx) * bytes, bytes, uns);
                    else
                        exception(static_cast<int>(i), ooap::OPERR);
                    put_lane(out.data() + i * bytes, bytes, v);
                }
                break;
            }
            if (uint64_t{seek_at_} + n > hd->size)
            {
                status = dp::E_RANGE; // nothing moved
                return 0;
            }
            if (op == VLD)
                std::memcpy(out.data(), m + seek_at_, n);
            else
                std::memcpy(m + seek_at_, a.data(), n);
            break;
        }
        case VSHUF:
        case VLUT:
            for (unsigned i = 0; i < vl; ++i)
            {
                int64_t v = 0;
                if (op == VSHUF)
                {
                    const uint64_t idx = static_cast<uint64_t>(lane_value(bsrc.data() + i * bytes, bytes, true));
                    if (idx < lanes_in)
                        v = lane_value(a.data() + idx * bytes, bytes, uns);
                }
                else
                {
                    const unsigned idx = a[i * bytes] & 15;
                    v = lane_value(bsrc.data() + idx * bytes, bytes, uns);
                }
                put_lane(out.data() + i * bytes, bytes, v);
            }
            break;
        case VSUM:
        case VDOT:
        case VMAX:
        case VMIN:
        {
            ooap::Int128 t = 0;
            int64_t best = 0, at = -1;
            for (unsigned i = 0; i < vl; ++i)
            {
                const int64_t p = lane_value(a.data() + i * bytes, bytes, uns);
                if (op == VSUM)
                    t += p;
                else if (op == VDOT)
                {
                    const ooap::Int128 prod = ooap::Int128{p} * lane_value(bsrc.data() + i * bytes, bytes, uns);
                    t += fixed ? prod >> 16 : prod;
                }
                else if (at < 0 || (op == VMAX ? p > best : p < best))
                {
                    best = p;
                    at = i;
                }
            }
            if (op == VSUM || op == VDOT)
            {
                uint8_t f = 0;
                best = ooap::ints::fit(t, fmt, uns, mode & D_SAT, f);
                exception(0, f);
            }
            put_lane(out.data(), bytes, best);
            if (op == VMAX || op == VMIN)
                put_lane(out.data() + bytes, bytes, at);
            break;
        }
        default:
        {
            const std::vector<int64_t> regs{lane_value(bsrc.data(), bytes, uns)}; // VFILL's and VSCALE's R[s]
            for (unsigned s = 0; s < slots; ++s)
            {
                ooap::lanes::Result res;
                ooap::lanes::run(op, bits, slot_at(a.data() + 8 * s), slot_at(bsrc.data() + 8 * s), flags, 0, regs,
                                 fixed, s * (64 / bits), res);
                const unsigned per = 64 / bits;
                for (unsigned i = 0; i < per && s * per + i < vl; ++i)
                {
                    const unsigned lane = s * per + i;
                    put_lane(out.data() + lane * bytes, bytes, static_cast<int64_t>(res.slot >> (bits * i)));
                    if (res.flagged >> i & 1)
                        exception(static_cast<int>(lane),
                                  res.flags); // the lane's own flag: OVF is the only lane exception
                }
            }
            break;
        }
        }
        if (op != VST)
            vregs_[dst] = out;
        if (first_lane >= 0)
            direct_exception(status_of(class_of(first_flags)), static_cast<uint16_t>(first_lane));
        return std::max(1u, slots);
    }

    // ---- the resets ---------------------------------------------------------------------------------------------

    void Ooap::reset_pointers()
    {
        dw_byte_ = dw_reg_ = dr_byte_ = dr_reg_ = 0;
        din_full_ = false;
        seek_.fill(0);
        seek_on_ = seek_bad_ = false;
        seek_at_ = 0;
        vl_ = VL_INIT;
        dctl_ = 0;
    }

    void Ooap::abort_run()
    {
        if (!run_.on)
            return;
        if (run_.engine)
        {
            run_.stopping = true; // between steps: the engine's step ends first
            return;
        }
        run_ = Run{};
        direct_error(dp::E_ABORTED);
        ddone_ = true;
    }

    void Ooap::class_stop()
    {
        abort_run();
        reset_pointers();
    }

    void Ooap::class_free_all()
    {
        progs_.fill(Program{});
        for (auto &v : vregs_)
            v.fill(0);
    }

    void Ooap::clear_direct()
    {
        run_ = Run{};
        progs_.fill(Program{});
        for (auto &v : vregs_)
            v.fill(0);
        reset_pointers();
        dop_.fill(0);
        ddone_ = dirq_ = false;
        derr_ = dclass_ = 0;
        delem_ = ELEM_NONE;
        dpstep_ = DPSTEP_NONE;
    }
} // namespace ooe::emu
