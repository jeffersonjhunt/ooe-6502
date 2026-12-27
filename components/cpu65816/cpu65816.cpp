/**
 * @file cpu65816.cpp
 * @brief W65C816S implementation, one bus cycle at a time.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Written from what the chip does, and held to Tom Harte's SingleStepTests (test_harte65816), which record every
 * cycle's address, data and pins. The decimal arithmetic is the usual nibble-at-a-time adjustment, carried through
 * four nibbles in 16-bit mode: V comes from the sum before the top nibble's adjustment, N and Z from the result,
 * and there is no extra cycle (the 65C02 takes one).
 *
 * Where the 65816 in emulation mode is not a W65C02S on the bus, it is mostly in its internal cycles, which select
 * nothing (no VDA, no VPA): an indexed page cross puts the un-carried address on the pins (the NMOS 6502's address,
 * where the 65C02 re-reads the operand), and a read-modify-write's middle cycle drives the old value as a write in
 * emulation mode (the NMOS way, but with VDA low) where native mode idles. MX's pins show a width change at the
 * instruction's end (PLP, RTI: P is pulled first and takes effect last).
 */

#include "cpu65816.h"
#include "cpu65816_detail.h"

namespace ooe::emu
{

    // --- cycles --------------------------------------------------------------

    uint8_t Cpu65816::read(uint32_t addr, uint8_t pins)
    {
        ++cycles_;
        const uint8_t v = bus_->read_cycle(addr, static_cast<uint8_t>(pins | (regs_.e ? BusCycle::STATUS_E : 0) |
                                                                     (lock_ ? BusCycle::STATUS_MLB : 0)));
        cycles_ += bus_->wait_states();
        if (bus_->take_abort())
            abort_pin_ = true;
        if (observer_)
        {
            BusCycle c{cycles_, static_cast<uint16_t>(addr), v, false, pins == (VDA | VPA), vpb_};
            c.bank = static_cast<uint8_t>(addr >> 16);
            c.status = static_cast<uint8_t>(BusCycle::STATUS_65816 | cpu_pin_ | pins | (regs_.e ? BusCycle::STATUS_E : 0) |
                                            (m8() ? BusCycle::STATUS_M : 0) | (x8() ? BusCycle::STATUS_X : 0) |
                                            (lock_ ? BusCycle::STATUS_MLB : 0));
            observer_->on_cycle(c);
        }
        return v;
    }

    void Cpu65816::write(uint32_t addr, uint8_t data, uint8_t pins)
    {
        ++cycles_;
        if (pins)
            bus_->write_cycle(addr, data, static_cast<uint8_t>(pins | (regs_.e ? BusCycle::STATUS_E : 0) |
                                                              (lock_ ? BusCycle::STATUS_MLB : 0)));
        else
            bus_->idle();
        cycles_ += bus_->wait_states();
        if (bus_->take_abort())
            abort_pin_ = true;
        if (observer_)
        {
            BusCycle c{cycles_, static_cast<uint16_t>(addr), data, true, false, vpb_};
            c.bank = static_cast<uint8_t>(addr >> 16);
            c.status = static_cast<uint8_t>(BusCycle::STATUS_65816 | cpu_pin_ | pins | (regs_.e ? BusCycle::STATUS_E : 0) |
                                            (m8() ? BusCycle::STATUS_M : 0) | (x8() ? BusCycle::STATUS_X : 0) |
                                            (lock_ ? BusCycle::STATUS_MLB : 0));
            observer_->on_cycle(c);
        }
    }

    void Cpu65816::io(uint32_t addr)
    {
        ++cycles_;
        bus_->idle();
        cycles_ += bus_->wait_states();
        if (bus_->take_abort())
            abort_pin_ = true;
        if (observer_)
        {
            BusCycle c{cycles_, static_cast<uint16_t>(addr), 0, false, false, false};
            c.bank = static_cast<uint8_t>(addr >> 16);
            c.status = static_cast<uint8_t>(BusCycle::STATUS_65816 | cpu_pin_ | (regs_.e ? BusCycle::STATUS_E : 0) |
                                            (m8() ? BusCycle::STATUS_M : 0) | (x8() ? BusCycle::STATUS_X : 0) |
                                            (lock_ ? BusCycle::STATUS_MLB : 0));
            observer_->on_cycle(c);
        }
    }

    uint8_t Cpu65816::vector_read(uint16_t addr)
    {
        vpb_ = true;
        bus_->vector_pull(true);
        const uint8_t v = read(addr, VDA);
        bus_->vector_pull(false);
        vpb_ = false;
        return v;
    }

    uint8_t Cpu65816::fetch()
    {
        const uint8_t v = read(pc_addr(), VPA);
        ++regs_.pc;
        return v;
    }



    // --- the stack -------------------------------------------------------------

    void Cpu65816::push(uint8_t v)
    {
        write_data(regs_.s, v);
        regs_.s = regs_.e ? static_cast<uint16_t>(0x0100 | lo8(regs_.s - 1u)) : static_cast<uint16_t>(regs_.s - 1);
    }

    uint8_t Cpu65816::pull()
    {
        regs_.s = regs_.e ? static_cast<uint16_t>(0x0100 | lo8(regs_.s + 1u)) : static_cast<uint16_t>(regs_.s + 1);
        return read_data(regs_.s);
    }

    void Cpu65816::push_n(uint8_t v)
    {
        write_data(regs_.s, v);
        --regs_.s;
    }

    uint8_t Cpu65816::pull_n()
    {
        ++regs_.s;
        return read_data(regs_.s);
    }

    void Cpu65816::new_stack_done()
    {
        if (regs_.e)
            regs_.s = static_cast<uint16_t>(0x0100 | lo8(regs_.s));
    }





    // --- flags -------------------------------------------------------------------

    void Cpu65816::set_flag(uint8_t f, bool on)
    {
        regs_.p = on ? static_cast<uint8_t>(regs_.p | f) : static_cast<uint8_t>(regs_.p & ~f);
    }

    void Cpu65816::set_nz(uint16_t v, bool wide)
    {
        if (wide)
        {
            set_flag(FLAG_N, v & 0x8000);
            set_flag(FLAG_Z, v == 0);
        }
        else
        {
            set_flag(FLAG_N, v & 0x80);
            set_flag(FLAG_Z, (v & 0xFF) == 0);
        }
    }

    void Cpu65816::set_p(uint8_t v)
    {
        if (regs_.e)
        {
            regs_.p = static_cast<uint8_t>(v | FLAG_M | FLAG_X);
            return;
        }
        regs_.p = v;
        if (v & FLAG_X)
        {
            regs_.x &= 0xFF;
            regs_.y &= 0xFF;
        }
    }

    void Cpu65816::set_a(uint16_t v, bool wide)
    {
        regs_.a = wide ? v : static_cast<uint16_t>((regs_.a & 0xFF00) | (v & 0xFF));
    }

    void Cpu65816::set_regs(const Registers816 &r)
    {
        regs_ = r;
        if (regs_.e)
        {
            regs_.s = static_cast<uint16_t>(0x0100 | lo8(regs_.s));
            regs_.x &= 0xFF;
            regs_.y &= 0xFF;
        }
        else if (regs_.p & FLAG_X)
        {
            regs_.x &= 0xFF;
            regs_.y &= 0xFF;
        }
    }

    // --- control -------------------------------------------------------------------

    void Cpu65816::reset()
    {
        state_ = State::Running;
        lock_ = false;
        io(pc_addr());
        io(pc_addr());
        regs_.e = true;
        regs_.d = 0;
        regs_.dbr = 0;
        regs_.pbr = 0;
        regs_.x &= 0xFF;
        regs_.y &= 0xFF;
        for (int i = 0; i < 3; ++i) // an interrupt's pushes, with nothing written
        {
            io(static_cast<uint32_t>(0x0100 | lo8(regs_.s)));
            regs_.s = static_cast<uint16_t>(0x0100 | lo8(regs_.s - 1u));
        }
        regs_.p = static_cast<uint8_t>((regs_.p | FLAG_I | FLAG_M | FLAG_X) & ~FLAG_D);
        const unsigned lo = vector_read(RESET_VECTOR);
        const unsigned hi = vector_read(RESET_VECTOR + 1);
        regs_.pc = static_cast<uint16_t>(lo | hi << 8);
    }

    unsigned Cpu65816::step()
    {
        if (state_ != State::Running)
        {
            ++cycles_;
            bus_->idle();
            const unsigned held = bus_->wait_states();
            cycles_ += held;
            return 1 + held;
        }
        return instruction();
    }

    void Cpu65816::irq()
    {
        if (state_ == State::Stopped)
            return;
        state_ = State::Running;
        if (flag(FLAG_I))
            return;
        io(pc_addr());
        io(pc_addr());
        interrupt(IRQ_VECTOR, EMU_IRQ_VECTOR, hardware_p());
    }

    void Cpu65816::nmi()
    {
        if (state_ == State::Stopped)
            return;
        state_ = State::Running;
        io(pc_addr());
        io(pc_addr());
        interrupt(NMI_VECTOR, EMU_NMI_VECTOR, hardware_p());
    }





    uint8_t Cpu65816::hardware_p() const
    {
        // In emulation mode a pushed P has bit 5 set and B (bit 4) clear for IRQ, NMI and ABORT, whatever the
        // register holds there (PLP and RTI leave 1s in bits 4 and 5), so a handler tells them from a BRK.
        return regs_.e ? static_cast<uint8_t>((regs_.p | 0x20) & ~0x10) : regs_.p;
    }



    // --- addressing --------------------------------------------------------------------

    uint32_t Cpu65816::dp(unsigned offset) const
    {
        if (regs_.e && (regs_.d & 0xFF) == 0)
            return static_cast<uint32_t>((regs_.d & 0xFF00) | (offset & 0xFF));
        return static_cast<uint16_t>(regs_.d + offset);
    }











    // --- operations ------------------------------------------------------------------------



    void Cpu65816::adc(uint16_t v, bool wide)
    {
        const unsigned a = wide ? regs_.a : regs_.a & 0xFFu;
        const unsigned b = v;
        const unsigned top = wide ? 0x8000u : 0x80u;
        const unsigned nibbles = wide ? 4 : 2;
        unsigned c = flag(FLAG_C) ? 1u : 0u;
        unsigned r = 0;
        if (!flag(FLAG_D))
        {
            r = a + b + c;
        }
        else
        {
            // A nibble at a time: each digit past 9 is adjusted and carries; the last waits until V is taken.
            for (unsigned n = 0; n < nibbles; ++n)
            {
                const unsigned shift = 4 * n, mask = 0xFu << shift;
                r = (a & mask) + (b & mask) + (c << shift) + (r & ((1u << shift) - 1));
                if (n + 1 < nibbles)
                {
                    if (r > (0x9u << shift | ((1u << shift) - 1)))
                        r += 0x6u << shift;
                    c = r > (mask | ((1u << shift) - 1)) ? 1u : 0u;
                }
            }
        }
        set_flag(FLAG_V, (~(a ^ b) & (a ^ r) & top) != 0);
        if (flag(FLAG_D) && r > (wide ? 0x9FFFu : 0x9Fu))
            r += wide ? 0x6000u : 0x60u;
        set_flag(FLAG_C, r > (wide ? 0xFFFFu : 0xFFu));
        set_a(static_cast<uint16_t>(r), wide);
        set_nz(static_cast<uint16_t>(r), wide);
    }

    void Cpu65816::sbc(uint16_t v, bool wide)
    {
        const unsigned a = wide ? regs_.a : regs_.a & 0xFFu;
        const unsigned b = (~static_cast<unsigned>(v)) & (wide ? 0xFFFFu : 0xFFu);
        const unsigned top = wide ? 0x8000u : 0x80u;
        const unsigned nibbles = wide ? 4 : 2;
        unsigned c = flag(FLAG_C) ? 1u : 0u;
        int r = 0;
        if (!flag(FLAG_D))
        {
            r = static_cast<int>(a + b + c);
        }
        else
        {
            for (unsigned n = 0; n < nibbles; ++n)
            {
                const unsigned shift = 4 * n, mask = 0xFu << shift;
                const int below = static_cast<int>((1u << shift) - 1);
                r = static_cast<int>((a & mask) + (b & mask) + (c << shift)) + (r & below);
                if (n + 1 < nibbles)
                {
                    if (r <= static_cast<int>(mask | static_cast<unsigned>(below)))
                        r -= static_cast<int>(0x6u << shift);
                    c = r > static_cast<int>(mask | static_cast<unsigned>(below)) ? 1u : 0u;
                }
            }
        }
        const auto ur = static_cast<unsigned>(r);
        set_flag(FLAG_V, (~(a ^ b) & (a ^ ur) & top) != 0);
        if (flag(FLAG_D) && r <= static_cast<int>(wide ? 0xFFFFu : 0xFFu))
            r -= wide ? 0x6000 : 0x60;
        set_flag(FLAG_C, r > static_cast<int>(wide ? 0xFFFFu : 0xFFu));
        set_a(static_cast<uint16_t>(r), wide);
        set_nz(static_cast<uint16_t>(r), wide);
    }

    void Cpu65816::compare(uint16_t reg, uint16_t v, bool wide)
    {
        const unsigned mask = wide ? 0xFFFFu : 0xFFu;
        const unsigned r = reg & mask, m = v & mask;
        set_flag(FLAG_C, r >= m);
        set_nz(static_cast<uint16_t>((r - m) & mask), wide);
    }







    uint16_t Cpu65816::asl(uint16_t v, bool wide)
    {
        set_flag(FLAG_C, v & (wide ? 0x8000 : 0x80));
        const auto r = static_cast<uint16_t>(v << 1);
        set_nz(r, wide);
        return r;
    }

    uint16_t Cpu65816::lsr(uint16_t v, bool wide)
    {
        set_flag(FLAG_C, v & 1);
        const auto r = static_cast<uint16_t>((wide ? v : v & 0xFF) >> 1);
        set_nz(r, wide);
        return r;
    }

    uint16_t Cpu65816::rol(uint16_t v, bool wide)
    {
        const auto r = static_cast<uint16_t>(v << 1 | (flag(FLAG_C) ? 1 : 0));
        set_flag(FLAG_C, v & (wide ? 0x8000 : 0x80));
        set_nz(r, wide);
        return r;
    }

    uint16_t Cpu65816::ror(uint16_t v, bool wide)
    {
        const unsigned in = flag(FLAG_C) ? (wide ? 0x8000u : 0x80u) : 0u;
        const auto r = static_cast<uint16_t>(((wide ? v : v & 0xFF) >> 1) | in);
        set_flag(FLAG_C, v & 1);
        set_nz(r, wide);
        return r;
    }

    uint16_t Cpu65816::inc(uint16_t v, bool wide)
    {
        const auto r = static_cast<uint16_t>(v + 1);
        set_nz(r, wide);
        return r;
    }

    uint16_t Cpu65816::dec(uint16_t v, bool wide)
    {
        const auto r = static_cast<uint16_t>(v - 1);
        set_nz(r, wide);
        return r;
    }

    uint16_t Cpu65816::tsb(uint16_t v, bool wide)
    {
        set_flag(FLAG_Z, (regs_.a & v & (wide ? 0xFFFFu : 0xFFu)) == 0);
        return static_cast<uint16_t>(v | regs_.a);
    }

    uint16_t Cpu65816::trb(uint16_t v, bool wide)
    {
        set_flag(FLAG_Z, (regs_.a & v & (wide ? 0xFFFFu : 0xFFu)) == 0);
        return static_cast<uint16_t>(v & ~regs_.a);
    }









    // --- decode ---------------------------------------------------------------------------------



    // --- the instructions: cpu65816_ops.inc, as plain functions (the resumable core's coroutines are the same source:
    // cpu65816_resumable.cpp) --------------------------------------------------------------------------------------

#define CORE Cpu65816
#define CO(...) __VA_ARGS__
#define AW(...) (__VA_ARGS__)
#define RET(...) return __VA_ARGS__
#define RETV return
#include "cpu65816_ops.inc"
#undef CORE
#undef CO
#undef AW
#undef RET
#undef RETV
} // namespace ooe::emu
