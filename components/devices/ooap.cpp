/**
 * @file ooap.cpp
 * @brief The OO-AP's scalar unit (ooap.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "ooap.h"

#include <algorithm>
#include <memory>
#include <string>

namespace ooe::emu
{
    namespace
    {
        enum Op : uint8_t
        {
            NOP = 0x00,
            FLD = 0x01,
            FST = 0x02,
            FMOV = 0x03,
            FNEG = 0x04,
            FABS = 0x05,
            FADD = 0x08,
            FSUB = 0x09,
            FMUL = 0x0A,
            FDIV = 0x0B,
            FCMP = 0x0C,
            FSQRT = 0x0D,
            FINT = 0x10,
            FTRUNC = 0x11,
            FSIN = 0x18, // to FLN: the transcendentals
            FATAN2 = 0x1C,
            FEXP = 0x1D,
            FLN = 0x1E,
            FXMUL = 0x20,
            FXDIV = 0x21,
            FXRECIP = 0x22,
            FTOA = 0x30,
            ATOF = 0x31,
        };
        constexpr uint8_t OP_MASK = 0x3F, OP_REG = 0x40, OP_BAD = 0x80;
        constexpr unsigned REFUSED = 1; ///< a NOP's microcycles, and a refused command's

        uint32_t get32(const ooap::Bytes &b, size_t at)
        {
            return uint32_t{b[at]} | uint32_t{b[at + 1]} << 8 | uint32_t{b[at + 2]} << 16 | uint32_t{b[at + 3]} << 24;
        }
        void put32(ooap::Bytes &b, uint32_t v)
        {
            for (size_t i = 0; i < 4; ++i)
                b[i] = static_cast<uint8_t>(v >> (8 * i));
        }

        /// A register's value in the HLE's form (MBF's exponent byte, a 32-bit mantissa) and the engine's (the
        /// mantissa's 40 bits with its leading 1 at bit 39, the exponent unbiased; docs/microword.md, "The crossbar").
        std::array<uint64_t, 3> engine_form(const ooap::Value &v)
        {
            if (v.zero())
                return {0, 0, 0};
            return {uint64_t{v.mant} << 8, static_cast<uint64_t>(int{v.exp} - 128) & ooap::E_MASK, v.neg ? 1u : 0u};
        }
        /// Back, normalized, its mantissa's low 8 bits dropped, past MBF's range 0 or its largest.
        ooap::Value hle_form(uint64_t m, uint64_t e, unsigned sign)
        {
            ooap::Value v;
            m &= ooap::M_MASK;
            if (!m)
                return v;
            int x = static_cast<int>(e & ooap::E_MASK);
            if (x & 0x800)
                x -= 0x1000;
            while (!(m >> (ooap::M_BITS - 1)))
                m <<= 1, --x;
            x += 128;
            if (x <= 0)
                return v;
            v.neg = sign & 1;
            v.exp = static_cast<uint8_t>(std::min(x, 255));
            v.mant = x > 255 ? 0xFFFFFFFFu : static_cast<uint32_t>(m >> 8);
            return v;
        }

        /// Bank 0's compiled-in image, parsed and booted on `engine`: the one decision DP_FEATURES's OVERLAYS, VER's
        /// revision and UCLOAD go by, so a refusal in Engine::boot can't leave OVERLAYS set (R152-4).
        /// @return whether it booted; `f` is the parsed image
        bool boot_firmware(ooap::Engine &engine, ooap::McFile &f)
        {
            return ooap::McFile::parse(Ooap::firmware_image(), 0, f) && engine.boot(f);
        }

        DpCard::Identity identity_of()
        {
            DpCard::Identity i;
            i.id = Ooap::ID;
            i.cls = dp::CLASS_MATH;
            i.device = Ooap::DEVICE;
            i.memsize = Ooap::MEMSIZE;
            i.unit = Ooap::SLOT;
            i.features[0] = dp::F_FWUPDATE | dp::F_READ | dp::F_WIDE | dp::F_SELFTEST;
            // OVERLAYS only if bank 0's image boots, as boot_engine() boots it: with it refused, UCLOAD and the
            // overlay ops are refused too (R150-7). The card's own engine isn't made yet: a scratch one, on the heap
            // (a control store is too big for the stack)
            ooap::McFile f;
            const bool boots = boot_firmware(*std::make_unique<ooap::Engine>(), f);
            i.features[2] = Ooap::F_JOBS | (boots ? Ooap::F_OVERLAYS : 0);
            i.name = "OO-AP";
            i.fw_major = Ooap::HOST_MAJOR;
            i.fw_minor = Ooap::HOST_MINOR;
            i.fw_build = Ooap::BUILD;
            return i;
        }
    } // namespace

    Ooap::Ooap(timebase::ClockDomain clock) : DpCard(identity_of()), clock_(clock)
    {
        engine_.attach_memory(memory(), memory_size());
        engine_.attach_registers(vregs_[0].data(), VREGS * VREG_SIZE);
        engine_.set_hle([this] {
            // the command served at the CJV: the HLE runs it as it was written (its REGSEL, FMT and mode), on the
            // registers as the overlay has left them (R150-1)
            from_engine();
            served_ = state_.r;
            next_ = state_;
            next_err_ = 0;
            return run(cmd_, cmd_regsel_, cmd_fmt_, cmd_control_, next_err_);
        });
        boot_engine();
    }

    // ---- the registers -----------------------------------------------------------------------------------

    uint8_t Ooap::own_peek(uint32_t o) const
    {
        if ((o >= DWIN && o < DWIN + DWIN_SIZE) || (o >= DIN && o <= DCTL))
            return direct_peek(o);
        if (o >= OPBUF && o < OPBUF + state_.opbuf.size())
            return state_.opbuf[o - OPBUF];
        if (o >= TEXT && o < TEXT + TEXT_SIZE)
            return state_.text[o - TEXT];
        if (o >= OVINFO && o < OVINFO + OVINFO_SIZE)
        {
            const OvInfo &v = ovinfo_;
            const unsigned k = o - OVINFO;
            if (k >= 8)
                return v.loaded && k - 8 < v.name.size() ? static_cast<uint8_t>(v.name[k - 8]) : uint8_t{' '};
            if (!v.loaded)
                return 0;
            switch (k)
            {
            case 0: return 1;
            case 1: return v.revision;
            case 2:
            case 3: return static_cast<uint8_t>(v.calls >> (8 * (k - 2)));
            default: return static_cast<uint8_t>(v.crc >> (8 * (k - 4)));
            }
        }
        switch (o)
        {
        case VER:
            return static_cast<uint8_t>((ID & 0x0F) << 4 | (firmware_revision_ & 0x0F));
        case STATUS:
        {
            const bool jobs = engine_job();
            return static_cast<uint8_t>((busy_ ? ST_BUSY : 0) | (done_ ? ST_DONE : 0) |
                                        (done_ && errcode_ ? ST_ERR : 0) | (irq_ ? ST_IRQ : 0) |
                                        (jobs ? ST_JOBS : ST_IDLE) |
                                        ((control_ & CT_RUN) && !engine_.halted() ? 0 : ST_HALTED) |
                                        (ready() ? ST_UCODE : 0));
        }
        case CONTROL:
            return control_;
        case PRECMD:
            return precmd_;
        case ERRCODE:
            return errcode_;
        case UPC:
            return static_cast<uint8_t>(engine_.upc());
        case UPC + 1:
            return static_cast<uint8_t>(engine_.upc() >> 8);
        case UBRK:
            return static_cast<uint8_t>(ubrk_);
        case UBRK + 1:
            return static_cast<uint8_t>(ubrk_ >> 8);
        case dp::OWN_SIZE - 1:
            return ID;
        default:
            return 0xFF;
        }
    }

    void Ooap::own_write(uint32_t o, uint8_t data)
    {
        if (o >= OPBUF && o < OPBUF + state_.opbuf.size())
        {
            state_.opbuf[o - OPBUF] = data;
            // PRECMD (host 0.4): the write of OPBUF's last byte starts it, as a CMD write of it would; a 16-bit
            // store to $0E-$0F writes $0E first, so it starts on the second byte
            if (o == OPBUF + state_.opbuf.size() - 1 && precmd_)
                start(precmd_);
            return;
        }
        if (direct_write(o, data))
            return;
        if (o >= TEXT && o < TEXT + TEXT_SIZE)
        {
            state_.text[o - TEXT] = data;
            return;
        }
        switch (o)
        {
        case CONTROL:
            write_control(data);
            break;
        case CMD:
            start(data);
            break;
        case PRECMD:
            precmd_ = data;
            break;
        case REGSEL:
            regsel_ = data;
            break;
        case FMT:
            fmt_ = data;
            break;
        case UBRK:
            ubrk_ = static_cast<uint16_t>((ubrk_ & 0xFF00) | data);
            engine_.set_ubrk(ubrk_);
            break;
        case UBRK + 1:
            ubrk_ = static_cast<uint16_t>((ubrk_ & 0x00FF) | (data & 0x9F) << 8);
            engine_.set_ubrk(ubrk_);
            break;
        default:
            break;
        }
    }

    void Ooap::write_control(uint8_t data)
    {
        if (data & CT_RESET)
            reset_scalar();
        if (data & CT_IACK)
            irq_ = false;
        const bool was = control_ & CT_RUN, runs = data & CT_RUN;
        control_ = data & (CT_RUN | CT_IEN | CT_ROUND | CT_SINGLE);
        engine_.set_control(control_);
        if (engine_job() || cmd_in_engine_)
        {
            // the engine's time: RUN goes on from the next edge, a halt (RUN clear, or UBRK met) at RUN or STEP
            if (runs && (!was || engine_.halted()))
            {
                engine_.resume();
                engine_at_ = edge() + 1;
            }
            else if (!runs && (data & CT_STEP))
            {
                engine_.resume();
                engine_step();
            }
            return;
        }
        if (!busy_)
            return;
        if (was && !runs)
        {
            const timebase::Cycles at = clock_.cycles_at(now_);
            left_ = end_ > at ? end_ - at : 0;
        }
        else if (!was && runs)
            end_ = edge() + left_;
        if (!runs && (data & CT_STEP) && (!left_ || !--left_))
            finish();
    }

    // ---- resets ------------------------------------------------------------------------------------------

    void Ooap::reset_scalar()
    {
        precmd_ = 0; // after every reset, CONTROL's RESET among them (spec, section 4)
        busy_ = done_ = irq_ = false;
        errcode_ = 0;
        cmd_in_engine_ = false;
        engine_.reset_scalar(); // a running overlay job goes on (spec, section 4)
    }

    void Ooap::class_reset()
    {
        reset_scalar();
        control_ = CONTROL_INIT;
        // DP_CTRL's RESET and /RESET: a running overlay job stops with no REPLY (the ring that held it is emptied),
        // and a load under way is abandoned with its transfer, leaving bank 1 empty; a loaded overlay is kept
        engine_.reset();
        engine_.set_control(control_);
        overlay_ = Overlay::Idle;
        if (direct_engine_ || run_.on)
        {
            // a program's overlay step on the engine stops at once with it (DP_CTRL's RESET, /RESET)
            direct_engine_ = false;
            run_ = Run{};
            direct_error(dp::E_ABORTED);
            ddone_ = true;
            reset_pointers();
        }
        if (loading_)
            empty_overlay();
        loading_ = false;
        load_.clear();
    }

    void Ooap::class_empty()
    {
        clear_direct();
        state_ = {};
        ubrk_ = 0;
        regsel_ = fmt_ = 0;
        boot_engine(); // FWRESTART and power-on: bank 0 again, bank 1 empty, OVINFO none
    }

    // ---- time --------------------------------------------------------------------------------------------

    timebase::Cycles Ooap::edge() const
    {
        const timebase::Cycles c = clock_.cycles_at(now_);
        return clock_.time_of(c) < now_ ? c + 1 : c;
    }

    DpCard::Tick Ooap::class_next_event() const
    {
        Tick hle = busy_ && !cmd_in_engine_ && (control_ & CT_RUN) ? clock_.time_of(end_) : NO_EVENT;
        if (run_timed())
            hle = std::min(hle, clock_.time_of(run_.at));
        return engine_runs() ? std::min(hle, clock_.time_of(engine_at_)) : hle;
    }

    void Ooap::class_advance(Tick t)
    {
        if (busy_ && !cmd_in_engine_ && (control_ & CT_RUN) && clock_.time_of(end_) <= t)
            finish();
        for (;;)
        {
            // the engine and the direct mode, in time order (the engine first on a tie: a ring job's end is seen
            // by a direct JOB step waiting for it at that tick)
            const Tick e = engine_runs() ? clock_.time_of(engine_at_) : NO_EVENT;
            const Tick d = run_timed() ? clock_.time_of(run_.at) : NO_EVENT;
            if (e <= t && e <= d)
            {
                ++engine_at_;
                engine_step();
            }
            else if (d <= t)
                run_step();
            else
                break;
        }
    }

    void Ooap::start(uint8_t cmd)
    {
        if (busy_)
            return;
        done_ = false;
        errcode_ = 0;
        next_ = state_;
        next_err_ = 0;
        if (!ready())
        {
            next_err_ = ooap::NOUCODE;
            finish();
            return;
        }
        if (engine_job())
        {
            // written while an overlay op runs: BUSY now, and served at its jnext (ooap issue 29, D9.2)
            busy_ = cmd_in_engine_ = true;
            cmd_ = cmd, cmd_regsel_ = regsel_, cmd_fmt_ = fmt_, cmd_control_ = control_;
            buffers_to_engine(); // not R0-R7: the overlay's own until the command is served (R150-1)
            engine_.command(cmd, regsel_, fmt_, state_.opbuf.data());
            return;
        }
        const unsigned cycles = run(cmd, regsel_, fmt_, control_, next_err_);
        busy_ = true;
        left_ = cycles;
        end_ = edge() + cycles;
    }

    void Ooap::finish()
    {
        state_ = next_;
        errcode_ = next_err_;
        busy_ = false;
        done_ = irq_ = true;
    }

    // ---- the scalar commands -------------------------------------------------------------------------------

    unsigned Ooap::run(uint8_t cmd, uint8_t regsel, uint8_t fmt, uint8_t control, uint8_t &err)
    {
        const uint8_t op = cmd & OP_MASK;
        const ooap::Mode mode{(control & CT_ROUND) != 0, (control & CT_SINGLE) != 0};
        ooap::Value &d = next_.r[regsel >> 4 & 7];
        const ooap::Value s = state_.r[regsel & 7];
        ooap::Bytes &buf = next_.opbuf;
        if (cmd & OP_BAD)
        {
            err |= ooap::BADOP;
            return REFUSED;
        }

        // Those that take no source operand.
        switch (op)
        {
        case NOP:
            return REFUSED;
        case FST:
            ooap::store(s, fmt, mode, buf, err);
            return err & ooap::BADOP ? REFUSED : 12;
        case FXMUL:
            put32(buf, ooap::fixed_mul(get32(buf, 0), get32(buf, 4)));
            return 8;
        case FXDIV:
            put32(buf, ooap::fixed_div(get32(buf, 0), get32(buf, 4), err)); // OPERR and DZ (host 0.4, D1)
            return 45;
        case FXRECIP:
            put32(buf, ooap::fixed_recip(get32(buf, 0)));
            return 40;
        case FTOA:
        {
            const std::string t = ooap::ftoa(s, mode);
            next_.text = {};
            std::copy_n(t.begin(), std::min(t.size(), size_t{TEXT_SIZE - 1}), next_.text.begin());
            return 1200;
        }
        case ATOF:
        {
            const auto &t = state_.text;
            d = ooap::atof(std::string(t.begin(), std::find(t.begin(), t.end(), uint8_t{0})), mode, err);
            return 1200;
        }
        default:
            if (op >= FSIN && op <= FLN)
            {
                const bool reg = (cmd & OP_REG) != 0;
                const uint8_t dn = regsel >> 4 & 7;
                if (op == FATAN2 && dn == 7) // R[d+1] isn't there
                {
                    err |= ooap::BADOP;
                    return REFUSED;
                }
                const ooap::Value src = reg ? s : ooap::load(buf, fmt, mode, err);
                if (err & ooap::BADOP)
                    return REFUSED;
                ooap::Value second;
                d = ooap::transcendental(op, d, src, mode, err, second);
                if (op == FATAN2)
                    next_.r[dn + 1] = second;
                return op == FEXP || op == FLN ? 600 : 500;
            }
            break;
        case FLD:
        case FMOV:
        case FNEG:
        case FABS:
        case FADD:
        case FSUB:
        case FMUL:
        case FDIV:
        case FCMP:
        case FSQRT:
        case FINT:
        case FTRUNC:
        {
            const bool reg = (cmd & OP_REG) && op != FLD;
            const ooap::Value src = reg ? s : ooap::load(buf, fmt, mode, err);
            if (err & ooap::BADOP)
                return REFUSED;
            switch (op)
            {
            case FADD:
                d = ooap::add(d, src, mode, err);
                return 8;
            case FSUB:
                d = ooap::subtract(d, src, mode, err);
                return 8;
            case FMUL:
                d = ooap::multiply(d, src, mode, err);
                return 8;
            case FDIV:
                d = ooap::divide(d, src, mode, err);
                return 45;
            case FCMP:
                buf[0] = static_cast<uint8_t>(ooap::compare(d, src)); // $FF, $00 or $01
                return 8;
            case FSQRT:
                d = ooap::square_root(src, mode, err);
                return 80;
            case FINT:
            case FTRUNC:
                d = ooap::integer(src, op == FINT, mode, err);
                return 12;
            default: // FLD, FMOV, FNEG, FABS
                d = ooap::move(src, mode, err);
                if (op == FNEG)
                    d.neg = !d.neg && !d.zero();
                else if (op == FABS)
                    d.neg = false;
                return 12;
            }
        }
        }
        err |= ooap::BADOP;
        return REFUSED;
    }

    // ---- overlays (ooap issue 29, D3-D5 and D9) --------------------------------------------------------------------

    const std::vector<uint8_t> &Ooap::firmware_image()
    {
        static const std::vector<uint8_t> image = {
#include "ooap_firmware.inc"
        };
        return image;
    }

    void Ooap::boot_engine()
    {
        ooap::McFile f;
        firmware_ok_ = boot_firmware(engine_, f);
        firmware_revision_ = firmware_ok_ ? static_cast<uint8_t>(f.revision) : 0; // VER's low nibble (spec.md)
        engine_.set_control(control_);
        engine_.set_ubrk(ubrk_);
        ovinfo_ = {};
        overlay_ = Overlay::Idle;
        cmd_in_engine_ = loading_ = false;
        load_.clear();
        put_ = {};
    }

    void Ooap::empty_overlay()
    {
        engine_.empty_overlay();
        ovinfo_ = {};
    }

    DpCard::Outcome Ooap::ucload(const Command &c, Reply &r)
    {
        // its own checks first: an E_PARAM changes nothing (contracts/host.md, UCLOAD)
        const uint8_t bank = c.args[0], flags = c.args[1];
        const uint32_t length = c.u32(4);
        const bool empty = flags & U_EMPTY;
        if (!firmware_ok_ || bank != 1 || (flags & ~U_EMPTY) || c.u16(2) ||
            (empty ? length != 0 : length < UCLOAD_MIN || length > UCLOAD_MAX))
        {
            r.status = firmware_ok_ ? dp::E_PARAM : dp::E_UNKNOWN;
            return Outcome::Done;
        }
        empty_overlay(); // EMPTY's whole work, and a load's first step: bank 1 empty at the transfer's open
        if (empty)
            return Outcome::Done;
        load_.assign(length, 0);
        loading_ = true;
        open_transfer_into(c, load_);
        return Outcome::Done;
    }

    void Ooap::class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more)
    {
        (void)h;
        if (op != UCLOAD)
            return;
        loading_ = false;
        resume_direct(); // a program's JOB step that waited for the load runs now, whatever its end (R161-1)
        uint8_t reason = 0;
        if (!status)
        {
            ooap::McFile f;
            ooap::McFile::Reason why = ooap::McFile::R_NONE;
            if (ooap::McFile::parse(load_, 1, f, nullptr, &why, static_cast<int>(engine_.calls())) &&
                engine_.load_overlay(f))
                ovinfo_ = {true, static_cast<uint8_t>(f.revision), static_cast<uint16_t>(f.calls), f.crc, f.name};
            else
            {
                status = why >= ooap::McFile::R_NEEDS ? E_UCNEED : dp::E_DATA;
                reason = why;
            }
        }
        if (!ovinfo_.loaded)
            empty_overlay(); // refused or aborted: bank 1 left empty, never part written
        more.push_back(reason);
        load_.clear();
        load_.shrink_to_fit();
    }

    bool Ooap::engine_runs() const
    {
        return (engine_job() || cmd_in_engine_) && (control_ & CT_RUN) && !engine_.halted();
    }

    void Ooap::engine_step()
    {
        if (!engine_.step())
            return; // halted before the word: UBRK
        if (engine_.take_served())
        {
            cmd_in_engine_ = false;
            finish();
            served_to_engine();
        }
        if (!engine_.job_ends().empty())
        {
            const ooap::Engine::JobEnd end = engine_.job_ends().front();
            engine_.clear_job_ends();
            from_engine();
            if (direct_engine_)
            {
                direct_engine_ = false; // a program's overlay step: the run goes on from its last microcycle
                direct_step_ended(end);
                return;
            }
            ended_ = end;
            overlay_ = Overlay::Ended;
            if (run_.on && run_.waiting) // a direct JOB step waiting for it goes first (spec, section 7)
            {
                run_.waiting = false;
                run_.at = engine_at_ - 1; // the cycle the overlay's last microcycle ended
                run_step();
            }
            pump(); // its REPLY, at its last microcycle's tick
        }
    }

    void Ooap::to_engine()
    {
        for (unsigned i = 0; i < 8; ++i)
        {
            put_[i] = engine_form(state_.r[i]);
            engine_.set_register(i, put_[i][0], put_[i][1], static_cast<unsigned>(put_[i][2]));
        }
        buffers_to_engine();
    }

    void Ooap::buffers_to_engine()
    {
        engine_.set_opbuf(state_.opbuf);
        std::copy(state_.text.begin(), state_.text.end(), engine_.text().begin());
    }

    void Ooap::served_to_engine()
    {
        // only what the served command wrote: R[d], R[d+1] for FATAN2, OPBUF and TEXT; the rest are the overlay's
        const unsigned d = cmd_regsel_ >> 4 & 7;
        const bool two = (cmd_ & OP_MASK) == FATAN2 && d < 7;
        for (unsigned i = d; i <= d + (two ? 1u : 0u); ++i)
        {
            const ooap::Value &v = state_.r[i], &was = served_[i];
            if (v.neg == was.neg && v.exp == was.exp && v.mant == was.mant)
                continue; // unchanged: the engine keeps its own, which may hold more than the HLE's form
            put_[i] = engine_form(v);
            engine_.set_register(i, put_[i][0], put_[i][1], static_cast<unsigned>(put_[i][2]));
        }
        buffers_to_engine();
    }

    void Ooap::from_engine()
    {
        for (unsigned i = 0; i < 8; ++i)
        {
            const std::array<uint64_t, 3> now = {engine_.mantissa().reg(i), engine_.exponent().reg(i),
                                                 engine_.sign(i)};
            if (now == put_[i])
                continue;
            state_.r[i] = hle_form(now[0], now[1], static_cast<unsigned>(now[2]));
            if (busy_)
                next_.r[i] = state_.r[i];
            put_[i] = now;
        }
    }
} // namespace ooe::emu
