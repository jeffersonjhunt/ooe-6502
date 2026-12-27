// cpu65816_ops.inc: the W65C816S's instructions, written once and compiled twice (ooe-6502 issue 123, E7's B).
// Copyright (c) 2026 Jefferson J. Hunt (MIT)
//
// cpu65816.cpp includes it as plain functions of Cpu65816: the core every machine runs, one CPU or the pair's straight
// path. cpu65816_resumable.cpp includes it as C++20 coroutines of Resumable816, the pair's core that pauses before a
// cycle when the other CPU's comes first, and continues from there. Each file defines, before including it:
//
//   CORE       the class: Cpu65816, Resumable816
//   CO(T)      a function's result: T, or Co<T> (a coroutine)
//   AW(e)      a call that makes cycles: e, or co_await e
//   RET(v)     return v, or co_return v
//   RETV       return, or co_return
//
// The rule here: every call to a function that makes a cycle (the cycles, the stack, the addressing modes, the
// operations below) is AW(...), and every function here that makes one returns CO(...) and ends by RET or RETV. The
// helpers that make none (flags, ALU arithmetic, dp()) are Cpu65816's, in cpu65816.cpp, shared by both.
//
// No AW(...) inside ?:, && or ||: write an if. GCC 14 runs both arms' awaits of a ?: (the resumable core then fetched
// an 8-bit immediate's operand three times), and a short-circuit that skips a cycle must skip it on both builds.

    CO(unsigned) CORE::instruction()
    {
        const uint64_t start = cycles_;
        const Registers816 before = regs_; // what ABORTB puts back
        abort_pin_ = false;
        const uint8_t opcode = AW(read(pc_addr(), VDA | VPA));
        ++regs_.pc;
        AW(execute(opcode));
        if (abort_pin_)
        {
            // ABORTB was pulled in one of its cycles: the instruction has made all of them (its other writes
            // stand), and now its registers are put back, so the address pushed is its own and RTI runs it again.
            abort_pin_ = false;
            regs_ = before;
            state_ = State::Running; // an aborted WAI or STP didn't happen either
            lock_ = false;
            AW(abort());
        }
        RET(static_cast<unsigned>(cycles_ - start));
    }

    CO(uint16_t) CORE::fetch16()
    {
        const unsigned lo = AW(fetch());
        RET(static_cast<uint16_t>(lo | static_cast<unsigned>(AW(fetch())) << 8));
    }

    CO(void) CORE::push16(uint16_t v, bool n)
    {
        if (n)
        {
            AW(push_n(hi8(v)));
            AW(push_n(lo8(v)));
        }
        else
        {
            AW(push(hi8(v)));
            AW(push(lo8(v)));
        }
    }

    CO(uint16_t) CORE::pull16(bool n)
    {
        unsigned lo = 0, hi = 0;
        if (n)
        {
            lo = AW(pull_n());
            hi = AW(pull_n());
        }
        else
        {
            lo = AW(pull());
            hi = AW(pull());
        }
        RET(static_cast<uint16_t>(lo | hi << 8));
    }

    CO(void) CORE::abort()
    {
        if (state_ == State::Stopped)
            RETV;
        state_ = State::Running;
        AW(io(pc_addr()));
        AW(io(pc_addr()));
        AW(interrupt(ABORT_VECTOR, EMU_ABORT_VECTOR, hardware_p()));
    }

    CO(void) CORE::interrupt(uint16_t native_vector, uint16_t emu_vector, uint8_t pushed_p)
    {
        if (!regs_.e)
            AW(push(regs_.pbr));
        AW(push(hi8(regs_.pc)));
        AW(push(lo8(regs_.pc)));
        AW(push(pushed_p));
        set_flag(FLAG_I, true);
        set_flag(FLAG_D, false);
        regs_.pbr = 0;
        const uint16_t vector = regs_.e ? emu_vector : native_vector;
        const unsigned lo = AW(vector_read(vector));
        const unsigned hi = AW(vector_read(static_cast<uint16_t>(vector + 1)));
        regs_.pc = static_cast<uint16_t>(lo | hi << 8);
    }

    CO(void) CORE::software_interrupt(uint16_t native_vector, uint16_t emu_vector)
    {
        AW(fetch()); // the signature byte
        // In emulation mode the pushed P has B (bit 4) set, telling BRK from IRQ.
        AW(interrupt(native_vector, emu_vector, regs_.e ? static_cast<uint8_t>(regs_.p | 0x30) : regs_.p));
    }

    CO(void) CORE::dl_penalty()
    {
        if (regs_.d & 0xFF)
            AW(io(prev_pc()));
    }

    CO(Cpu65816::Ea) CORE::ea(Mode m, bool write, bool wide_index_extra)
    {
        const uint32_t dbr = static_cast<uint32_t>(regs_.dbr) << 16;
        switch (m)
        {
        case Mode::Imm:
            break;
        case Mode::Dp:
        {
            const uint8_t off = AW(fetch());
            AW(dl_penalty());
            RET({dp(off), true});
        }
        case Mode::DpX:
        case Mode::DpY:
        {
            const uint8_t off = AW(fetch());
            AW(dl_penalty());
            AW(io(prev_pc()));
            RET({dp(off + (m == Mode::DpX ? regs_.x : regs_.y)), true});
        }
        case Mode::Abs:
            RET({dbr | AW(fetch16()), false});
        case Mode::AbsX:
        case Mode::AbsY:
        {
            const uint32_t base = dbr | AW(fetch16());
            const uint32_t addr = (base + (m == Mode::AbsX ? regs_.x : regs_.y)) & 0xFFFFFF;
            if (write || (wide_index_extra && !x8()) || ((base ^ addr) & 0xFFFF00) != 0)
                AW(io((base & 0xFFFF00) | (addr & 0xFF)));
            RET({addr, false});
        }
        case Mode::Long:
        case Mode::LongX:
        {
            const unsigned lo = AW(fetch16());
            const uint32_t base = static_cast<uint32_t>(AW(fetch())) << 16 | lo;
            RET({(base + (m == Mode::LongX ? regs_.x : 0u)) & 0xFFFFFF, false});
        }
        case Mode::DpIndX:
        {
            const uint8_t off = AW(fetch());
            AW(dl_penalty());
            AW(io(prev_pc()));
            const unsigned lo = AW(read_data(dp(off + regs_.x)));
            const unsigned hi = AW(read_data(dp(off + regs_.x + 1u)));
            RET({dbr | lo | hi << 8, false});
        }
        case Mode::DpInd:
        case Mode::DpIndY:
        {
            const uint8_t off = AW(fetch());
            AW(dl_penalty());
            const unsigned lo = AW(read_data(dp(off)));
            const unsigned hi = AW(read_data(dp(off + 1u)));
            const uint32_t base = dbr | lo | hi << 8;
            if (m == Mode::DpInd)
                RET({base, false});
            const uint32_t addr = (base + regs_.y) & 0xFFFFFF;
            if (write || !x8() || ((base ^ addr) & 0xFFFF00) != 0)
                AW(io((base & 0xFFFF00) | (addr & 0xFF)));
            RET({addr, false});
        }
        case Mode::DpIndLong:
        case Mode::DpIndLongY:
        {
            const uint8_t off = AW(fetch());
            AW(dl_penalty());
            const unsigned lo = AW(read_data(dp_n(off)));
            const unsigned hi = AW(read_data(dp_n(off + 1u)));
            const unsigned bank = AW(read_data(dp_n(off + 2u)));
            const uint32_t base = bank << 16 | hi << 8 | lo;
            RET({(base + (m == Mode::DpIndLongY ? regs_.y : 0u)) & 0xFFFFFF, false});
        }
        case Mode::Sr:
        {
            const uint8_t off = AW(fetch());
            AW(io(prev_pc()));
            RET({bank0(regs_.s + off), true});
        }
        case Mode::SrIndY:
        {
            const uint8_t off = AW(fetch());
            AW(io(prev_pc()));
            const unsigned lo = AW(read_data(bank0(regs_.s + off)));
            const unsigned hi = AW(read_data(bank0(regs_.s + off + 1u)));
            AW(io(bank0(regs_.s + off + 1u)));
            RET({(dbr + (lo | hi << 8) + regs_.y) & 0xFFFFFF, false});
        }
        }
        RET({0, false});
    }

    CO(uint16_t) CORE::read_m(Ea e, bool wide)
    {
        const unsigned lo = AW(read_data(e.addr));
        if (!wide)
            RET(static_cast<uint16_t>(lo));
        RET(static_cast<uint16_t>(lo | static_cast<unsigned>(AW(read_data(next(e)))) << 8));
    }

    CO(void) CORE::write_m(Ea e, uint16_t v, bool wide)
    {
        AW(write_data(e.addr, lo8(v)));
        if (wide)
            AW(write_data(next(e), hi8(v)));
    }

    CO(uint16_t) CORE::operand(Mode m, bool wide)
    {
        if (m == Mode::Imm)
        {
            if (wide)
                RET(AW(fetch16()));
            RET(AW(fetch()));
        }
        RET(AW(read_m(AW(ea(m, false)), wide)));
    }

    CO(void) CORE::alu(unsigned group, Mode m)
    {
        const bool wide = !m8();
        if (group == 4) // STA
        {
            AW(store(m, regs_.a, wide));
            RETV;
        }
        const uint16_t v = AW(operand(m, wide));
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

    CO(void) CORE::bit(Mode m)
    {
        const bool wide = !m8();
        const uint16_t v = AW(operand(m, wide));
        set_flag(FLAG_Z, (regs_.a & v & (wide ? 0xFFFFu : 0xFFu)) == 0);
        if (m != Mode::Imm)
        {
            set_flag(FLAG_N, v & (wide ? 0x8000 : 0x80));
            set_flag(FLAG_V, v & (wide ? 0x4000 : 0x40));
        }
    }

    CO(void) CORE::load_index(bool is_x, Mode m)
    {
        const bool wide = !x8();
        const uint16_t v = AW(operand(m, wide));
        if (is_x)
            regs_.x = v;
        else
            regs_.y = v;
        set_nz(v, wide);
    }

    CO(void) CORE::store(Mode m, uint16_t v, bool wide)
    {
        AW(write_m(AW(ea(m, true)), v, wide));
    }

    CO(void) CORE::rmw(Mode m, Rmw op)
    {
        const bool wide = !m8();
        const Ea e = AW(ea(m, true));
        lock_ = true;
        uint16_t v = AW(read_data(e.addr));
        if (wide)
            v = static_cast<uint16_t>(v | AW(read_data(next(e))) << 8);
        // The modify cycle: emulation mode drives the old value back as a write with neither VDA nor VPA (no chip
        // is selected, so nothing is written); native mode idles at the operand's last byte.
        if (regs_.e)
            AW(write(e.addr, lo8(v), 0));
        else
            AW(io(wide ? next(e) : e.addr));
        const uint16_t r = (this->*op)(v, wide);
        if (wide)
            AW(write_data(next(e), hi8(r)));
        AW(write_data(e.addr, lo8(r)));
        lock_ = false;
    }

    CO(void) CORE::rmw_acc(Rmw op)
    {
        AW(implied());
        const bool wide = !m8();
        set_a((this->*op)(regs_.a, wide), wide);
    }

    CO(void) CORE::branch(bool taken)
    {
        const auto offset = static_cast<int8_t>(AW(fetch()));
        if (!taken)
            RETV;
        const auto target = static_cast<uint16_t>(regs_.pc + offset);
        AW(io(prev_pc()));
        if (regs_.e && ((regs_.pc ^ target) & 0xFF00) != 0)
            AW(io(prev_pc()));
        regs_.pc = target;
    }

    CO(void) CORE::block_move(int step)
    {
        const uint8_t dst = AW(fetch());
        const uint8_t src = AW(fetch());
        regs_.dbr = dst;
        const uint8_t v = AW(read_data(static_cast<uint32_t>(src) << 16 | regs_.x));
        AW(write_data(static_cast<uint32_t>(dst) << 16 | regs_.y, v));
        AW(io(static_cast<uint32_t>(dst) << 16 | regs_.y));
        AW(io(static_cast<uint32_t>(dst) << 16 | regs_.y));
        set_x(static_cast<uint16_t>(regs_.x + step));
        set_y(static_cast<uint16_t>(regs_.y + step));
        --regs_.a;
        if (regs_.a != 0xFFFF)
            regs_.pc = static_cast<uint16_t>(regs_.pc - 3);
    }

    CO(void) CORE::execute(uint8_t op)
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
            AW(alu(op >> 5, ALU_MODES[low]));
            RETV;
        }

        Registers816 &r = regs_;
        const bool w = !m8(), wx = !x8();
        switch (op)
        {
        // index loads and stores
        case 0xA0: AW(load_index(false, Mode::Imm)); break;
        case 0xA4: AW(load_index(false, Mode::Dp)); break;
        case 0xB4: AW(load_index(false, Mode::DpX)); break;
        case 0xAC: AW(load_index(false, Mode::Abs)); break;
        case 0xBC: AW(load_index(false, Mode::AbsX)); break;
        case 0xA2: AW(load_index(true, Mode::Imm)); break;
        case 0xA6: AW(load_index(true, Mode::Dp)); break;
        case 0xB6: AW(load_index(true, Mode::DpY)); break;
        case 0xAE: AW(load_index(true, Mode::Abs)); break;
        case 0xBE: AW(load_index(true, Mode::AbsY)); break;
        case 0x84: AW(store(Mode::Dp, r.y, wx)); break;
        case 0x94: AW(store(Mode::DpX, r.y, wx)); break;
        case 0x8C: AW(store(Mode::Abs, r.y, wx)); break;
        case 0x86: AW(store(Mode::Dp, r.x, wx)); break;
        case 0x96: AW(store(Mode::DpY, r.x, wx)); break;
        case 0x8E: AW(store(Mode::Abs, r.x, wx)); break;
        case 0x64: AW(store(Mode::Dp, 0, w)); break;
        case 0x74: AW(store(Mode::DpX, 0, w)); break;
        case 0x9C: AW(store(Mode::Abs, 0, w)); break;
        case 0x9E: AW(store(Mode::AbsX, 0, w)); break;

        // compares of the index registers, BIT
        case 0xE0: compare(r.x, AW(operand(Mode::Imm, wx)), wx); break;
        case 0xE4: compare(r.x, AW(operand(Mode::Dp, wx)), wx); break;
        case 0xEC: compare(r.x, AW(operand(Mode::Abs, wx)), wx); break;
        case 0xC0: compare(r.y, AW(operand(Mode::Imm, wx)), wx); break;
        case 0xC4: compare(r.y, AW(operand(Mode::Dp, wx)), wx); break;
        case 0xCC: compare(r.y, AW(operand(Mode::Abs, wx)), wx); break;
        case 0x89: AW(bit(Mode::Imm)); break;
        case 0x24: AW(bit(Mode::Dp)); break;
        case 0x34: AW(bit(Mode::DpX)); break;
        case 0x2C: AW(bit(Mode::Abs)); break;
        case 0x3C: AW(bit(Mode::AbsX)); break;

        // read-modify-write
        case 0x0A: AW(rmw_acc(&Cpu65816::asl)); break;
        case 0x06: AW(rmw(Mode::Dp, &Cpu65816::asl)); break;
        case 0x16: AW(rmw(Mode::DpX, &Cpu65816::asl)); break;
        case 0x0E: AW(rmw(Mode::Abs, &Cpu65816::asl)); break;
        case 0x1E: AW(rmw(Mode::AbsX, &Cpu65816::asl)); break;
        case 0x4A: AW(rmw_acc(&Cpu65816::lsr)); break;
        case 0x46: AW(rmw(Mode::Dp, &Cpu65816::lsr)); break;
        case 0x56: AW(rmw(Mode::DpX, &Cpu65816::lsr)); break;
        case 0x4E: AW(rmw(Mode::Abs, &Cpu65816::lsr)); break;
        case 0x5E: AW(rmw(Mode::AbsX, &Cpu65816::lsr)); break;
        case 0x2A: AW(rmw_acc(&Cpu65816::rol)); break;
        case 0x26: AW(rmw(Mode::Dp, &Cpu65816::rol)); break;
        case 0x36: AW(rmw(Mode::DpX, &Cpu65816::rol)); break;
        case 0x2E: AW(rmw(Mode::Abs, &Cpu65816::rol)); break;
        case 0x3E: AW(rmw(Mode::AbsX, &Cpu65816::rol)); break;
        case 0x6A: AW(rmw_acc(&Cpu65816::ror)); break;
        case 0x66: AW(rmw(Mode::Dp, &Cpu65816::ror)); break;
        case 0x76: AW(rmw(Mode::DpX, &Cpu65816::ror)); break;
        case 0x6E: AW(rmw(Mode::Abs, &Cpu65816::ror)); break;
        case 0x7E: AW(rmw(Mode::AbsX, &Cpu65816::ror)); break;
        case 0x1A: AW(rmw_acc(&Cpu65816::inc)); break;
        case 0xE6: AW(rmw(Mode::Dp, &Cpu65816::inc)); break;
        case 0xF6: AW(rmw(Mode::DpX, &Cpu65816::inc)); break;
        case 0xEE: AW(rmw(Mode::Abs, &Cpu65816::inc)); break;
        case 0xFE: AW(rmw(Mode::AbsX, &Cpu65816::inc)); break;
        case 0x3A: AW(rmw_acc(&Cpu65816::dec)); break;
        case 0xC6: AW(rmw(Mode::Dp, &Cpu65816::dec)); break;
        case 0xD6: AW(rmw(Mode::DpX, &Cpu65816::dec)); break;
        case 0xCE: AW(rmw(Mode::Abs, &Cpu65816::dec)); break;
        case 0xDE: AW(rmw(Mode::AbsX, &Cpu65816::dec)); break;
        case 0x04: AW(rmw(Mode::Dp, &Cpu65816::tsb)); break;
        case 0x0C: AW(rmw(Mode::Abs, &Cpu65816::tsb)); break;
        case 0x14: AW(rmw(Mode::Dp, &Cpu65816::trb)); break;
        case 0x1C: AW(rmw(Mode::Abs, &Cpu65816::trb)); break;

        // registers
        case 0xE8: AW(implied()); set_x(static_cast<uint16_t>(r.x + 1)); set_nz(r.x, wx); break;
        case 0xC8: AW(implied()); set_y(static_cast<uint16_t>(r.y + 1)); set_nz(r.y, wx); break;
        case 0xCA: AW(implied()); set_x(static_cast<uint16_t>(r.x - 1)); set_nz(r.x, wx); break;
        case 0x88: AW(implied()); set_y(static_cast<uint16_t>(r.y - 1)); set_nz(r.y, wx); break;
        case 0xAA: AW(implied()); set_x(r.a); set_nz(r.x, wx); break;                 // TAX
        case 0xA8: AW(implied()); set_y(r.a); set_nz(r.y, wx); break;                 // TAY
        case 0x8A: AW(implied()); set_a(r.x, w); set_nz(r.a, w); break;               // TXA
        case 0x98: AW(implied()); set_a(r.y, w); set_nz(r.a, w); break;               // TYA
        case 0x9B: AW(implied()); set_y(r.x); set_nz(r.y, wx); break;                 // TXY
        case 0xBB: AW(implied()); set_x(r.y); set_nz(r.x, wx); break;                 // TYX
        case 0xBA: AW(implied()); set_x(r.s); set_nz(r.x, wx); break;                 // TSX
        case 0x9A: // TXS
            AW(implied());
            r.s = r.e ? static_cast<uint16_t>(0x0100 | lo8(r.x)) : r.x;
            break;
        case 0x1B: // TCS
            AW(implied());
            r.s = r.e ? static_cast<uint16_t>(0x0100 | lo8(r.a)) : r.a;
            break;
        case 0x3B: AW(implied()); r.a = r.s; set_nz(r.a, true); break;               // TSC
        case 0x5B: AW(implied()); r.d = r.a; set_nz(r.d, true); break;               // TCD
        case 0x7B: AW(implied()); r.a = r.d; set_nz(r.a, true); break;               // TDC
        case 0xEB: // XBA
            AW(implied());
            AW(io(pc_addr()));
            r.a = static_cast<uint16_t>(r.a << 8 | r.a >> 8);
            set_nz(r.a & 0xFF, false);
            break;
        case 0xFB: // XCE
        {
            AW(implied());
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
        case 0x18: AW(implied()); set_flag(FLAG_C, false); break;
        case 0x38: AW(implied()); set_flag(FLAG_C, true); break;
        case 0x58: AW(implied()); set_flag(FLAG_I, false); break;
        case 0x78: AW(implied()); set_flag(FLAG_I, true); break;
        case 0xB8: AW(implied()); set_flag(FLAG_V, false); break;
        case 0xD8: AW(implied()); set_flag(FLAG_D, false); break;
        case 0xF8: AW(implied()); set_flag(FLAG_D, true); break;
        case 0xEA: AW(implied()); break;
        case 0x42: AW(io(pc_addr())); ++r.pc; break; // WDM: a reserved two-byte NOP; its second byte isn't fetched
        case 0xC2: // REP
        {
            const uint8_t v = AW(fetch());
            AW(io(prev_pc()));
            set_p(static_cast<uint8_t>(r.p & ~v));
            break;
        }
        case 0xE2: // SEP
        {
            const uint8_t v = AW(fetch());
            AW(io(prev_pc()));
            set_p(static_cast<uint8_t>(r.p | v));
            break;
        }

        // branches
        case 0x10: AW(branch(!flag(FLAG_N))); break;
        case 0x30: AW(branch(flag(FLAG_N))); break;
        case 0x50: AW(branch(!flag(FLAG_V))); break;
        case 0x70: AW(branch(flag(FLAG_V))); break;
        case 0x90: AW(branch(!flag(FLAG_C))); break;
        case 0xB0: AW(branch(flag(FLAG_C))); break;
        case 0xD0: AW(branch(!flag(FLAG_Z))); break;
        case 0xF0: AW(branch(flag(FLAG_Z))); break;
        case 0x80: AW(branch(true)); break;
        case 0x82: // BRL
        {
            const uint16_t offset = AW(fetch16());
            AW(io(prev_pc()));
            r.pc = static_cast<uint16_t>(r.pc + offset);
            break;
        }

        // the stack
        case 0x48: AW(implied()); if (w) AW(push(hi8(r.a))); AW(push(lo8(r.a))); break;   // PHA
        case 0xDA: AW(implied()); if (wx) AW(push(hi8(r.x))); AW(push(lo8(r.x))); break;  // PHX
        case 0x5A: AW(implied()); if (wx) AW(push(hi8(r.y))); AW(push(lo8(r.y))); break;  // PHY
        case 0x08: AW(implied()); AW(push(r.e ? static_cast<uint8_t>(r.p | 0x30) : r.p)); break; // PHP
        case 0x8B: AW(implied()); AW(push(r.dbr)); break;                               // PHB
        case 0x4B: AW(implied()); AW(push(r.pbr)); break;                               // PHK
        case 0x0B: AW(implied()); AW(push16(r.d, true)); new_stack_done(); break;      // PHD
        case 0x68: // PLA
        {
            AW(implied());
            AW(io(pc_addr()));
            uint16_t v = 0;
            if (w)
                v = AW(pull16(false));
            else
                v = AW(pull());
            set_a(v, w);
            set_nz(v, w);
            break;
        }
        case 0xFA: // PLX
        case 0x7A: // PLY
        {
            AW(implied());
            AW(io(pc_addr()));
            uint16_t v = 0;
            if (wx)
                v = AW(pull16(false));
            else
                v = AW(pull());
            if (op == 0xFA)
                r.x = v;
            else
                r.y = v;
            set_nz(v, wx);
            break;
        }
        case 0x28: AW(implied()); AW(io(pc_addr())); set_p(AW(pull())); break;             // PLP
        case 0xAB: AW(implied()); AW(io(pc_addr())); r.dbr = AW(pull_n()); new_stack_done(); set_nz(r.dbr, false); break; // PLB
        case 0x2B: // PLD
            AW(implied());
            AW(io(pc_addr()));
            r.d = AW(pull16(true));
            new_stack_done();
            set_nz(r.d, true);
            break;
        case 0xF4: AW(push16(AW(fetch16()), true)); new_stack_done(); break; // PEA
        case 0xD4: // PEI
        {
            const uint8_t off = AW(fetch());
            AW(dl_penalty());
            const unsigned lo = AW(read_data(dp_n(off)));
            const unsigned hi = AW(read_data(dp_n(off + 1u)));
            AW(push16(static_cast<uint16_t>(lo | hi << 8), true));
            new_stack_done();
            break;
        }
        case 0x62: // PER
        {
            const uint16_t offset = AW(fetch16());
            AW(io(prev_pc()));
            AW(push16(static_cast<uint16_t>(r.pc + offset), true));
            new_stack_done();
            break;
        }

        // jumps and calls
        case 0x4C: r.pc = AW(fetch16()); break;
        case 0x5C: // JML long
        {
            const uint16_t pc = AW(fetch16());
            r.pbr = AW(fetch());
            r.pc = pc;
            break;
        }
        case 0x6C: // JMP (abs)
        {
            const uint16_t ptr = AW(fetch16());
            const unsigned lo = AW(read_data(ptr));
            const unsigned hi = AW(read_data(bank0(ptr + 1u)));
            r.pc = static_cast<uint16_t>(lo | hi << 8);
            break;
        }
        case 0x7C: // JMP (abs,X)
        {
            const uint16_t base = AW(fetch16());
            AW(io(prev_pc()));
            const auto ptr = static_cast<uint16_t>(base + r.x);
            const uint32_t pb = static_cast<uint32_t>(r.pbr) << 16;
            const unsigned lo = AW(read_data(pb | ptr));
            const unsigned hi = AW(read_data(pb | static_cast<uint16_t>(ptr + 1)));
            r.pc = static_cast<uint16_t>(lo | hi << 8);
            break;
        }
        case 0xDC: // JML [abs]
        {
            const uint16_t ptr = AW(fetch16());
            const unsigned lo = AW(read_data(ptr));
            const unsigned hi = AW(read_data(bank0(ptr + 1u)));
            r.pbr = AW(read_data(bank0(ptr + 2u)));
            r.pc = static_cast<uint16_t>(lo | hi << 8);
            break;
        }
        case 0x20: // JSR abs
        {
            const uint16_t target = AW(fetch16());
            AW(io(prev_pc()));
            const auto ret = static_cast<uint16_t>(r.pc - 1);
            AW(push(hi8(ret)));
            AW(push(lo8(ret)));
            r.pc = target;
            break;
        }
        case 0xFC: // JSR (abs,X)
        {
            const unsigned lo = AW(fetch());
            const auto ret = static_cast<uint16_t>(r.pc); // the operand's last byte
            AW(push_n(hi8(ret)));
            AW(push_n(lo8(ret)));
            const unsigned hi = AW(fetch());
            AW(io(prev_pc()));
            const auto ptr = static_cast<uint16_t>((lo | hi << 8) + r.x);
            const uint32_t pb = static_cast<uint32_t>(r.pbr) << 16;
            const unsigned tlo = AW(read_data(pb | ptr));
            const unsigned thi = AW(read_data(pb | static_cast<uint16_t>(ptr + 1)));
            r.pc = static_cast<uint16_t>(tlo | thi << 8);
            new_stack_done();
            break;
        }
        case 0x22: // JSL
        {
            const uint16_t target = AW(fetch16());
            AW(push_n(r.pbr));
            AW(io(bank0(r.s + 1u)));
            const uint8_t bank = AW(fetch());
            const auto ret = static_cast<uint16_t>(r.pc - 1);
            AW(push_n(hi8(ret)));
            AW(push_n(lo8(ret)));
            r.pbr = bank;
            r.pc = target;
            new_stack_done();
            break;
        }
        case 0x60: // RTS
        {
            AW(implied());
            AW(io(pc_addr()));
            r.pc = AW(pull16(false));
            AW(io(r.s));
            ++r.pc;
            break;
        }
        case 0x6B: // RTL
        {
            AW(implied());
            AW(io(pc_addr()));
            r.pc = static_cast<uint16_t>(AW(pull16(true)) + 1);
            r.pbr = AW(pull_n());
            new_stack_done();
            break;
        }
        case 0x40: // RTI
        {
            AW(implied());
            AW(io(pc_addr()));
            const uint8_t p = AW(pull()); // the pins show the old widths to the end
            r.pc = AW(pull16(false));
            if (!r.e)
                r.pbr = AW(pull());
            set_p(p);
            break;
        }
        case 0x00: AW(software_interrupt(BRK_VECTOR, EMU_IRQ_VECTOR)); break;
        case 0x02: AW(software_interrupt(COP_VECTOR, EMU_COP_VECTOR)); break;

        // block moves
        case 0x54: AW(block_move(1)); break;  // MVN
        case 0x44: AW(block_move(-1)); break; // MVP

        case 0xCB: // WAI
            AW(implied());
            AW(io(pc_addr()));
            state_ = State::Waiting;
            break;
        case 0xDB: // STP
            AW(implied());
            AW(io(pc_addr()));
            state_ = State::Stopped;
            break;

        default:
            break;
        }
    }
