/**
 * @file ooap.cpp
 * @brief The OO-AP's scalar unit (ooap.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "ooap.h"

#include <algorithm>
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

        DpCard::Identity identity_of()
        {
            DpCard::Identity i;
            i.id = Ooap::ID;
            i.cls = dp::CLASS_MATH;
            i.device = Ooap::DEVICE;
            i.memsize = Ooap::MEMSIZE;
            i.unit = Ooap::SLOT;
            i.features[0] = dp::F_FWUPDATE | dp::F_READ | dp::F_WIDE | dp::F_SELFTEST;
            i.features[2] = Ooap::F_JOBS;
            i.name = "OO-AP";
            i.fw_major = Ooap::HOST_MAJOR;
            i.fw_minor = Ooap::HOST_MINOR;
            i.fw_build = Ooap::BUILD;
            return i;
        }
    } // namespace

    Ooap::Ooap(timebase::ClockDomain clock) : DpCard(identity_of()), clock_(clock) {}

    // ---- the registers -----------------------------------------------------------------------------------

    uint8_t Ooap::own_peek(uint32_t o) const
    {
        if (o >= OPBUF && o < OPBUF + state_.opbuf.size())
            return state_.opbuf[o - OPBUF];
        if (o >= TEXT && o < TEXT + TEXT_SIZE)
            return state_.text[o - TEXT];
        switch (o)
        {
        case VER:
            return (ID & 0x0F) << 4;
        case STATUS:
            return static_cast<uint8_t>((busy_ ? ST_BUSY : 0) | (done_ ? ST_DONE : 0) |
                                        (done_ && errcode_ ? ST_ERR : 0) | (irq_ ? ST_IRQ : 0) | ST_IDLE |
                                        (control_ & CT_RUN ? 0 : ST_HALTED) | (ready() ? ST_UCODE : 0));
        case CONTROL:
            return control_;
        case ERRCODE:
            return errcode_;
        case UPC:
        case UPC + 1:
            return 0;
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
            return;
        }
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
        case REGSEL:
            regsel_ = data;
            break;
        case FMT:
            fmt_ = data;
            break;
        case UBRK:
            ubrk_ = static_cast<uint16_t>((ubrk_ & 0xFF00) | data);
            break;
        case UBRK + 1:
            ubrk_ = static_cast<uint16_t>((ubrk_ & 0x00FF) | (data & 0x9F) << 8);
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
        busy_ = done_ = irq_ = false;
        errcode_ = 0;
    }

    void Ooap::class_reset()
    {
        reset_scalar();
        control_ = CONTROL_INIT;
    }

    void Ooap::class_empty()
    {
        state_ = {};
        ubrk_ = 0;
        regsel_ = fmt_ = 0;
    }

    // ---- time --------------------------------------------------------------------------------------------

    timebase::Cycles Ooap::edge() const
    {
        const timebase::Cycles c = clock_.cycles_at(now_);
        return clock_.time_of(c) < now_ ? c + 1 : c;
    }

    DpCard::Tick Ooap::class_next_event() const
    {
        return busy_ && (control_ & CT_RUN) ? clock_.time_of(end_) : NO_EVENT;
    }

    void Ooap::class_advance(Tick t)
    {
        if (class_next_event() <= t)
            finish();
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
        const unsigned cycles = run(cmd, next_err_);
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

    unsigned Ooap::run(uint8_t cmd, uint8_t &err)
    {
        const uint8_t op = cmd & OP_MASK;
        const ooap::Mode mode{(control_ & CT_ROUND) != 0, (control_ & CT_SINGLE) != 0};
        ooap::Value &d = next_.r[regsel_ >> 4 & 7];
        const ooap::Value s = state_.r[regsel_ & 7];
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
            ooap::store(s, fmt_, mode, buf, err);
            return err & ooap::BADOP ? REFUSED : 12;
        case FXMUL:
            put32(buf, ooap::fixed_mul(get32(buf, 0), get32(buf, 4)));
            return 30;
        case FXDIV:
            put32(buf, ooap::fixed_div(get32(buf, 0), get32(buf, 4)));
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
                const uint8_t dn = regsel_ >> 4 & 7;
                if (op == FATAN2 && dn == 7) // R[d+1] isn't there
                {
                    err |= ooap::BADOP;
                    return REFUSED;
                }
                const ooap::Value src = reg ? s : ooap::load(buf, fmt_, mode, err);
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
            const ooap::Value src = reg ? s : ooap::load(buf, fmt_, mode, err);
            if (err & ooap::BADOP)
                return REFUSED;
            switch (op)
            {
            case FADD:
                d = ooap::add(d, src, mode, err);
                return 16;
            case FSUB:
                d = ooap::subtract(d, src, mode, err);
                return 16;
            case FMUL:
                d = ooap::multiply(d, src, mode, err);
                return 30;
            case FDIV:
                d = ooap::divide(d, src, mode, err);
                return 45;
            case FCMP:
                buf[0] = static_cast<uint8_t>(ooap::compare(d, src)); // $FF, $00 or $01
                return 16;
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
} // namespace ooe::emu
