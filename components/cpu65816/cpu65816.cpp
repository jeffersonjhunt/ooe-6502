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

namespace ooe::emu
{
    namespace
    {
        constexpr uint8_t VDA = BusCycle::STATUS_VDA;
        constexpr uint8_t VPA = BusCycle::STATUS_VPA;
        constexpr uint8_t lo8(unsigned v) { return static_cast<uint8_t>(v & 0xFF); }
        constexpr uint8_t hi8(unsigned v) { return static_cast<uint8_t>((v >> 8) & 0xFF); }
        constexpr uint32_t bank0(unsigned a) { return static_cast<uint16_t>(a); }
    } // namespace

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

    uint16_t Cpu65816::fetch16()
    {
        const unsigned lo = fetch();
        return static_cast<uint16_t>(lo | static_cast<unsigned>(fetch()) << 8);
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

    void Cpu65816::push16(uint16_t v, bool n)
    {
        if (n)
        {
            push_n(hi8(v));
            push_n(lo8(v));
        }
        else
        {
            push(hi8(v));
            push(lo8(v));
        }
    }

    uint16_t Cpu65816::pull16(bool n)
    {
        const unsigned lo = n ? pull_n() : pull();
        const unsigned hi = n ? pull_n() : pull();
        return static_cast<uint16_t>(lo | hi << 8);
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
        const uint64_t start = cycles_;
        const Registers816 before = regs_; // what ABORTB puts back
        abort_pin_ = false;
        const uint8_t opcode = read(pc_addr(), VDA | VPA);
        ++regs_.pc;
        execute(opcode);
        if (abort_pin_)
        {
            // ABORTB was pulled in one of its cycles: the instruction has made all of them (its other writes
            // stand), and now its registers are put back, so the address pushed is its own and RTI runs it again.
            abort_pin_ = false;
            regs_ = before;
            state_ = State::Running; // an aborted WAI or STP didn't happen either
            lock_ = false;
            abort();
        }
        return static_cast<unsigned>(cycles_ - start);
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

    void Cpu65816::abort()
    {
        if (state_ == State::Stopped)
            return;
        state_ = State::Running;
        io(pc_addr());
        io(pc_addr());
        interrupt(ABORT_VECTOR, EMU_ABORT_VECTOR, hardware_p());
    }

    void Cpu65816::interrupt(uint16_t native_vector, uint16_t emu_vector, uint8_t pushed_p)
    {
        if (!regs_.e)
            push(regs_.pbr);
        push(hi8(regs_.pc));
        push(lo8(regs_.pc));
        push(pushed_p);
        set_flag(FLAG_I, true);
        set_flag(FLAG_D, false);
        regs_.pbr = 0;
        const uint16_t vector = regs_.e ? emu_vector : native_vector;
        const unsigned lo = vector_read(vector);
        const unsigned hi = vector_read(static_cast<uint16_t>(vector + 1));
        regs_.pc = static_cast<uint16_t>(lo | hi << 8);
    }

    uint8_t Cpu65816::hardware_p() const
    {
        // In emulation mode a pushed P has bit 5 set and B (bit 4) clear for IRQ, NMI and ABORT, whatever the
        // register holds there (PLP and RTI leave 1s in bits 4 and 5), so a handler tells them from a BRK.
        return regs_.e ? static_cast<uint8_t>((regs_.p | 0x20) & ~0x10) : regs_.p;
    }

    void Cpu65816::software_interrupt(uint16_t native_vector, uint16_t emu_vector)
    {
        fetch(); // the signature byte
        // In emulation mode the pushed P has B (bit 4) set, telling BRK from IRQ.
        interrupt(native_vector, emu_vector, regs_.e ? static_cast<uint8_t>(regs_.p | 0x30) : regs_.p);
    }

    // --- addressing --------------------------------------------------------------------

    uint32_t Cpu65816::dp(unsigned offset) const
    {
        if (regs_.e && (regs_.d & 0xFF) == 0)
            return static_cast<uint32_t>((regs_.d & 0xFF00) | (offset & 0xFF));
        return static_cast<uint16_t>(regs_.d + offset);
    }

    void Cpu65816::dl_penalty()
    {
        if (regs_.d & 0xFF)
            io(prev_pc());
    }

    Cpu65816::Ea Cpu65816::ea(Mode m, bool write, bool wide_index_extra)
    {
        const uint32_t dbr = static_cast<uint32_t>(regs_.dbr) << 16;
        switch (m)
        {
        case Mode::Imm:
            break;
        case Mode::Dp:
        {
            const uint8_t off = fetch();
            dl_penalty();
            return {dp(off), true};
        }
        case Mode::DpX:
        case Mode::DpY:
        {
            const uint8_t off = fetch();
            dl_penalty();
            io(prev_pc());
            return {dp(off + (m == Mode::DpX ? regs_.x : regs_.y)), true};
        }
        case Mode::Abs:
            return {dbr | fetch16(), false};
        case Mode::AbsX:
        case Mode::AbsY:
        {
            const uint32_t base = dbr | fetch16();
            const uint32_t addr = (base + (m == Mode::AbsX ? regs_.x : regs_.y)) & 0xFFFFFF;
            if (write || (wide_index_extra && !x8()) || ((base ^ addr) & 0xFFFF00) != 0)
                io((base & 0xFFFF00) | (addr & 0xFF));
            return {addr, false};
        }
        case Mode::Long:
        case Mode::LongX:
        {
            const unsigned lo = fetch16();
            const uint32_t base = static_cast<uint32_t>(fetch()) << 16 | lo;
            return {(base + (m == Mode::LongX ? regs_.x : 0u)) & 0xFFFFFF, false};
        }
        case Mode::DpIndX:
        {
            const uint8_t off = fetch();
            dl_penalty();
            io(prev_pc());
            const unsigned lo = read_data(dp(off + regs_.x));
            const unsigned hi = read_data(dp(off + regs_.x + 1u));
            return {dbr | lo | hi << 8, false};
        }
        case Mode::DpInd:
        case Mode::DpIndY:
        {
            const uint8_t off = fetch();
            dl_penalty();
            const unsigned lo = read_data(dp(off));
            const unsigned hi = read_data(dp(off + 1u));
            const uint32_t base = dbr | lo | hi << 8;
            if (m == Mode::DpInd)
                return {base, false};
            const uint32_t addr = (base + regs_.y) & 0xFFFFFF;
            if (write || !x8() || ((base ^ addr) & 0xFFFF00) != 0)
                io((base & 0xFFFF00) | (addr & 0xFF));
            return {addr, false};
        }
        case Mode::DpIndLong:
        case Mode::DpIndLongY:
        {
            const uint8_t off = fetch();
            dl_penalty();
            const unsigned lo = read_data(dp_n(off));
            const unsigned hi = read_data(dp_n(off + 1u));
            const unsigned bank = read_data(dp_n(off + 2u));
            const uint32_t base = bank << 16 | hi << 8 | lo;
            return {(base + (m == Mode::DpIndLongY ? regs_.y : 0u)) & 0xFFFFFF, false};
        }
        case Mode::Sr:
        {
            const uint8_t off = fetch();
            io(prev_pc());
            return {bank0(regs_.s + off), true};
        }
        case Mode::SrIndY:
        {
            const uint8_t off = fetch();
            io(prev_pc());
            const unsigned lo = read_data(bank0(regs_.s + off));
            const unsigned hi = read_data(bank0(regs_.s + off + 1u));
            io(bank0(regs_.s + off + 1u));
            return {(dbr + (lo | hi << 8) + regs_.y) & 0xFFFFFF, false};
        }
        }
        return {0, false};
    }

    uint16_t Cpu65816::read_m(Ea e, bool wide)
    {
        const unsigned lo = read_data(e.addr);
        if (!wide)
            return static_cast<uint16_t>(lo);
        return static_cast<uint16_t>(lo | static_cast<unsigned>(read_data(next(e))) << 8);
    }

    void Cpu65816::write_m(Ea e, uint16_t v, bool wide)
    {
        write_data(e.addr, lo8(v));
        if (wide)
            write_data(next(e), hi8(v));
    }

    uint16_t Cpu65816::operand(Mode m, bool wide)
    {
        if (m == Mode::Imm)
            return wide ? fetch16() : fetch();
        return read_m(ea(m, false), wide);
    }

    // --- operations ------------------------------------------------------------------------

    void Cpu65816::alu(unsigned group, Mode m)
    {
        const bool wide = !m8();
        if (group == 4) // STA
        {
            store(m, regs_.a, wide);
            return;
        }
        const uint16_t v = operand(m, wide);
        switch (group)
        {
        case 0: set_a(static_cast<uint16_t>(regs_.a | v), wide); set_nz(regs_.a, wide); break;
        case 1: set_a(static_cast<uint16_t>(regs_.a & v), wide); set_nz(regs_.a, wide); break;
        case 2: set_a(static_cast<uint16_t>(regs_.a ^ v), wide); set_nz(regs_.a, wide); break;
        case 3: adc(v, wide); break;
        case 5: set_a(v, wide); set_nz(v, wide); break;
        case 6: compare(regs_.a, v, wide); break;
        case 7: sbc(v, wide); break;
        default: break;
        }
    }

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

    void Cpu65816::bit(Mode m)
    {
        const bool wide = !m8();
        const uint16_t v = operand(m, wide);
        set_flag(FLAG_Z, (regs_.a & v & (wide ? 0xFFFFu : 0xFFu)) == 0);
        if (m != Mode::Imm)
        {
            set_flag(FLAG_N, v & (wide ? 0x8000 : 0x80));
            set_flag(FLAG_V, v & (wide ? 0x4000 : 0x40));
        }
    }

    void Cpu65816::load_index(bool is_x, Mode m)
    {
        const bool wide = !x8();
        const uint16_t v = operand(m, wide);
        if (is_x)
            regs_.x = v;
        else
            regs_.y = v;
        set_nz(v, wide);
    }

    void Cpu65816::store(Mode m, uint16_t v, bool wide)
    {
        write_m(ea(m, true), v, wide);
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

    void Cpu65816::rmw(Mode m, Rmw op)
    {
        const bool wide = !m8();
        const Ea e = ea(m, true);
        lock_ = true;
        uint16_t v = read_data(e.addr);
        if (wide)
            v = static_cast<uint16_t>(v | read_data(next(e)) << 8);
        // The modify cycle: emulation mode drives the old value back as a write with neither VDA nor VPA (no chip
        // is selected, so nothing is written); native mode idles at the operand's last byte.
        if (regs_.e)
            write(e.addr, lo8(v), 0);
        else
            io(wide ? next(e) : e.addr);
        const uint16_t r = (this->*op)(v, wide);
        if (wide)
            write_data(next(e), hi8(r));
        write_data(e.addr, lo8(r));
        lock_ = false;
    }

    void Cpu65816::rmw_acc(Rmw op)
    {
        implied();
        const bool wide = !m8();
        set_a((this->*op)(regs_.a, wide), wide);
    }

    void Cpu65816::branch(bool taken)
    {
        const auto offset = static_cast<int8_t>(fetch());
        if (!taken)
            return;
        const auto target = static_cast<uint16_t>(regs_.pc + offset);
        io(prev_pc());
        if (regs_.e && ((regs_.pc ^ target) & 0xFF00) != 0)
            io(prev_pc());
        regs_.pc = target;
    }

    void Cpu65816::block_move(int step)
    {
        const uint8_t dst = fetch();
        const uint8_t src = fetch();
        regs_.dbr = dst;
        const uint8_t v = read_data(static_cast<uint32_t>(src) << 16 | regs_.x);
        write_data(static_cast<uint32_t>(dst) << 16 | regs_.y, v);
        io(static_cast<uint32_t>(dst) << 16 | regs_.y);
        io(static_cast<uint32_t>(dst) << 16 | regs_.y);
        set_x(static_cast<uint16_t>(regs_.x + step));
        set_y(static_cast<uint16_t>(regs_.y + step));
        --regs_.a;
        if (regs_.a != 0xFFFF)
            regs_.pc = static_cast<uint16_t>(regs_.pc - 3);
    }

    // --- decode ---------------------------------------------------------------------------------

    void Cpu65816::execute(uint8_t op)
    {
        // The ALU group: ORA AND EOR ADC STA LDA CMP SBC by bits 5-7, the mode by bits 0-4.
        static constexpr Mode ALU_MODES[32] = {
            Mode::Imm,    Mode::DpIndX, Mode::Imm,    Mode::Sr,     Mode::Imm,  Mode::Dp,   Mode::Imm,
            Mode::DpIndLong, Mode::Imm, Mode::Imm,    Mode::Imm,    Mode::Imm,  Mode::Imm,  Mode::Abs,
            Mode::Imm,    Mode::Long,   Mode::Imm,    Mode::DpIndY, Mode::DpInd, Mode::SrIndY, Mode::Imm,
            Mode::DpX,    Mode::Imm,    Mode::DpIndLongY, Mode::Imm, Mode::AbsY, Mode::Imm, Mode::Imm,
            Mode::Imm,    Mode::AbsX,   Mode::Imm,    Mode::LongX,
        };
        const unsigned low = op & 0x1F;
        if ((((low & 1) != 0 && (low & 0x0F) != 0x0B) || low == 0x12) && op != 0x89)
        {
            alu(op >> 5, ALU_MODES[low]);
            return;
        }

        Registers816 &r = regs_;
        const bool w = !m8(), wx = !x8();
        switch (op)
        {
        // index loads and stores
        case 0xA0: load_index(false, Mode::Imm); break;
        case 0xA4: load_index(false, Mode::Dp); break;
        case 0xB4: load_index(false, Mode::DpX); break;
        case 0xAC: load_index(false, Mode::Abs); break;
        case 0xBC: load_index(false, Mode::AbsX); break;
        case 0xA2: load_index(true, Mode::Imm); break;
        case 0xA6: load_index(true, Mode::Dp); break;
        case 0xB6: load_index(true, Mode::DpY); break;
        case 0xAE: load_index(true, Mode::Abs); break;
        case 0xBE: load_index(true, Mode::AbsY); break;
        case 0x84: store(Mode::Dp, r.y, wx); break;
        case 0x94: store(Mode::DpX, r.y, wx); break;
        case 0x8C: store(Mode::Abs, r.y, wx); break;
        case 0x86: store(Mode::Dp, r.x, wx); break;
        case 0x96: store(Mode::DpY, r.x, wx); break;
        case 0x8E: store(Mode::Abs, r.x, wx); break;
        case 0x64: store(Mode::Dp, 0, w); break;
        case 0x74: store(Mode::DpX, 0, w); break;
        case 0x9C: store(Mode::Abs, 0, w); break;
        case 0x9E: store(Mode::AbsX, 0, w); break;

        // compares of the index registers, BIT
        case 0xE0: compare(r.x, operand(Mode::Imm, wx), wx); break;
        case 0xE4: compare(r.x, operand(Mode::Dp, wx), wx); break;
        case 0xEC: compare(r.x, operand(Mode::Abs, wx), wx); break;
        case 0xC0: compare(r.y, operand(Mode::Imm, wx), wx); break;
        case 0xC4: compare(r.y, operand(Mode::Dp, wx), wx); break;
        case 0xCC: compare(r.y, operand(Mode::Abs, wx), wx); break;
        case 0x89: bit(Mode::Imm); break;
        case 0x24: bit(Mode::Dp); break;
        case 0x34: bit(Mode::DpX); break;
        case 0x2C: bit(Mode::Abs); break;
        case 0x3C: bit(Mode::AbsX); break;

        // read-modify-write
        case 0x0A: rmw_acc(&Cpu65816::asl); break;
        case 0x06: rmw(Mode::Dp, &Cpu65816::asl); break;
        case 0x16: rmw(Mode::DpX, &Cpu65816::asl); break;
        case 0x0E: rmw(Mode::Abs, &Cpu65816::asl); break;
        case 0x1E: rmw(Mode::AbsX, &Cpu65816::asl); break;
        case 0x4A: rmw_acc(&Cpu65816::lsr); break;
        case 0x46: rmw(Mode::Dp, &Cpu65816::lsr); break;
        case 0x56: rmw(Mode::DpX, &Cpu65816::lsr); break;
        case 0x4E: rmw(Mode::Abs, &Cpu65816::lsr); break;
        case 0x5E: rmw(Mode::AbsX, &Cpu65816::lsr); break;
        case 0x2A: rmw_acc(&Cpu65816::rol); break;
        case 0x26: rmw(Mode::Dp, &Cpu65816::rol); break;
        case 0x36: rmw(Mode::DpX, &Cpu65816::rol); break;
        case 0x2E: rmw(Mode::Abs, &Cpu65816::rol); break;
        case 0x3E: rmw(Mode::AbsX, &Cpu65816::rol); break;
        case 0x6A: rmw_acc(&Cpu65816::ror); break;
        case 0x66: rmw(Mode::Dp, &Cpu65816::ror); break;
        case 0x76: rmw(Mode::DpX, &Cpu65816::ror); break;
        case 0x6E: rmw(Mode::Abs, &Cpu65816::ror); break;
        case 0x7E: rmw(Mode::AbsX, &Cpu65816::ror); break;
        case 0x1A: rmw_acc(&Cpu65816::inc); break;
        case 0xE6: rmw(Mode::Dp, &Cpu65816::inc); break;
        case 0xF6: rmw(Mode::DpX, &Cpu65816::inc); break;
        case 0xEE: rmw(Mode::Abs, &Cpu65816::inc); break;
        case 0xFE: rmw(Mode::AbsX, &Cpu65816::inc); break;
        case 0x3A: rmw_acc(&Cpu65816::dec); break;
        case 0xC6: rmw(Mode::Dp, &Cpu65816::dec); break;
        case 0xD6: rmw(Mode::DpX, &Cpu65816::dec); break;
        case 0xCE: rmw(Mode::Abs, &Cpu65816::dec); break;
        case 0xDE: rmw(Mode::AbsX, &Cpu65816::dec); break;
        case 0x04: rmw(Mode::Dp, &Cpu65816::tsb); break;
        case 0x0C: rmw(Mode::Abs, &Cpu65816::tsb); break;
        case 0x14: rmw(Mode::Dp, &Cpu65816::trb); break;
        case 0x1C: rmw(Mode::Abs, &Cpu65816::trb); break;

        // registers
        case 0xE8: implied(); set_x(static_cast<uint16_t>(r.x + 1)); set_nz(r.x, wx); break;
        case 0xC8: implied(); set_y(static_cast<uint16_t>(r.y + 1)); set_nz(r.y, wx); break;
        case 0xCA: implied(); set_x(static_cast<uint16_t>(r.x - 1)); set_nz(r.x, wx); break;
        case 0x88: implied(); set_y(static_cast<uint16_t>(r.y - 1)); set_nz(r.y, wx); break;
        case 0xAA: implied(); set_x(r.a); set_nz(r.x, wx); break;                 // TAX
        case 0xA8: implied(); set_y(r.a); set_nz(r.y, wx); break;                 // TAY
        case 0x8A: implied(); set_a(r.x, w); set_nz(r.a, w); break;               // TXA
        case 0x98: implied(); set_a(r.y, w); set_nz(r.a, w); break;               // TYA
        case 0x9B: implied(); set_y(r.x); set_nz(r.y, wx); break;                 // TXY
        case 0xBB: implied(); set_x(r.y); set_nz(r.x, wx); break;                 // TYX
        case 0xBA: implied(); set_x(r.s); set_nz(r.x, wx); break;                 // TSX
        case 0x9A: // TXS
            implied();
            r.s = r.e ? static_cast<uint16_t>(0x0100 | lo8(r.x)) : r.x;
            break;
        case 0x1B: // TCS
            implied();
            r.s = r.e ? static_cast<uint16_t>(0x0100 | lo8(r.a)) : r.a;
            break;
        case 0x3B: implied(); r.a = r.s; set_nz(r.a, true); break;               // TSC
        case 0x5B: implied(); r.d = r.a; set_nz(r.d, true); break;               // TCD
        case 0x7B: implied(); r.a = r.d; set_nz(r.a, true); break;               // TDC
        case 0xEB: // XBA
            implied();
            io(pc_addr());
            r.a = static_cast<uint16_t>(r.a << 8 | r.a >> 8);
            set_nz(r.a & 0xFF, false);
            break;
        case 0xFB: // XCE
        {
            implied();
            const bool c = flag(FLAG_C), was = r.e;
            set_flag(FLAG_C, was);
            r.e = c;
            if (r.e)
            {
                r.p = static_cast<uint8_t>(r.p | FLAG_M | FLAG_X);
                r.s = static_cast<uint16_t>(0x0100 | lo8(r.s));
                r.x &= 0xFF;
                r.y &= 0xFF;
            }
            else if (was) // out of emulation mode: M and X come out 1
            {
                r.p = static_cast<uint8_t>(r.p | FLAG_M | FLAG_X);
            }
            break;
        }
        case 0x18: implied(); set_flag(FLAG_C, false); break;
        case 0x38: implied(); set_flag(FLAG_C, true); break;
        case 0x58: implied(); set_flag(FLAG_I, false); break;
        case 0x78: implied(); set_flag(FLAG_I, true); break;
        case 0xB8: implied(); set_flag(FLAG_V, false); break;
        case 0xD8: implied(); set_flag(FLAG_D, false); break;
        case 0xF8: implied(); set_flag(FLAG_D, true); break;
        case 0xEA: implied(); break;
        case 0x42: io(pc_addr()); ++r.pc; break; // WDM: a reserved two-byte NOP; its second byte isn't fetched
        case 0xC2: // REP
        {
            const uint8_t v = fetch();
            io(prev_pc());
            set_p(static_cast<uint8_t>(r.p & ~v));
            break;
        }
        case 0xE2: // SEP
        {
            const uint8_t v = fetch();
            io(prev_pc());
            set_p(static_cast<uint8_t>(r.p | v));
            break;
        }

        // branches
        case 0x10: branch(!flag(FLAG_N)); break;
        case 0x30: branch(flag(FLAG_N)); break;
        case 0x50: branch(!flag(FLAG_V)); break;
        case 0x70: branch(flag(FLAG_V)); break;
        case 0x90: branch(!flag(FLAG_C)); break;
        case 0xB0: branch(flag(FLAG_C)); break;
        case 0xD0: branch(!flag(FLAG_Z)); break;
        case 0xF0: branch(flag(FLAG_Z)); break;
        case 0x80: branch(true); break;
        case 0x82: // BRL
        {
            const uint16_t offset = fetch16();
            io(prev_pc());
            r.pc = static_cast<uint16_t>(r.pc + offset);
            break;
        }

        // the stack
        case 0x48: implied(); if (w) push(hi8(r.a)); push(lo8(r.a)); break;   // PHA
        case 0xDA: implied(); if (wx) push(hi8(r.x)); push(lo8(r.x)); break;  // PHX
        case 0x5A: implied(); if (wx) push(hi8(r.y)); push(lo8(r.y)); break;  // PHY
        case 0x08: implied(); push(r.e ? static_cast<uint8_t>(r.p | 0x30) : r.p); break; // PHP
        case 0x8B: implied(); push(r.dbr); break;                               // PHB
        case 0x4B: implied(); push(r.pbr); break;                               // PHK
        case 0x0B: implied(); push16(r.d, true); new_stack_done(); break;      // PHD
        case 0x68: // PLA
        {
            implied();
            io(pc_addr());
            const uint16_t v = w ? pull16(false) : pull();
            set_a(v, w);
            set_nz(v, w);
            break;
        }
        case 0xFA: // PLX
        case 0x7A: // PLY
        {
            implied();
            io(pc_addr());
            const uint16_t v = wx ? pull16(false) : pull();
            if (op == 0xFA)
                r.x = v;
            else
                r.y = v;
            set_nz(v, wx);
            break;
        }
        case 0x28: implied(); io(pc_addr()); set_p(pull()); break;             // PLP
        case 0xAB: implied(); io(pc_addr()); r.dbr = pull_n(); new_stack_done(); set_nz(r.dbr, false); break; // PLB
        case 0x2B: // PLD
            implied();
            io(pc_addr());
            r.d = pull16(true);
            new_stack_done();
            set_nz(r.d, true);
            break;
        case 0xF4: push16(fetch16(), true); new_stack_done(); break; // PEA
        case 0xD4: // PEI
        {
            const uint8_t off = fetch();
            dl_penalty();
            const unsigned lo = read_data(dp_n(off));
            const unsigned hi = read_data(dp_n(off + 1u));
            push16(static_cast<uint16_t>(lo | hi << 8), true);
            new_stack_done();
            break;
        }
        case 0x62: // PER
        {
            const uint16_t offset = fetch16();
            io(prev_pc());
            push16(static_cast<uint16_t>(r.pc + offset), true);
            new_stack_done();
            break;
        }

        // jumps and calls
        case 0x4C: r.pc = fetch16(); break;
        case 0x5C: // JML long
        {
            const uint16_t pc = fetch16();
            r.pbr = fetch();
            r.pc = pc;
            break;
        }
        case 0x6C: // JMP (abs)
        {
            const uint16_t ptr = fetch16();
            const unsigned lo = read_data(ptr);
            const unsigned hi = read_data(bank0(ptr + 1u));
            r.pc = static_cast<uint16_t>(lo | hi << 8);
            break;
        }
        case 0x7C: // JMP (abs,X)
        {
            const uint16_t base = fetch16();
            io(prev_pc());
            const auto ptr = static_cast<uint16_t>(base + r.x);
            const uint32_t pb = static_cast<uint32_t>(r.pbr) << 16;
            const unsigned lo = read_data(pb | ptr);
            const unsigned hi = read_data(pb | static_cast<uint16_t>(ptr + 1));
            r.pc = static_cast<uint16_t>(lo | hi << 8);
            break;
        }
        case 0xDC: // JML [abs]
        {
            const uint16_t ptr = fetch16();
            const unsigned lo = read_data(ptr);
            const unsigned hi = read_data(bank0(ptr + 1u));
            r.pbr = read_data(bank0(ptr + 2u));
            r.pc = static_cast<uint16_t>(lo | hi << 8);
            break;
        }
        case 0x20: // JSR abs
        {
            const uint16_t target = fetch16();
            io(prev_pc());
            const auto ret = static_cast<uint16_t>(r.pc - 1);
            push(hi8(ret));
            push(lo8(ret));
            r.pc = target;
            break;
        }
        case 0xFC: // JSR (abs,X)
        {
            const unsigned lo = fetch();
            const auto ret = static_cast<uint16_t>(r.pc); // the operand's last byte
            push_n(hi8(ret));
            push_n(lo8(ret));
            const unsigned hi = fetch();
            io(prev_pc());
            const auto ptr = static_cast<uint16_t>((lo | hi << 8) + r.x);
            const uint32_t pb = static_cast<uint32_t>(r.pbr) << 16;
            const unsigned tlo = read_data(pb | ptr);
            const unsigned thi = read_data(pb | static_cast<uint16_t>(ptr + 1));
            r.pc = static_cast<uint16_t>(tlo | thi << 8);
            new_stack_done();
            break;
        }
        case 0x22: // JSL
        {
            const uint16_t target = fetch16();
            push_n(r.pbr);
            io(bank0(r.s + 1u));
            const uint8_t bank = fetch();
            const auto ret = static_cast<uint16_t>(r.pc - 1);
            push_n(hi8(ret));
            push_n(lo8(ret));
            r.pbr = bank;
            r.pc = target;
            new_stack_done();
            break;
        }
        case 0x60: // RTS
        {
            implied();
            io(pc_addr());
            r.pc = pull16(false);
            io(r.s);
            ++r.pc;
            break;
        }
        case 0x6B: // RTL
        {
            implied();
            io(pc_addr());
            r.pc = static_cast<uint16_t>(pull16(true) + 1);
            r.pbr = pull_n();
            new_stack_done();
            break;
        }
        case 0x40: // RTI
        {
            implied();
            io(pc_addr());
            const uint8_t p = pull(); // the pins show the old widths to the end
            r.pc = pull16(false);
            if (!r.e)
                r.pbr = pull();
            set_p(p);
            break;
        }
        case 0x00: software_interrupt(BRK_VECTOR, EMU_IRQ_VECTOR); break;
        case 0x02: software_interrupt(COP_VECTOR, EMU_COP_VECTOR); break;

        // block moves
        case 0x54: block_move(1); break;  // MVN
        case 0x44: block_move(-1); break; // MVP

        case 0xCB: // WAI
            implied();
            io(pc_addr());
            state_ = State::Waiting;
            break;
        case 0xDB: // STP
            implied();
            io(pc_addr());
            state_ = State::Stopped;
            break;

        default:
            break;
        }
    }
} // namespace ooe::emu
