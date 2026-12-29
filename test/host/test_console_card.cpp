/**
 * @file test_console_card.cpp
 * @brief The Console card (hw/design.md, "Front Panel", "Console registers").
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The card on a backplane machine with /BOOTSEL, so W3 is RAM block 63:
 * code at CPU $C800 is at physical $FC800, and a breakpoint has to compare
 * all 20 address lines to tell it from $0C800. A small run loop does what
 * the app's does: ask the card before each instruction, then IRQ, NMI and
 * START after it. Revision 2 (the OO-2's, M5) on an OO-2 with no CPU, its bus driven by hand: 24-bit registers,
 * TOPRAM, and EXAM and DEP by the CPU card's external grant, untimed while halted and outside the CPU's lock and a
 * DMA take while running; the same with no grant observer, as the Session's trace off leaves the bus (R140-1).
 */

#include "harness.h"

#include "console_card.h"
#include "cpu6502.h"
#include "dma_controller.h"
#include "machine.h"
#include "usb_card.h"

#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint16_t CARD = 0xC700;
    constexpr uint16_t IRQH = 0xC689; // the north bridge's interrupt sources, active low
    constexpr uint16_t CODE = 0xC800; // physical $FC800
    constexpr uint32_t CODE_PHYS = 0xFC800;

    struct Panel
    {
        /// `more`: machine lines added to the panel's.
        explicit Panel(const std::string &more = "")
        {
            std::string error;
            machine = Machine::build("cpu w65c02s\n"
                                     "northbridge backplane bootsel\n"
                                     "ram 00000-FFFFF module=0\n"
                                     "console 700-77F space=io name=console irq\n" + more,
                                     "panel.machine", {}, error);
            if (!machine)
            {
                std::printf("  %s\n", error.c_str());
                return;
            }
            card = machine->find<ConsoleCard>();
            cpu = std::make_unique<Cpu6502>(machine->bus(), Cpu6502::Model::W65C02S);
            cpu->set_observer(card);
        }

        bool ok() const { return card != nullptr; }
        Decoder &bus() { return machine->bus(); }
        uint8_t reg(uint8_t r) { return bus().peek(static_cast<uint16_t>(CARD + r)); }
        void set(uint8_t r, uint8_t v) { bus().poke(static_cast<uint16_t>(CARD + r), v); }
        uint32_t reg20(uint8_t r)
        {
            return reg(r) | static_cast<uint32_t>(reg(static_cast<uint8_t>(r + 1))) << 8 |
                   static_cast<uint32_t>(reg(static_cast<uint8_t>(r + 2))) << 16;
        }
        void set20(uint8_t r, uint32_t v)
        {
            for (uint8_t i = 0; i < 3; ++i)
                set(static_cast<uint8_t>(r + i), static_cast<uint8_t>(v >> (8 * i)));
        }

        /// Load `code` at CODE, the vectors at $FFFA-$FFFF, and reset.
        void boot(const std::vector<uint8_t> &code, uint16_t nmi = CODE, uint16_t irq = CODE)
        {
            for (size_t i = 0; i < code.size(); ++i)
                bus().poke(static_cast<uint16_t>(CODE + i), code[i]);
            const uint16_t vectors[] = {nmi, CODE, irq};
            for (unsigned i = 0; i < 3; ++i)
            {
                bus().poke(static_cast<uint16_t>(0xFFFA + 2 * i), static_cast<uint8_t>(vectors[i]));
                bus().poke(static_cast<uint16_t>(0xFFFB + 2 * i), static_cast<uint8_t>(vectors[i] >> 8));
            }
            bus().reset();
            cpu->reset();
        }

        /// Up to `max` instructions, as the app's run loop.
        /// @return instructions run before the card stopped it (or `max`)
        unsigned run(unsigned max)
        {
            for (unsigned i = 0; i < max; ++i)
            {
                if (!card->may_run(cpu->regs().pc))
                    return i;
                cpu->step();
                if (bus().irq())
                    cpu->irq();
                if (card->take_nmi())
                    cpu->nmi();
                if (card->take_start())
                {
                    bus().reset();
                    cpu->reset();
                }
            }
            return max;
        }
        uint16_t pc() const { return cpu->regs().pc; }

        std::unique_ptr<Machine> machine;
        ConsoleCard *card{nullptr};
        std::unique_ptr<Cpu6502> cpu;
    };

    // INX; INX; INX; JMP CODE: four instructions, 9 cycles a lap
    const std::vector<uint8_t> LOOP = {0xE8, 0xE8, 0xE8, 0x4C, 0x00, 0xC8};
} // namespace

TEST(registers_read_back_and_reset)
{
    Panel p;
    REQUIRE(p.ok());
    CHECK_EQ(p.reg(ConsoleCard::ID_REG), 0xE1);
    p.card->set_switches(0xABCDEF);                  // 24 bits in: only A0-A19 exist
    CHECK_EQ(p.reg20(ConsoleCard::SWR), 0xBCDEFu);
    CHECK_EQ(p.reg(ConsoleCard::PANEL), 0x00);
    p.card->set_halt_switch(true);
    p.card->set_bus_cycle_switch(true);
    CHECK_EQ(p.reg(ConsoleCard::PANEL), ConsoleCard::HALT_SWITCH | ConsoleCard::BUS_CYCLE);
    p.set(ConsoleCard::CTRL, 0xFF);
    CHECK_EQ(p.reg(ConsoleCard::CTRL), 0x0D);        // HALT, LOCK, DISPLAY select
    p.set20(ConsoleCard::BPADDR, 0xFFFFFF);
    CHECK_EQ(p.reg20(ConsoleCard::BPADDR), 0xFFFFFu);
    p.set(ConsoleCard::BPCTRL, 0xFF);
    CHECK_EQ(p.reg(ConsoleCard::BPCTRL), 0x1F);
    p.set20(ConsoleCard::PADDR, 0x12345);
    CHECK_EQ(p.reg20(ConsoleCard::PADDR), 0x12345u);
    p.set(ConsoleCard::SWR, 0x00);                   // read-only
    CHECK_EQ(p.reg(ConsoleCard::SWR), 0xEF);
    CHECK_EQ(p.reg(ConsoleCard::DISPLAY), 0xFF);     // write-only
    CHECK_EQ(p.reg(0x40), 0xFF);                     // unused
}

TEST(keys_clear_on_read_interrupt_and_lock)
{
    Panel p;
    REQUIRE(p.ok());
    p.card->press(ConsoleCard::LOAD_ADRS);
    CHECK_EQ(p.reg(ConsoleCard::KEYS), ConsoleCard::LOAD_ADRS); // peek leaves it
    CHECK_EQ(p.reg(ConsoleCard::STATUS) & ConsoleCard::KEY_PRESSED, ConsoleCard::KEY_PRESSED);
    CHECK_EQ(p.bus().read(static_cast<uint16_t>(CARD + ConsoleCard::KEYS)), ConsoleCard::LOAD_ADRS);
    CHECK_EQ(p.reg(ConsoleCard::KEYS), 0x00);                   // a CPU read clears it
    CHECK(!p.bus().irq());                                       // IEN off: no interrupt

    p.set(ConsoleCard::IEN, 0x01);
    p.card->press(ConsoleCard::EXAM);
    CHECK(p.bus().irq());
    CHECK_EQ(p.reg(ConsoleCard::ISR), 0x01);
    CHECK_EQ(p.bus().peek(IRQH), 0xBF);                          // bit 6: module E
    p.set(ConsoleCard::ISR, 0x01);                               // write 1 to clear
    CHECK(!p.bus().irq());

    // LOCK: the panel's keys and HALT switch do nothing; the remote panel still works.
    p.card->set_switches(0x00042);
    p.set(ConsoleCard::CTRL, ConsoleCard::LOCK);
    p.card->press(ConsoleCard::LOAD_ADRS);
    p.card->set_halt_switch(true);
    CHECK_EQ(p.reg20(ConsoleCard::PADDR), 0u);
    CHECK(!p.card->halted());
    p.set(ConsoleCard::KEYS, ConsoleCard::LOAD_ADRS);            // over SPI
    CHECK_EQ(p.reg20(ConsoleCard::PADDR), 0x42u);
    p.set(ConsoleCard::CTRL, 0x00);
    p.card->set_lock_switch(true);                               // the keyswitch at LOCK
    CHECK(!p.card->halted());
    p.card->set_lock_switch(false);
    CHECK(p.card->halted());
}

TEST(load_adrs_exam_and_dep_reach_physical_memory)
{
    Panel p;
    REQUIRE(p.ok());
    Decoder &bus = p.bus();
    bus.write_physical(0x12345, 0x11);
    bus.write_physical(0x12346, 0x22);
    p.card->set_switches(0x12345);
    p.card->press(ConsoleCard::LOAD_ADRS);
    p.card->press(ConsoleCard::EXAM);                 // not halted: EXAM does nothing
    CHECK_EQ(p.reg20(ConsoleCard::PADDR), 0x12345u);

    p.card->set_halt_switch(true);
    p.card->press(ConsoleCard::EXAM);
    ConsoleCard::Lights l = p.card->lights();
    CHECK_EQ(l.data[0], 1.0f);                        // $11 on the data lights
    CHECK_EQ(l.data[4], 1.0f);
    CHECK_EQ(l.data[1], 0.0f);
    CHECK_EQ(l.addr[16], 1.0f);                       // $12345 on the address lights
    CHECK_EQ(l.addr[17], 0.0f);
    p.card->press(ConsoleCard::EXAM);                 // a second EXAM steps on
    CHECK_EQ(p.reg20(ConsoleCard::PADDR), 0x12346u);
    CHECK_EQ(p.card->lights().data[1], 1.0f);         // $22

    p.card->set_switches(0x000A5);
    p.card->press(ConsoleCard::DEP);                  // after EXAM: the same address
    CHECK_EQ(bus.peek_physical(0x12346), 0xA5);
    p.card->set_switches(0x0005A);
    p.card->press(ConsoleCard::DEP);                  // a second DEP steps on
    CHECK_EQ(bus.peek_physical(0x12347), 0x5A);
    CHECK_EQ(p.reg20(ConsoleCard::PADDR), 0x12347u);
    CHECK_EQ(bus.peek_physical(0x12345), 0x11);       // nothing else touched
}

TEST(halt_switch_and_cont_step_one_instruction)
{
    Panel p;
    REQUIRE(p.ok());
    p.boot(LOOP);
    CHECK_EQ(p.run(8), 8u);
    p.card->set_halt_switch(true);
    CHECK_EQ(p.run(8), 0u);
    CHECK_EQ(p.reg(ConsoleCard::STATUS) & ConsoleCard::HALTED, ConsoleCard::HALTED);
    const uint16_t at = p.pc();
    const uint64_t cycles = p.cpu->cycles();
    CHECK_EQ(p.run(8), 0u);
    CHECK_EQ(p.cpu->cycles(), cycles);                // halted: nothing runs

    p.card->press(ConsoleCard::CONT);                 // S INST: exactly one
    CHECK_EQ(p.run(8), 1u);
    CHECK(p.pc() != at);
    CHECK(p.card->halted());
    p.card->press(ConsoleCard::CONT);
    CHECK_EQ(p.run(8), 1u);

    p.card->set_halt_switch(false);                   // ENABLE: CONT runs on
    CHECK_EQ(p.run(8), 8u);
    p.card->press(ConsoleCard::CONT);                 // CONT while running: nothing
    CHECK_EQ(p.run(8), 8u);
}

TEST(a_program_halts_itself_and_cont_resumes)
{
    Panel p;
    REQUIRE(p.ok());
    p.boot({0xA9, 0x01, 0x8D, 0x06, 0xC7, // LDA #$01; STA CTRL: HALT
            0xE8, 0x4C, 0x05, 0xC8});     // INX; JMP *-1
    CHECK_EQ(p.run(10), 2u);                          // stops after the STA
    CHECK_EQ(p.pc(), CODE + 5);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), 0x0C706u);  // the STA's write: in the I/O hole, the CPU address
    CHECK_EQ(p.reg(ConsoleCard::LDATA), 0x01);
    CHECK_EQ(p.reg(ConsoleCard::LSTAT), 0x00);        // a write: RWB low, no SYNC
    p.card->press(ConsoleCard::CONT);
    CHECK_EQ(p.reg(ConsoleCard::CTRL), 0x00);
    CHECK_EQ(p.run(10), 10u);
}

TEST(a_fetch_breakpoint_halts_before_the_instruction)
{
    Panel p;
    REQUIRE(p.ok());
    p.boot(LOOP);
    p.set20(ConsoleCard::BPADDR, 0x0C802);            // A16-A19 wrong: never matches
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_FETCH);
    CHECK_EQ(p.run(20), 20u);

    p.set20(ConsoleCard::BPADDR, CODE_PHYS + 2);      // the third INX
    CHECK_EQ(p.run(20), 2u);                          // from CODE: two INX to get there
    CHECK_EQ(p.pc(), CODE + 2);
    CHECK_EQ(p.reg(ConsoleCard::STATUS), ConsoleCard::HALTED | ConsoleCard::HIT);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), CODE_PHYS + 2);
    CHECK_EQ(p.reg(ConsoleCard::LDATA), 0xE8);
    CHECK_EQ(p.reg(ConsoleCard::LSTAT), ConsoleCard::L_SYNC | ConsoleCard::L_RWB);

    p.card->press(ConsoleCard::CONT);                 // runs on, round the loop, and back
    CHECK_EQ(p.run(20), 4u);
    CHECK_EQ(p.pc(), CODE + 2);
    p.set(ConsoleCard::STATUS, ConsoleCard::HIT);     // hit stays until cleared
    CHECK_EQ(p.reg(ConsoleCard::STATUS), ConsoleCard::HALTED | ConsoleCard::KEY_PRESSED); // CONT is unread

    p.card->set_halt_switch(true);                    // CONT on the breakpoint with HALT down: one step
    p.card->press(ConsoleCard::CONT);
    CHECK_EQ(p.run(20), 1u);
    CHECK_EQ(p.pc(), CODE + 3);
}

TEST(a_breakpoint_after_the_halt_switch_lets_go_latches_its_own_cycle)
{
    // The WebUI's Run: the HALT switch to ENABLE, then CONT (nothing, the CPU is running already). The
    // switch's stop is over, so the next breakpoint's cycle is the one the latch holds (item 14).
    Panel p;
    REQUIRE(p.ok());
    p.boot(LOOP);
    CHECK_EQ(p.run(8), 8u);                           // round the loop twice: at CODE
    p.card->set_halt_switch(true);
    CHECK_EQ(p.run(8), 0u);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), CODE_PHYS + 5); // the JMP's last byte: the switch's stop cycle
    p.card->set_halt_switch(false);
    p.card->press(ConsoleCard::CONT);
    p.set20(ConsoleCard::BPADDR, CODE_PHYS + 2);      // the third INX
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_FETCH);
    CHECK_EQ(p.run(20), 2u);
    CHECK_EQ(p.pc(), CODE + 2);
    CHECK_EQ(p.reg(ConsoleCard::STATUS) & ConsoleCard::HIT, ConsoleCard::HIT);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), CODE_PHYS + 2);
    CHECK_EQ(p.reg(ConsoleCard::LDATA), 0xE8);
    CHECK_EQ(p.reg(ConsoleCard::LSTAT), ConsoleCard::L_SYNC | ConsoleCard::L_RWB);
}

TEST(read_and_write_breakpoints_latch_their_cycle)
{
    Panel p;
    REQUIRE(p.ok());
    p.bus().poke(0x1234, 0x77);
    p.boot({0xAD, 0x34, 0x12,       // LDA $1234
            0x8D, 0x45, 0x23,       // STA $2345
            0xE8,                   // INX
            0x4C, 0x00, 0xC8});     // JMP CODE

    // A read breakpoint on code is not a fetch breakpoint: fetches do not match it.
    p.set20(ConsoleCard::BPADDR, CODE_PHYS + 6);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_READ);
    CHECK_EQ(p.run(12), 12u);

    p.boot({0xAD, 0x34, 0x12, 0x8D, 0x45, 0x23, 0xE8, 0x4C, 0x00, 0xC8});
    p.set20(ConsoleCard::BPADDR, 0x12345);            // A0-A15 match the STA's, A16-A19 do not
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_WRITE);
    CHECK_EQ(p.run(12), 12u);

    p.boot({0xAD, 0x34, 0x12, 0x8D, 0x45, 0x23, 0xE8, 0x4C, 0x00, 0xC8});
    p.set20(ConsoleCard::BPADDR, 0x02345);            // W0 is RAM block 0
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_WRITE);
    CHECK_EQ(p.run(12), 2u);                          // stops after the STA, not in it
    CHECK_EQ(p.pc(), CODE + 6);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), 0x02345u);
    CHECK_EQ(p.reg(ConsoleCard::LDATA), 0x77);
    CHECK_EQ(p.reg(ConsoleCard::LSTAT), 0x00);
    CHECK_EQ(p.card->lights().addr[13], 1.0f);        // the lights froze on that cycle
    p.card->press(ConsoleCard::CONT);

    p.set20(ConsoleCard::BPADDR, 0x01234);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_READ);
    CHECK_EQ(p.run(12), 3u);                          // INX, JMP, then the LDA
    CHECK_EQ(p.pc(), CODE + 3);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), 0x01234u);
    CHECK_EQ(p.reg(ConsoleCard::LSTAT), ConsoleCard::L_RWB);
}

TEST(the_latch_keeps_the_matching_cycle_not_the_last)
{
    // INC $2345 reads $41, writes $41 back (the 65C02's dummy cycle is a
    // read), then writes $42: a read breakpoint keeps the read.
    Panel p;
    REQUIRE(p.ok());
    p.bus().poke(0x2345, 0x41);
    p.boot({0xEE, 0x45, 0x23,       // INC $2345
            0x4C, 0x03, 0xC8});     // JMP *
    p.set20(ConsoleCard::BPADDR, 0x02345);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_READ);
    CHECK_EQ(p.run(4), 1u);
    CHECK_EQ(p.bus().peek(0x2345), 0x42);             // the instruction finished
    CHECK_EQ(p.reg(ConsoleCard::LDATA), 0x41);
    CHECK_EQ(p.reg(ConsoleCard::LSTAT), ConsoleCard::L_RWB);
    CHECK_EQ(p.card->lights().data[0], 1.0f);         // and the lights show $41, not $42
}

TEST(a_breakpoint_can_pull_nmi_instead)
{
    Panel p;
    REQUIRE(p.ok());
    p.boot({0x8D, 0x45, 0x23,       // STA $2345
            0x4C, 0x00, 0xC8,       // JMP CODE
            0xE6, 0x10,             // NMI: INC $10
            0x40},                  //      RTI
           CODE + 6);
    p.set20(ConsoleCard::BPADDR, 0x02345);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_WRITE | ConsoleCard::BP_NMI);
    CHECK_EQ(p.run(30), 30u);                         // never halts
    CHECK(p.bus().peek(0x0010) >= 5);                 // once a lap: 4 instructions a lap with the handler
    CHECK_EQ(p.reg(ConsoleCard::STATUS), ConsoleCard::HIT);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), 0x02345u);
}

TEST(start_resets_the_machine_and_keeps_the_breakpoint)
{
    Panel p;
    REQUIRE(p.ok());
    p.boot(LOOP);
    p.set(ConsoleCard::IEN, 0x01);
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT);
    p.set20(ConsoleCard::BPADDR, CODE_PHYS + 1);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_FETCH);
    CHECK_EQ(p.run(4), 0u);
    p.card->press_start();
    CHECK(!p.card->halted());
    CHECK_EQ(p.reg(ConsoleCard::CTRL), 0x00);
    CHECK_EQ(p.reg(ConsoleCard::IEN), 0x00);
    CHECK(p.card->take_start());
    CHECK(!p.card->take_start());                     // once per press
    p.card->press_start();
    CHECK_EQ(p.run(4), 2u);                           // an INX, the reset, an INX, the breakpoint
    CHECK_EQ(p.pc(), CODE + 1);

    p.set(ConsoleCard::CTRL, ConsoleCard::LOCK);      // locked: START does nothing
    p.card->press_start();
    CHECK(!p.card->take_start());
}

TEST(lights_glow_with_the_bus_and_freeze_when_halted)
{
    Panel p;
    REQUIRE(p.ok());
    p.boot({0x4C, 0x00, 0xC8});                       // JMP CODE: 3 cycles, all at $FC80x
    p.run(10);
    CHECK_EQ(p.card->lights().addr[19], 0.0f);        // off: nothing accumulated
    p.card->set_lights(true);
    p.run(300);
    ConsoleCard::Lights l = p.card->lights();
    for (unsigned i = 14; i < 20; ++i)
        CHECK_EQ(l.addr[i], 1.0f);                    // A14-A19: $FC800-$FC802
    CHECK_EQ(l.addr[11], 1.0f);
    CHECK_EQ(l.addr[12], 0.0f);
    CHECK(l.addr[0] > 0.3f && l.addr[0] < 0.36f);     // $FC801: one cycle in three
    CHECK(l.sync > 0.3f && l.sync < 0.36f);           // the opcode fetch
    CHECK_EQ(l.rwb, 1.0f);                            // nothing but reads
    CHECK_EQ(l.vpb, 0.0f);
    CHECK_EQ(l.rdy, 0.0f);

    p.set(ConsoleCard::DISPLAY, 0x81);
    p.set(ConsoleCard::CTRL, ConsoleCard::SHOW_DISPLAY);
    p.run(30);
    l = p.card->lights();
    CHECK_EQ(l.data[7], 1.0f);
    CHECK_EQ(l.data[0], 1.0f);
    CHECK_EQ(l.data[1], 0.0f);
    p.set(ConsoleCard::CTRL, 0x00);

    p.card->set_halt_switch(true);
    p.run(1);
    l = p.card->lights();
    CHECK_EQ(l.addr[0] + l.addr[1], 1.0f);            // one address, not a blur: $FC801 or $FC802
    CHECK_EQ(l.rdy, 1.0f);                            // held
}

TEST(the_breakpoint_and_the_lights_see_dma_cycles)
{
    std::string error;
    auto m = Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n"
                            "dma 400-47F space=io name=dma irq\nconsole 700-77F space=io name=console irq\n",
                            "panel_dma.machine", {}, error);
    REQUIRE(m != nullptr);
    ConsoleCard *card = m->find<ConsoleCard>();
    Decoder &bus = m->bus();
    auto copy = [&bus] { // channel 3: 16 bytes, $01000 to $02000, then a CPU cycle lets it run
        const uint8_t regs[] = {0x00, 0x10, 0x00, 0x00, 16, 0, DmaController::MEM_TO_MEM, 0, 0x00, 0x20, 0x00};
        bus.poke(0xC47E, DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE); // channel 3's block, $C430
        for (uint16_t i = 0; i < sizeof regs; ++i)
            bus.poke(static_cast<uint16_t>(0xC430 + i), regs[i]);
        bus.poke(0xC437, DmaController::ENABLE | DmaController::REQ);
        bus.read(0x0000);
    };
    bus.reset();
    for (uint32_t i = 0; i < 16; ++i)
        bus.write_physical(0x1000 + i, static_cast<uint8_t>(0xA0 + i));

    card->set_lights(true);
    card->lights();
    copy();
    const ConsoleCard::Lights l = card->lights();
    CHECK(l.addr[13] > 0.4f);                         // the writes to $020xx: half the copy's cycles
    CHECK(l.addr[12] > 0.4f);                         // the reads from $010xx
    CHECK(l.rwb > 0.4f && l.rwb < 0.6f);

    bus.poke(0xC708, 0x05);                           // BPADDR $02005: a write breakpoint
    bus.poke(0xC709, 0x20);
    bus.poke(0xC70A, 0x00);
    bus.poke(0xC70B, ConsoleCard::BP_ENABLE | ConsoleCard::BP_WRITE);
    copy();
    CHECK(card->halted());                            // the CPU stops after this instruction
    CHECK_EQ(bus.peek(0xC70C) & ConsoleCard::HIT, ConsoleCard::HIT);
    CHECK_EQ(bus.peek(0xC710) | bus.peek(0xC711) << 8 | bus.peek(0xC712) << 16, 0x02005);
    CHECK_EQ(bus.peek(0xC713), 0xA5);
    CHECK_EQ(bus.peek(0xC714), ConsoleCard::L_BE);    // a write, with BE low
}

TEST(the_lights_count_the_cycle_taking_the_bus)
{
    Panel p;
    REQUIRE(p.ok());
    DmaController dma;
    struct Requester : Device // holds its request for good
    {
        size_t size() const override { return 4; }
        uint8_t read(uint32_t) override { return 0; }
        uint8_t peek(uint32_t) const override { return 0; }
        void write(uint32_t, uint8_t) override {}
        bool drq() const override { return true; }
        uint8_t dack_read(bool) override { return 0x5A; }
    } card;
    Decoder &bus = p.bus();
    REQUIRE(bus.map({bus_address(Space::Io, 0x400), bus_address(Space::Io, 0x47F), &dma, DmaController::MODULE}));
    REQUIRE(bus.map({bus_address(Space::Io, 0x500), bus_address(Space::Io, 0x503), &card, 0x5, false, 0,
                     Dreq::Wired}));
    dma.attach(&bus);
    bus.set_master(&dma);
    p.boot(LOOP);
    // channel 0: single, card (module 5) to $F0000, the whole 64K
    const uint8_t regs[] = {0x00, 0x00, 0x0F, 0x00, 0x00, 0x00, DmaController::SINGLE | DmaController::TO_MEMORY};
    bus.poke(0xC47E, DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE); // channel 0's block, $C400
    for (uint16_t i = 0; i < sizeof regs; ++i)
        bus.poke(static_cast<uint16_t>(0xC400 + i), regs[i]);
    bus.poke(0xC40C, 0x05); // CARD: the requester's module
    bus.poke(0xC407, DmaController::ENABLE);

    p.card->set_lights(true);
    p.card->lights();
    const uint64_t start = p.cpu->cycles();
    p.run(400);
    const ConsoleCard::Lights l = p.card->lights();
    CHECK_EQ(l.cycles, p.cpu->cycles() - start);     // every cycle lit once: taking the bus, the poll, the byte,
                                                      // the CPU's
    CHECK(l.rdy > 0.74f && l.rdy < 0.76f);            // RDY low for three of each four
    CHECK_EQ(bus.peek_physical(0xF0000), 0x5A);       // and the bytes went
}

TEST(bus_reset_clears_ctrl_ien_and_isr_and_keeps_the_breakpoint)
{
    Panel p;
    REQUIRE(p.ok());
    p.set(ConsoleCard::IEN, 0x01);
    p.card->press(ConsoleCard::LOAD_ADRS);
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT | ConsoleCard::LOCK);
    p.set20(ConsoleCard::BPADDR, CODE_PHYS);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_FETCH);
    REQUIRE(p.card->irq());
    p.card->bus_reset();                              // Ctrl-Reset, entering Apple II mode
    CHECK(!p.card->irq());
    CHECK_EQ(p.reg(ConsoleCard::IEN), 0x00);
    CHECK_EQ(p.reg(ConsoleCard::CTRL), 0x00);
    CHECK(!p.card->halted());
    CHECK_EQ(p.reg20(ConsoleCard::BPADDR), CODE_PHYS);
}

TEST(a_breakpoint_matches_only_with_a20_to_a23_0)
{
    // The flash at $F00000 shares A0-A19 with RAM: BPADDR, 20 bits, is the RAM's address alone.
    Panel p("rom 00000-FFFFF space=flash -\n");
    REQUIRE(p.ok());
    p.boot({0xA9, 0xC1,             // LDA #ROM|RO|1
            0x8D, 0x81, 0xC6,       // STA $C681    W1: flash block 1, $F04000
            0xAD, 0x23, 0x41,       // LDA $4123    a read at $F04123: no match
            0xA9, 0x01,             // LDA #1
            0x8D, 0x81, 0xC6,       // STA $C681    W1: RAM block 1
            0xAD, 0x23, 0x41,       // LDA $4123    a read at $04123: the match
            0xE8,                   // INX
            0x4C, 0x10, 0xC8});     // JMP *-1
    p.set20(ConsoleCard::BPADDR, 0x04123);
    p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_READ);
    CHECK_EQ(p.run(20), 6u);                          // it stops after the second LDA only
    CHECK_EQ(p.pc(), CODE + 0x10);
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), 0x04123u);
    CHECK_EQ(p.reg(ConsoleCard::LDATA), 0x00);        // RAM's byte, not the erased flash's $FF
    p.card->press(ConsoleCard::CONT);

    // The lights and LADDR show A0-A19 of a flash cycle.
    p.boot({0xA9, 0xC1, 0x8D, 0x81, 0xC6, 0xAD, 0x23, 0x41, 0xDB}); // ... LDA $4123, STP
    p.set(ConsoleCard::BPCTRL, 0);
    CHECK_EQ(p.run(3), 3u);                           // its last cycle the read at $F04123
    CHECK_EQ(p.bus().last_access().physical, 0xF04123u);
    p.card->set_halt_switch(true);
    CHECK_EQ(p.run(1), 0u);                           // halted: the lights latch the last cycle
    CHECK_EQ(p.reg20(ConsoleCard::LADDR), 0x04123u);
}

// ---- revision 2, the OO-2's (M5): 24 bits, TOPRAM, and EXAM and DEP by the CPU card's external grant ---------

namespace
{
    constexpr uint32_t DMA2 = 0xF88000;
    constexpr uint32_t USB2 = 0xF8B000;

    /// What the grant observer and the DMA observer saw, in order: an external grant's cycles by kind
    /// (BusCycle::MASTER_*), a DMA cycle as 'D'.
    struct Seen : CycleObserver
    {
        struct Row
        {
            char kind;
            uint64_t cycle;
            uint32_t physical;
            uint8_t module;
            uint8_t data;
            bool write;
            bool topram;
        };
        const Decoder *bus{nullptr};
        std::vector<Row> rows;
        void on_cycle(const BusCycle &c) override
        {
            const Access &a = bus->last_access();
            rows.push_back(Row{c.master ? static_cast<char>('0' + c.master) : 'D', c.cycle, a.physical, a.module,
                               c.data, c.write, a.topram});
        }
        std::string kinds() const
        {
            std::string k;
            for (const Row &r : rows)
                k += r.kind;
            return k;
        }
    };

    /// An OO-2 with the Console card's revision 2 and no CPU: its bus driven by hand, as a 65816's cycles.
    struct Panel2
    {
        Panel2()
        {
            std::string error;
            machine = Machine::build("cpu w65c816s\nnorthbridge oo2\nclock master hz=6300000000/22\n"
                                     "clock osc ticks=20\nclock cpu ticks=28\nclock apple ticks=280 long=320/65\n"
                                     "ram 000000-1FFFFF name=ram0\nram E00000-FFFFFF name=ram7 topram\n"
                                     "dma 8000-807F space=io name=dma irq rev=4\n"
                                     "usb B000-B07F space=io name=usb irq rev=2\n"
                                     "console E000-E07F space=io name=console irq rev=2\n",
                                     "panel2.machine", {}, error);
            if (!machine)
            {
                std::printf("  %s\n", error.c_str());
                return;
            }
            card = machine->find<ConsoleCard>();
            bus().reset();
            seen.bus = &bus();
            bus().set_grant_observer(&seen);
        }
        bool ok() const { return card != nullptr; }
        Decoder &bus() { return machine->bus(); }
        /// Through the card's SPI header (the remote panel).
        void set(uint8_t r, uint8_t v) { card->write(r, v); }
        void set24(uint8_t r, uint32_t v)
        {
            for (uint8_t i = 0; i < 3; ++i)
                set(static_cast<uint8_t>(r + i), static_cast<uint8_t>(v >> (8 * i)));
        }
        uint32_t reg24(uint8_t r) const
        {
            return card->peek(r) | static_cast<uint32_t>(card->peek(static_cast<uint8_t>(r + 1))) << 8 |
                   static_cast<uint32_t>(card->peek(static_cast<uint8_t>(r + 2))) << 16;
        }
        /// An EXAM (or DEP) at `addr`, as the remote presses it.
        void press_at(uint32_t addr, uint8_t key)
        {
            set24(ConsoleCard::PADDR, addr);
            set(ConsoleCard::KEYS, key);
        }
        /// Bus cycles one 65816 cycle took, with `status` its pins.
        uint64_t read_cycles(uint32_t addr, uint8_t status = BusCycle::STATUS_VDA)
        {
            const uint64_t t0 = bus().now();
            bus().read_cycle(addr, status);
            return bus().now() - t0;
        }
        uint64_t write_cycles(uint32_t addr, uint8_t data, uint8_t status = BusCycle::STATUS_VDA)
        {
            const uint64_t t0 = bus().now();
            bus().write_cycle(addr, data, status);
            return bus().now() - t0;
        }

        std::unique_ptr<Machine> machine;
        ConsoleCard *card{nullptr};
        Seen seen;
    };
} // namespace

TEST(revision_2s_registers_are_24_bits)
{
    Panel2 p;
    REQUIRE(p.ok());
    CHECK_EQ(p.card->peek(ConsoleCard::ID_REG), 0xE2);
    p.card->set_switches(0xABCDEF);
    CHECK_EQ(p.reg24(ConsoleCard::SWR), 0xABCDEFu);
    p.set24(ConsoleCard::PADDR, 0xF01234);
    CHECK_EQ(p.reg24(ConsoleCard::PADDR), 0xF01234u);
    p.set24(ConsoleCard::BPADDR, 0xFF8000);
    CHECK_EQ(p.reg24(ConsoleCard::BPADDR), 0xFF8000u);
    p.set(ConsoleCard::CTRL, 0xFF);
    CHECK_EQ(p.card->peek(ConsoleCard::CTRL), ConsoleCard::CTRL_HALT | ConsoleCard::LOCK |
                                                  ConsoleCard::SHOW_DISPLAY | ConsoleCard::CTRL_TOPRAM);
    p.set(ConsoleCard::BPCTRL, 0xFF);
    CHECK_EQ(p.card->peek(ConsoleCard::BPCTRL), 0x3F);
    p.card->bus_reset(); // CTRL goes to 0, its TOPRAM too; BPADDR, BPCTRL and PADDR stay
    CHECK_EQ(p.card->peek(ConsoleCard::CTRL), 0x00);
    CHECK_EQ(p.card->peek(ConsoleCard::BPCTRL), 0x3F);
    CHECK_EQ(p.reg24(ConsoleCard::PADDR), 0xF01234u);
    // The OO-1's card keeps its 20 bits and has no TOPRAM bits.
    Panel one;
    REQUIRE(one.ok());
    CHECK_EQ(one.reg(ConsoleCard::ID_REG), 0xE1);
    one.set(ConsoleCard::CTRL, 0xFF);
    CHECK_EQ(one.reg(ConsoleCard::CTRL), ConsoleCard::CTRL_HALT | ConsoleCard::LOCK | ConsoleCard::SHOW_DISPLAY);
    one.set(ConsoleCard::BPCTRL, 0xFF);
    CHECK_EQ(one.reg(ConsoleCard::BPCTRL), 0x1F);
    one.set20(ConsoleCard::PADDR, 0xF01234);
    CHECK_EQ(one.reg20(ConsoleCard::PADDR), 0x01234u);
}

TEST(revision_2s_exam_and_dep_while_halted_take_no_time)
{
    // Halted, time stands still (oo-2's plan, batch 6's point 10): the grant, the take, the cycle and the idle
    // cycle go to the trace at one cycle number, and the bus's time doesn't move.
    Panel2 p;
    REQUIRE(p.ok());
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT);
    REQUIRE(p.card->halted());
    const uint64_t t0 = p.bus().now();
    p.card->set_switches(0x5A);
    p.press_at(0x123456, ConsoleCard::DEP); // 24 bits: past the OO-1's 20
    CHECK_EQ(p.bus().now(), t0);
    CHECK_EQ(p.bus().peek_physical(0x123456), 0x5A);
    CHECK_EQ(p.bus().external_grants(), 1u);
    CHECK(!p.bus().external_held());
    REQUIRE(p.seen.kinds() == std::string("1234"));
    for (const Seen::Row &r : p.seen.rows)
        CHECK_EQ(r.cycle, t0);
    CHECK_EQ(p.seen.rows[0].module, 0xE); // the grant: PS0-PS3 $E
    CHECK_EQ(p.seen.rows[1].module, 0xE); // the take: its own ID
    CHECK_EQ(p.seen.rows[2].physical, 0x123456u);
    CHECK_EQ(p.seen.rows[2].module, 0xE); // a memory cycle: the master's ID
    CHECK(p.seen.rows[2].write);
    CHECK_EQ(p.seen.rows[3].module, 0xF); // the idle cycle: nothing selected
    p.set(ConsoleCard::KEYS, ConsoleCard::EXAM);
    CHECK_EQ(p.card->exam(), 0x5A);
    p.set(ConsoleCard::KEYS, ConsoleCard::EXAM); // again: the next address
    CHECK_EQ(p.reg24(ConsoleCard::PADDR), 0x123457u);

    // An I/O cycle at $F8xxxx: a card's register, with its read side effect (the USB card's pad latch).
    UsbCard *usb = p.machine->find<UsbCard>();
    REQUIRE(usb != nullptr);
    usb->connect_pad(0);
    usb->set_pad(0, UsbCard::PAD_START | UsbCard::PAD_UP);
    CHECK_EQ(usb->peek(UsbCard::PAD0 + 1), 0x00); // not yet latched
    p.seen.rows.clear();
    p.press_at(USB2 + UsbCard::PAD0, ConsoleCard::EXAM);
    CHECK_EQ(p.card->exam(), 0x01);
    CHECK_EQ(usb->peek(UsbCard::PAD0 + 1), 0x08); // the EXAM latched it
    REQUIRE(p.seen.rows.size() == 4u);
    CHECK_EQ(p.seen.rows[2].module, 0xB); // PS0-PS3 from A12-A15
    p.press_at(USB2 + UsbCard::ID_REG, ConsoleCard::EXAM);
    CHECK_EQ(p.card->exam(), 0xB2);
    // The CPU card's own registers and its flash answer no backplane cycle.
    for (const uint32_t at : {0xF8D07Fu, DMA2 + 0x7F, 0xFF0000u, 0xF90000u})
    {
        p.press_at(at, ConsoleCard::EXAM);
        CHECK_EQ(p.card->exam(), 0xFF);
    }
    CHECK_EQ(p.bus().now(), t0);

    // CTRL's TOPRAM: the RAM under the top megabyte, which nothing else answers there.
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT | ConsoleCard::CTRL_TOPRAM);
    p.card->set_switches(0xC3);
    p.press_at(0xF00010, ConsoleCard::DEP);
    CHECK_EQ(p.bus().peek_physical(0xF00010, true), 0xC3);
    CHECK_EQ(p.bus().peek_physical(0xF00010), 0xFF); // the aperture: no video card here
    p.seen.rows.clear();
    p.press_at(0xF00010, ConsoleCard::EXAM);
    CHECK_EQ(p.card->exam(), 0xC3);
    REQUIRE(p.seen.rows.size() == 4u);
    CHECK(p.seen.rows[2].topram);
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT); // without it: the aperture
    p.press_at(0xF00010, ConsoleCard::EXAM);
    CHECK_EQ(p.card->exam(), 0xFF);
}

TEST(revision_2s_grant_waits_out_the_cpus_lock)
{
    // Running, an EXAM waits for the arbiter: the next cycle boundary outside the CPU's lock (MLB).
    Panel2 p;
    REQUIRE(p.ok());
    p.bus().write_physical(0x010000, 0x77);
    p.press_at(0x010000, ConsoleCard::EXAM);
    CHECK(p.card->bus_request());
    CHECK_EQ(p.bus().external_grants(), 0u); // not halted: no grant until a cycle boundary
    // A read-modify-write's cycles hold MLB: no grant in them.
    CHECK_EQ(p.read_cycles(0x010100, BusCycle::STATUS_VDA | BusCycle::STATUS_MLB), 1u);
    CHECK_EQ(p.write_cycles(0x010100, 0, BusCycle::STATUS_VDA | BusCycle::STATUS_MLB), 1u);
    p.bus().idle(); // the modify cycle: the lock still held from the cycle before
    CHECK_EQ(p.bus().external_grants(), 0u);
    // The next cycle without it: the grant, the take, the EXAM's read and the idle cycle come first, held as
    // wait states, then the CPU's read.
    const uint64_t t0 = p.bus().now();
    CHECK_EQ(p.read_cycles(0x010100), 5u);
    CHECK_EQ(p.bus().wait_states(), 4u);
    CHECK_EQ(p.bus().external_grants(), 1u);
    CHECK_EQ(p.card->exam(), 0x77);
    CHECK(!p.card->bus_request());
    REQUIRE(p.seen.kinds() == std::string("1234"));
    for (size_t i = 0; i < p.seen.rows.size(); ++i)
        CHECK_EQ(p.seen.rows[i].cycle, t0 + 1 + i); // each a cycle of its own, in time
    CHECK_EQ(p.read_cycles(0x010100), 1u);          // and no more
}

TEST(console_card_sees_the_same_grant_cycle_with_the_trace_off)
{
    // (R140-1) The Session gives the bus a grant observer only while its trace records or a caller watches. The
    // grant's cycles must leave the card's view the same either way: an EXAM granted on the CPU's idle cycle, the
    // card then told of that idle cycle as the CPU's observer tells it, shows the same LADDR, lights and breakpoint
    // with no grant observer as with one. The breakpoint is on the CPU's access just before: an idle cycle that read
    // it again would pull an NMI.
    struct View
    {
        uint32_t laddr;
        ConsoleCard::Lights lights;
        bool nmi;
    };
    const auto view = [](bool watched) {
        Panel2 p;
        View v{};
        if (!p.ok())
            return v;
        if (!watched)
            p.bus().set_grant_observer(nullptr); // the trace off, no caller
        p.bus().write_physical(0x010000, 0x77);
        p.set24(ConsoleCard::BPADDR, 0x010100);
        p.set(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_READ | ConsoleCard::BP_NMI);
        p.card->set_lights(true);
        p.read_cycles(0x010100); // the CPU's read, told to the card
        p.card->on_cycle(BusCycle{p.bus().now(), 0x0100, p.bus().peek_physical(0x010100), false, false, false});
        (void)p.card->take_nmi(); // that read's own match
        (void)p.card->lights();
        p.press_at(0x010000, ConsoleCard::EXAM);
        p.bus().idle(); // the grant comes on the idle cycle; then the card sees the idle cycle
        BusCycle idle{p.bus().now(), 0x0100, 0, false, false, false};
        p.card->on_cycle(idle);
        v.nmi = p.card->take_nmi();
        v.lights = p.card->lights();
        v.laddr = p.reg24(ConsoleCard::LADDR);
        CHECK_EQ(p.bus().external_grants(), 1u);
        CHECK_EQ(p.card->exam(), 0x77);
        return v;
    };
    const View on = view(true), off = view(false);
    CHECK_EQ(off.nmi, on.nmi);
    CHECK_EQ(off.laddr, on.laddr);
    CHECK_EQ(off.lights.cycles, on.lights.cycles);
    for (size_t i = 0; i < on.lights.addr.size(); ++i)
        CHECK(off.lights.addr[i] == on.lights.addr[i]);
    for (size_t i = 0; i < on.lights.addr_top.size(); ++i)
        CHECK(off.lights.addr_top[i] == on.lights.addr_top[i]);
    CHECK(off.lights.topram == on.lights.topram);
}

TEST(revision_2s_grant_comes_outside_a_dma_take_and_holds_dma_off)
{
    // A DMA copy and an EXAM both waiting at one boundary: the arbiter grants outside the take, and the
    // controller starts none from the grant until the card lets RDY go, so no DMA cycle falls inside the grant.
    Panel2 p;
    REQUIRE(p.ok());
    p.bus().set_dma_observer(&p.seen);
    auto dma = [&](uint32_t offset, uint32_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i)
            p.write_cycles(DMA2 + offset + i, static_cast<uint8_t>(value >> (8 * i)));
    };
    const uint32_t c3 = 3 * DmaController::BLOCK_SIZE;
    dma(c3 + DmaController::ADDR, 0x010000, 3);
    dma(c3 + DmaController::DEST, 0x011000, 3);
    dma(c3 + DmaController::COUNT, 16, 2);
    dma(c3 + DmaController::MODE, DmaController::MEM_TO_MEM | DmaController::BLOCK, 1);
    dma(c3 + DmaController::CARD, DmaController::CARD_NONE, 1);
    dma(DmaController::CONTROL, 0x71, 1);
    dma(c3 + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ, 1);
    p.press_at(0x010000, ConsoleCard::EXAM);
    p.seen.rows.clear();
    p.read_cycles(0x012000); // the boundary: the grant first, then the copy
    const std::string k = p.seen.kinds();
    CHECK_EQ(k.substr(0, 4), std::string("1234"));
    CHECK_EQ(k.size(), 4u + 32u); // the copy's 16 reads and 16 writes after the idle cycle, none inside
    CHECK_EQ(k.find('D'), 4u);
    CHECK_EQ(p.bus().external_grants(), 1u);
}

TEST(revision_2s_breakpoint_sees_topram)
{
    // BPCTRL's TOPRAM: the breakpoint matches a cycle with /TOPRAM low (DMA's DSPACE RAM bit), and only that;
    // LSTAT says so, and LADDR has all 24 bits.
    for (const bool want : {true, false})
    {
        Panel2 p;
        REQUIRE(p.ok());
        p.set24(ConsoleCard::BPADDR, 0xF00004);
        p.set(ConsoleCard::BPCTRL, static_cast<uint8_t>(ConsoleCard::BP_ENABLE | ConsoleCard::BP_WRITE |
                                                        (want ? ConsoleCard::BP_TOPRAM : 0)));
        auto dma = [&](uint32_t offset, uint32_t value, unsigned bytes) {
            for (unsigned i = 0; i < bytes; ++i)
                p.write_cycles(DMA2 + offset + i, static_cast<uint8_t>(value >> (8 * i)));
        };
        const uint32_t c3 = 3 * DmaController::BLOCK_SIZE;
        dma(c3 + DmaController::ADDR, 0x010000, 3);
        dma(c3 + DmaController::DEST, 0xF00000, 3);
        dma(c3 + DmaController::DSPACE, 0x01, 1); // the RAM bit: /TOPRAM
        dma(c3 + DmaController::COUNT, 8, 2);
        dma(c3 + DmaController::MODE, DmaController::MEM_TO_MEM | DmaController::BLOCK, 1);
        dma(c3 + DmaController::CARD, DmaController::CARD_NONE, 1);
        dma(DmaController::CONTROL, 0x71, 1);
        dma(c3 + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ, 1);
        p.read_cycles(0x012000);
        CHECK_EQ((p.card->peek(ConsoleCard::STATUS) & ConsoleCard::HIT) != 0, want);
        if (want)
        {
            CHECK_EQ(p.reg24(ConsoleCard::LADDR), 0xF00004u);
            CHECK_EQ(p.card->peek(ConsoleCard::LSTAT) & (ConsoleCard::L_TOPRAM | ConsoleCard::L_BE),
                     ConsoleCard::L_TOPRAM | ConsoleCard::L_BE);
        }
    }
}

TEST(revision_2s_topram_lamp)
{
    // The TOPRAM lamp (Lights::topram): halted, whether the cycle shown had /TOPRAM low (an EXAM with CTRL's TOPRAM);
    // running, the share of cycles that had it (a DMA copy into the RAM under the top megabyte).
    Panel2 p;
    REQUIRE(p.ok());
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT | ConsoleCard::CTRL_TOPRAM);
    p.press_at(0xF00010, ConsoleCard::EXAM);
    ConsoleCard::Lights l = p.card->lights();
    CHECK_EQ(l.topram, 1.0f);
    CHECK_EQ(l.addr_top[3], 1.0f);
    p.set(ConsoleCard::CTRL, ConsoleCard::CTRL_HALT); // the aperture: no /TOPRAM
    p.press_at(0xF00010, ConsoleCard::EXAM);
    CHECK_EQ(p.card->lights().topram, 0.0f);

    for (const bool ram : {true, false})
    {
        Panel2 q;
        REQUIRE(q.ok());
        q.card->set_lights(true);
        auto dma = [&](uint32_t offset, uint32_t value, unsigned bytes) {
            for (unsigned i = 0; i < bytes; ++i)
                q.write_cycles(DMA2 + offset + i, static_cast<uint8_t>(value >> (8 * i)));
        };
        const uint32_t c3 = 3 * DmaController::BLOCK_SIZE;
        dma(c3 + DmaController::ADDR, 0x010000, 3);
        dma(c3 + DmaController::DEST, 0xF00000, 3);
        dma(c3 + DmaController::DSPACE, ram ? 0x01 : 0x00, 1); // the RAM bit: /TOPRAM
        dma(c3 + DmaController::COUNT, 8, 2);
        dma(c3 + DmaController::MODE, DmaController::MEM_TO_MEM | DmaController::BLOCK, 1);
        dma(c3 + DmaController::CARD, DmaController::CARD_NONE, 1);
        dma(DmaController::CONTROL, 0x71, 1);
        q.card->lights(); // the setup's cycles gone
        dma(c3 + DmaController::CTRL, DmaController::ENABLE | DmaController::REQ, 1);
        q.read_cycles(0x012000);
        l = q.card->lights();
        if (ram)
        {
            CHECK(l.topram > 0.0f); // the copy's 8 writes, among the reads and the CPU's cycles
            CHECK(l.topram < 1.0f);
        }
        else
            CHECK_EQ(l.topram, 0.0f);
    }
}

TEST(revision_2s_machine_line)
{
    std::string error;
    CHECK(Machine::build("cpu w65c02s\nconsole 700-77F space=io rev=2\n", "c.machine", {}, error) == nullptr);
    CHECK(error.find("console rev=2: wants 'cpu w65c816s'") != std::string::npos);
    CHECK(Machine::build("cpu w65c816s\nconsole 700-77F space=io rev=3\n", "c.machine", {}, error) == nullptr);
    CHECK(error.find("rev= wants 1 or 2") != std::string::npos);
}

int main()
{
    return run_all();
}
