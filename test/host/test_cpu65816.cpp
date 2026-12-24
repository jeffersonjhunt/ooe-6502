/**
 * @file test_cpu65816.cpp
 * @brief The W65C816S beyond one instruction: interrupts, WAI and STP, an interrupted block move, its 24-bit bus,
 * its machine line and the proof machine.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Harte's cases (test_harte65816) check every opcode's cycles one instruction at a time; they don't take an
 * interrupt from a pin, wait, or run a program. These do: what IRQ, NMI and ABORT push and where they go in each
 * mode, a WAI ended by a masked IRQ, a move interrupted between bytes and resumed by RTI, the Decoder's bank
 * routing, and machines/w65c816-proof booted from its file, on the core and on the Session.
 */

#include "harness.h"
#include "test_support.h"

#include "console.h"
#include "cpu65816.h"
#include "machine.h"
#include "session.h"

#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    /// 16 MB of RAM, as a 65816 sees it, counting the accesses it is asked for.
    class LongBus : public Bus
    {
    public:
        LongBus() : mem_(1u << 24, 0) {}
        uint8_t read(uint16_t addr) override { return read_long(addr); }
        void write(uint16_t addr, uint8_t data) override { write_long(addr, data); }
        uint8_t peek(uint16_t addr) const override { return mem_[addr]; }
        uint8_t read_long(uint32_t addr) override
        {
            ++accesses;
            return mem_[addr & 0xFFFFFF];
        }
        void write_long(uint32_t addr, uint8_t data) override
        {
            ++accesses;
            mem_[addr & 0xFFFFFF] = data;
        }
        uint8_t peek_long(uint32_t addr) const override { return mem_[addr & 0xFFFFFF]; }
        void idle() override { ++idles; }
        uint8_t &at(uint32_t addr) { return mem_[addr & 0xFFFFFF]; }
        void put(uint32_t addr, std::initializer_list<uint8_t> bytes)
        {
            for (const uint8_t b : bytes)
                at(addr++) = b;
        }
        void vector(uint16_t at_addr, uint16_t target)
        {
            at(at_addr) = static_cast<uint8_t>(target);
            at(at_addr + 1u) = static_cast<uint8_t>(target >> 8);
        }
        unsigned accesses{0}, idles{0};

    private:
        std::vector<uint8_t> mem_;
    };

    struct Recorder : CycleObserver
    {
        void on_cycle(const BusCycle &c) override { cycles.push_back(c); }
        std::vector<BusCycle> cycles;
    };

    Registers816 native_at(uint8_t pbr, uint16_t pc)
    {
        Registers816 r;
        r.e = false;
        r.p = 0x30; // M and X: 8-bit, I clear
        r.pbr = pbr;
        r.pc = pc;
        r.s = 0x1FF0;
        return r;
    }
} // namespace

TEST(reset_enters_emulation_mode)
{
    LongBus bus;
    bus.vector(Cpu65816::RESET_VECTOR, 0xC123);
    Cpu65816 cpu(bus);
    Registers816 r = native_at(0x44, 0x1234);
    r.d = 0x5555;
    r.dbr = 0x66;
    r.x = 0xABCD;
    cpu.set_regs(r);
    cpu.reset();
    CHECK(cpu.emulation());
    CHECK_EQ(cpu.regs().pc, 0xC123);
    CHECK_EQ(cpu.regs().pbr, 0);
    CHECK_EQ(cpu.regs().dbr, 0);
    CHECK_EQ(cpu.regs().d, 0);
    CHECK_EQ(cpu.regs().s >> 8, 0x01);
    CHECK_EQ(cpu.regs().x, 0xCD); // XH cleared
    CHECK(cpu.m8() && cpu.x8());
    CHECK(cpu.regs().p & Cpu65816::FLAG_I);
}

TEST(an_internal_cycle_selects_nothing)
{
    // NOP: the opcode fetch (VDA and VPA) is a read; its second cycle has neither, so the bus idles.
    LongBus bus;
    bus.put(0x123456, {0xEA});
    Cpu65816 cpu(bus);
    cpu.set_regs(native_at(0x12, 0x3456));
    Recorder rec;
    cpu.set_observer(&rec);
    CHECK_EQ(cpu.step(), 2u);
    CHECK_EQ(bus.accesses, 1u);
    CHECK_EQ(bus.idles, 1u);
    REQUIRE(rec.cycles.size() == 2);
    CHECK_EQ(rec.cycles[0].bank, 0x12);
    CHECK_EQ(rec.cycles[0].addr, 0x3456);
    CHECK(rec.cycles[0].sync);
    CHECK_EQ(rec.cycles[0].status & 3, BusCycle::STATUS_VDA | BusCycle::STATUS_VPA);
    CHECK_EQ(rec.cycles[1].status & 3, 0);
    CHECK(rec.cycles[1].status & BusCycle::STATUS_65816);
}

TEST(irq_in_native_mode_pushes_the_bank)
{
    LongBus bus;
    bus.vector(Cpu65816::IRQ_VECTOR, 0x8000);
    Cpu65816 cpu(bus);
    Registers816 r = native_at(0x12, 0x3456);
    r.p = static_cast<uint8_t>(0x30 | Cpu65816::FLAG_D);
    cpu.set_regs(r);
    Recorder rec;
    cpu.set_observer(&rec);
    cpu.irq();
    CHECK_EQ(rec.cycles.size(), 8u);
    CHECK_EQ(cpu.regs().pc, 0x8000);
    CHECK_EQ(cpu.regs().pbr, 0);
    CHECK_EQ(cpu.regs().s, 0x1FEC);
    CHECK_EQ(bus.at(0x1FF0), 0x12); // PBR
    CHECK_EQ(bus.at(0x1FEF), 0x34); // PCH
    CHECK_EQ(bus.at(0x1FEE), 0x56); // PCL
    CHECK_EQ(bus.at(0x1FED), 0x38); // P as it was
    CHECK(cpu.regs().p & Cpu65816::FLAG_I);
    CHECK(!(cpu.regs().p & Cpu65816::FLAG_D));
    REQUIRE(rec.cycles.size() == 8);
    CHECK(rec.cycles[6].vector_pull && rec.cycles[7].vector_pull);
    CHECK_EQ(rec.cycles[6].addr, Cpu65816::IRQ_VECTOR);
}

TEST(irq_in_emulation_mode_is_a_65c02s)
{
    LongBus bus;
    bus.vector(Cpu65816::EMU_IRQ_VECTOR, 0x9000);
    Cpu65816 cpu(bus);
    Registers816 r;
    r.pc = 0x3456;
    r.s = 0x01F0;
    r.p = 0x20;
    cpu.set_regs(r);
    Recorder rec;
    cpu.set_observer(&rec);
    cpu.irq();
    CHECK_EQ(rec.cycles.size(), 7u);
    CHECK_EQ(cpu.regs().pc, 0x9000);
    CHECK_EQ(cpu.regs().s, 0x01ED);
    CHECK_EQ(bus.at(0x01F0), 0x34);
    CHECK_EQ(bus.at(0x01EF), 0x56);
    CHECK_EQ(bus.at(0x01EE) & 0x30, 0x20); // B clear: an IRQ, not a BRK
}

TEST(nmi_and_abort_take_their_vectors_in_each_mode)
{
    struct Case
    {
        bool emulation, abort;
        uint16_t vector;
    };
    for (const Case c : {Case{false, false, Cpu65816::NMI_VECTOR}, Case{true, false, Cpu65816::EMU_NMI_VECTOR},
                         Case{false, true, Cpu65816::ABORT_VECTOR}, Case{true, true, Cpu65816::EMU_ABORT_VECTOR}})
    {
        LongBus bus;
        bus.vector(c.vector, 0x7000);
        Cpu65816 cpu(bus);
        Registers816 r = native_at(0, 0x2000);
        r.e = c.emulation;
        r.s = c.emulation ? 0x01F0 : 0x1FF0;
        r.p = static_cast<uint8_t>(0x30 | Cpu65816::FLAG_I); // masked: NMI and ABORT don't care
        cpu.set_regs(r);
        bus.put(0x2000, {0xE8}); // INX: ABORT stops it before it runs
        if (c.abort)
            cpu.abort();
        else
            cpu.nmi();
        CHECK_EQ(cpu.regs().pc, 0x7000);
        CHECK_EQ(cpu.regs().x, 0); // the aborted instruction didn't run
        const uint16_t s = r.s;
        CHECK_EQ(bus.at(static_cast<uint16_t>(s - (c.emulation ? 0 : 1))), 0x20); // the return is its address
        CHECK_EQ(bus.at(static_cast<uint16_t>(s - (c.emulation ? 1 : 2))), 0x00);
    }
}

namespace
{
    /// A bus whose guard refuses the first write into [first, last] and pulls ABORTB in that cycle, as the OO-2's
    /// north bridge did for EMUCTL's SYSRO and ABORT until oo-2 removed them (2026-12-04; the core keeps the chip's
    /// ABORT); then it lets writes by, so the ABORT sequence's pushes and a rerun after RTI land.
    class GuardBus : public LongBus
    {
    public:
        GuardBus(uint32_t first_addr, uint32_t last_addr) : first(first_addr), last(last_addr) {}
        void write_long(uint32_t addr, uint8_t data) override
        {
            const uint32_t a = addr & 0xFFFFFF;
            if (armed && a >= first && a <= last)
            {
                armed = false;
                pulled = true;
                dropped = a;
                return;
            }
            LongBus::write_long(addr, data);
        }
        bool take_abort() override
        {
            const bool a = pulled;
            pulled = false;
            return a;
        }
        uint32_t first, last;
        bool armed{true}, pulled{false};
        uint32_t dropped{0};
    };

    constexpr uint16_t HANDLER = 0x7000; ///< the ABORT vector's target: an RTI
    constexpr uint8_t RTI = 0x40;

    /// One instruction at `pc` (bank 0) run on `bus` with `r`, whose guarded write aborts it: the registers put
    /// back, its own address and P pushed (and PBR in native mode), the vector taken, after `cycles` of its own
    /// and the ABORT sequence's 7 (emulation) or 8 (native). Then RTI runs it again, unguarded.
    void check_aborted(GuardBus &bus, const Registers816 &r, unsigned cycles, uint32_t dropped)
    {
        bus.vector(r.e ? Cpu65816::EMU_ABORT_VECTOR : Cpu65816::ABORT_VECTOR, HANDLER);
        bus.at(HANDLER) = RTI;
        Cpu65816 cpu(bus);
        cpu.set_regs(r);
        const Registers816 before = cpu.regs();
        CHECK_EQ(cpu.step(), cycles + (r.e ? 7u : 8u));
        CHECK_EQ(bus.dropped, dropped);
        const Registers816 &now = cpu.regs();
        CHECK_EQ(now.pc, HANDLER);
        CHECK_EQ(now.pbr, 0);
        CHECK(now.e == before.e);
        CHECK_EQ(now.a, before.a);
        CHECK_EQ(now.x, before.x);
        CHECK_EQ(now.y, before.y);
        CHECK_EQ(now.d, before.d);
        CHECK_EQ(now.dbr, before.dbr);
        CHECK(now.p & Cpu65816::FLAG_I);
        // The pushes: the instruction's own address, and P as it was before it (its flags undone).
        uint16_t s = before.s;
        const auto next = [&] {
            const uint8_t v = bus.at(s);
            s = before.e ? static_cast<uint16_t>(0x0100 | ((s - 1u) & 0xFF)) : static_cast<uint16_t>(s - 1);
            return v;
        };
        if (!before.e)
            CHECK_EQ(next(), before.pbr);
        CHECK_EQ(next(), before.pc >> 8);
        CHECK_EQ(next(), before.pc & 0xFF);
        CHECK_EQ(next(), before.e ? static_cast<uint8_t>(before.p & ~0x10) | 0x20 : before.p);
        CHECK_EQ(now.s, s);
        // RTI puts it all back, and the instruction runs again, its write landing now.
        cpu.step();
        CHECK_EQ(cpu.regs().pc, before.pc);
        CHECK_EQ(cpu.regs().s, before.s);
        CHECK_EQ(cpu.regs().p, before.p);
        cpu.step();
        CHECK(!bus.pulled);
        CHECK(cpu.regs().pc != HANDLER);
    }

    Registers816 at(bool emulation, uint16_t pc)
    {
        Registers816 r = native_at(0, pc);
        r.e = emulation;
        r.s = emulation ? 0x01F0 : 0x1FF0;
        r.p = emulation ? 0x34 : 0x30; // I set in emulation mode, clear in native: ABORT doesn't look
        r.a = 0x1234;
        r.x = emulation ? 0x56 : 0x0056;
        r.y = 0x78;
        r.d = 0;
        return r;
    }
} // namespace

TEST(abort_from_the_pin_a_store)
{
    // STA $F900 (4 cycles): its one write refused; nothing else to undo but the PC; in each mode.
    for (const bool emulation : {false, true})
    {
        GuardBus bus(0xF800, 0xFFFF);
        bus.put(0x2000, {0x8D, 0x00, 0xF9});
        check_aborted(bus, at(emulation, 0x2000), 4, 0x00F900);
        CHECK_EQ(bus.at(0xF900), 0x34); // the rerun's
    }
}

TEST(abort_from_the_pin_a_read_modify_write)
{
    // INC $F900 (6 cycles): it reads, works and writes; the write is refused, and N and Z are put back.
    for (const bool emulation : {false, true})
    {
        GuardBus bus(0xF800, 0xFFFF);
        bus.put(0x2000, {0xEE, 0x00, 0xF9});
        bus.at(0xF900) = 0x7F; // INC would set N
        check_aborted(bus, at(emulation, 0x2000), 6, 0x00F900);
        CHECK_EQ(bus.at(0xF900), 0x80);
    }
}

TEST(abort_from_the_pin_a_16_bit_store_keeps_its_other_byte)
{
    // STA $F7FF with a 16-bit A (5 cycles), native: the low byte lands at $F7FF, the high byte at $F800 is
    // refused, and the instruction is aborted after both (oo-2's hw/design.md, the 65C816 core's item 2).
    GuardBus bus(0xF800, 0xFFFF);
    bus.put(0x2000, {0x8D, 0xFF, 0xF7});
    Registers816 r = at(false, 0x2000);
    r.p = 0x10; // M clear: 16-bit A
    check_aborted(bus, r, 5, 0x00F800);
    CHECK_EQ(bus.at(0xF7FF), 0x34);
    CHECK_EQ(bus.at(0xF800), 0x12); // the rerun's high byte
}

TEST(abort_from_the_pin_a_stack_push)
{
    // PHA (3 cycles) with S in the guarded range: S is put back, so the ABORT sequence pushes where PHA did.
    for (const bool emulation : {false, true})
    {
        const uint16_t s = emulation ? 0x01F0 : 0x1FF0;
        GuardBus bus(s, s);
        bus.put(0x2000, {0x48});
        check_aborted(bus, at(emulation, 0x2000), 3, s);
        CHECK_EQ(bus.at(s), 0x34); // the rerun's push
    }
}

TEST(abort_from_the_pin_a_long_store_and_a_jsr)
{
    for (const bool emulation : {false, true})
    {
        // STA $12F900 (STA long, 5 cycles): the bank's address refused.
        GuardBus bus(0x12F800, 0x12FFFF);
        bus.put(0x2000, {0x8F, 0x00, 0xF9, 0x12});
        check_aborted(bus, at(emulation, 0x2000), 5, 0x12F900);
        CHECK_EQ(bus.at(0x12F900), 0x34);

        // JSR $3000 (6 cycles), its return address's high byte refused: PC and S are put back, though it had
        // jumped, and the low byte's push still lands.
        const uint16_t s = emulation ? 0x01F0 : 0x1FF0;
        GuardBus jsr(s, s);
        jsr.put(0x2000, {0x20, 0x00, 0x30});
        Registers816 r = at(emulation, 0x2000);
        check_aborted(jsr, r, 6, s);
        CHECK_EQ(jsr.at(static_cast<uint16_t>(s - 1)), 0x02); // the rerun's PCL ($2002)
    }
}

TEST(wai_waits_and_a_masked_irq_ends_it)
{
    LongBus bus;
    bus.put(0x0200, {0xCB, 0xE8}); // WAI; INX
    Cpu65816 cpu(bus);
    Registers816 r = native_at(0, 0x0200);
    r.p = static_cast<uint8_t>(0x30 | Cpu65816::FLAG_I);
    cpu.set_regs(r);
    CHECK_EQ(cpu.step(), 3u);
    CHECK(cpu.state() == Cpu65816::State::Waiting);
    CHECK_EQ(cpu.step(), 1u); // the clock runs, the bus idles
    cpu.irq();                // masked: WAI ends, nothing is taken
    CHECK(cpu.state() == Cpu65816::State::Running);
    cpu.step();
    CHECK_EQ(cpu.regs().x, 1);
    CHECK_EQ(cpu.regs().pc, 0x0202);
}

TEST(stp_holds_until_reset)
{
    LongBus bus;
    bus.put(0x0200, {0xDB});
    bus.vector(Cpu65816::RESET_VECTOR, 0x0400);
    bus.vector(Cpu65816::NMI_VECTOR, 0x0300);
    Cpu65816 cpu(bus);
    cpu.set_regs(native_at(0, 0x0200));
    cpu.step();
    CHECK(cpu.state() == Cpu65816::State::Stopped);
    cpu.nmi();
    cpu.irq();
    CHECK(cpu.state() == Cpu65816::State::Stopped);
    cpu.reset();
    CHECK(cpu.state() == Cpu65816::State::Running);
    CHECK_EQ(cpu.regs().pc, 0x0400);
}

TEST(an_interrupted_block_move_resumes)
{
    // MVN $02,$01 moving 6 bytes from 01:1000 to 02:2000; an IRQ after two bytes, whose handler is RTI.
    LongBus bus;
    bus.put(0x000300, {0x54, 0x02, 0x01});
    bus.put(0x000310, {0x40}); // RTI
    bus.vector(Cpu65816::IRQ_VECTOR, 0x0310);
    for (unsigned i = 0; i < 6; ++i)
        bus.at(0x011000 + i) = static_cast<uint8_t>(0xA0 + i);
    Cpu65816 cpu(bus);
    Registers816 r = native_at(0, 0x0300);
    r.p = 0x00; // 16-bit everything
    r.a = 5;    // the count less one
    r.x = 0x1000;
    r.y = 0x2000;
    cpu.set_regs(r);
    CHECK_EQ(cpu.step(), 7u);
    CHECK_EQ(cpu.step(), 7u);
    CHECK_EQ(cpu.regs().pc, 0x0300); // still on the move
    cpu.irq();
    CHECK_EQ(cpu.regs().pc, 0x0310);
    cpu.step(); // RTI: back to the MVN
    CHECK_EQ(cpu.regs().pc, 0x0300);
    for (int i = 0; i < 20 && cpu.regs().pc == 0x0300; ++i)
        cpu.step();
    CHECK_EQ(cpu.regs().pc, 0x0303);
    CHECK_EQ(cpu.regs().a, 0xFFFF);
    CHECK_EQ(cpu.regs().x, 0x1006);
    CHECK_EQ(cpu.regs().y, 0x2006);
    CHECK_EQ(cpu.regs().dbr, 0x02);
    for (unsigned i = 0; i < 6; ++i)
        CHECK_EQ(bus.at(0x022000 + i), 0xA0 + i);
}

TEST(the_decoder_routes_a_bank)
{
    // Without a north bridge bank 0 is memory 0000-FFFF as for a 6502, and bank 1 memory 010000-01FFFF.
    std::string error;
    auto m = Machine::build("cpu w65c816s\nram 0000-FFFF\nram 10000-1FFFF\n", "inline", {}, error);
    REQUIRE(m != nullptr);
    CHECK(m->cpu() == "w65c816s");
    Decoder &bus = m->bus();
    const uint64_t t0 = bus.now();
    bus.write_long(0x010005, 0x5A);
    bus.write_long(0x000005, 0xA5);
    CHECK_EQ(bus.read_long(0x010005), 0x5A);
    CHECK_EQ(bus.peek_long(0x000005), 0xA5);
    CHECK_EQ(bus.peek(0x0005), 0xA5);
    CHECK_EQ(bus.peek_long(0x020005), Decoder::UNMAPPED_READ); // no bank 2
    CHECK_EQ(bus.now() - t0, 3u); // three cycles; the peeks none

    // A bus that decodes only A0-A15 sees bank 1 as bank 0.
    FlatBus flat;
    flat.at(0x0005) = 0x77;
    CHECK_EQ(static_cast<Bus &>(flat).read_long(0x010005), 0x77);
}

TEST(a_machine_names_its_cpu)
{
    std::string error;
    CHECK(Machine::build("cpu w65c817\nram 0000-FFFF\n", "inline", {}, error) == nullptr);
    CHECK(error.find("w65c816s") != std::string::npos);
}

TEST(the_proof_machine_says_ok)
{
    // machines/w65c816-proof: built from its file alone, its ROM beside it, on a Cpu65816. It resets in emulation
    // mode, goes native with 16-bit registers, stores "OK" in bank 1 and sends it from there to its ACIA, then counts.
    std::string error;
    auto m = Machine::load(EMU_W65C816_PROOF, {}, error);
    REQUIRE(m != nullptr);
    REQUIRE(m->clock("cpu") != nullptr);
    CHECK(m->cpu() == "w65c816s");
    auto console = make_console(*m, error);
    REQUIRE(console != nullptr);
    Cpu65816 cpu(m->bus());
    m->bus().reset();
    cpu.reset();
    CHECK(cpu.emulation());
    const uint64_t c0 = cpu.cycles(), t0 = m->bus().now_tick();
    // Until it has said OK and is counting (bounded: a ROM that never does is a failure).
    std::string out;
    auto counting = [&] { return (m->bus().peek(0x00) | m->bus().peek(0x01) << 8) != 0; };
    while (out.find("OK\r\n") == std::string::npos || !counting())
    {
        REQUIRE(cpu.cycles() - c0 < 1'000'000);
        cpu.step();
        console->service();
        for (uint8_t ch = 0; console->output(ch);)
            out += static_cast<char>(ch);
    }
    CHECK_EQ(m->bus().now_tick() - t0, (cpu.cycles() - c0) * 28); // its clock line: 28 master ticks a cycle
    CHECK(out == "OK\r\n");
    CHECK(!cpu.emulation());
    CHECK(!cpu.m8() && !cpu.x8()); // counting 16 bits at a time
    CHECK_EQ(m->bus().peek_long(0x010000), 'O');
    CHECK_EQ(m->bus().peek_long(0x010001), 'K');
    CHECK((m->bus().peek(0x00) | m->bus().peek(0x01) << 8) != 0);
}

TEST(the_session_runs_a_65816_machine)
{
    // The Session's run loop runs either core (the OO-2's M1; until then it refused this machine): the proof
    // machine's ROM says OK on its ACIA through the Session's console, and counts in native mode.
    std::string error;
    auto s = Session::create({EMU_W65C816_PROOF, "", ""}, error);
    REQUIRE(s != nullptr);
    CHECK(s->cpu() == "w65c816s");
    CHECK(s->regs816().e);
    std::string out;
    for (int n = 0; out.find("OK\r\n") == std::string::npos; ++n) // until it has said OK (bounded)
    {
        REQUIRE(n < 1000);
        s->run(1000);
        out += s->take_output();
    }
    CHECK(out == "OK\r\n");
    CHECK(!s->regs816().e);
    CHECK_EQ(s->peek_long(0x010000), 'O');
}

int main()
{
    return run_all();
}
