#pragma once

/**
 * @file console_card.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The backplane's Console card (module ID E): the PDP-11 style front panel.
 * @version 0.4.0
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md ("Front Panel", "Console registers") is the spec. Not to be
 * confused with Console (console.h), the host's keyboard and screen.
 * Registers at $C700:
 *
 *   $00-$02 SWR  $03 PANEL  $04 KEYS  $05 DISPLAY  $06 CTRL
 *   $08-$0A BPADDR  $0B BPCTRL  $0C STATUS
 *   $10-$12 LADDR  $13 LDATA  $14 LSTAT  $15-$17 PADDR  $18 IEN  $19 ISR  $7F ID
 *
 * Three ways in, as on the board:
 *
 * - The CPU bus: read() and write(), for programs.
 * - The SPI header: peek() and write() too, which is what the ESP32 (and the
 *   WebUI) uses. KEYS written here presses keys even when LOCK is set:
 *   that is the remote panel, not the panel.
 * - The panel itself: set_switches(), set_halt_switch(), set_bus_cycle_switch(),
 *   set_lock_switch() and press(). These are switches, not registers, and
 *   LOCK (CTRL bit 2, or the keyswitch) makes the card ignore them.
 *
 * Its CPLD watches every bus cycle (it is a CycleObserver: the CPU's, and
 * the DMA controller's through the decoder, with BE in LSTAT), so the
 * breakpoint comparator and the latched cycle are exact to the cycle, and
 * the lights accumulate how often each line was high (set_lights()).
 *
 * BPCTRL's match bits are disjoint: bit 1 an opcode fetch (SYNC high), bit 2
 * any other read, bit 3 a write.
 *
 * The emulator runs whole instructions, so a halt is between instructions:
 *
 * - A fetch breakpoint that halts is checked before the instruction
 *   (may_run()), so the CPU stops with PC on it, as RDY at the SYNC cycle
 *   does on the board.
 * - A read or write breakpoint latches its exact cycle (LADDR, LDATA,
 *   LSTAT), but the CPU stops after that instruction; on the board RDY
 *   holds the cycle itself.
 * - S BUS CYCLE is readable in PANEL, but CONT still runs one instruction.
 * - CONT on a CPU waiting in WAI lets it wait for its interrupt and stops on
 *   the instruction after; the Session's run loop does that (step_wait_).
 * - Time stands still while halted, so EXAM and DEP take no bus cycle.
 *
 * On the 24-bit bus (hw/design.md, "The Console card on the 24-bit bus") its
 * registers stay 20 bits. EXAM and DEP reach A0-A19 with A20-A23 0, as the
 * bus carries it (Decoder::peek_bus()): bank 8 is the RAM's even while the
 * CPU card sends the CPU's bank 8 to the video aperture. The breakpoint
 * matches a cycle only with A20-A23 0, and LADDR and the lights show A0-A19.
 *
 * CONT while halted clears a breakpoint halt and CTRL's HALT; if the HALT
 * switch is still down it runs one instruction, else the CPU runs on. The
 * STATUS hit bit stays until a 1 is written to it. START (press_start())
 * is the hard reset through the north bridge: the run loop does it
 * (take_start()), and the card clears CTRL, IEN, ISR and any halt but its
 * own switch. The breakpoint stays armed, so a boot address can be caught.
 * Any other /RESET (Ctrl-Reset, entering Apple II mode) does the same to
 * the card (bus_reset()).
 *
 * Not modelled yet: Apple mode (AMODE, hiding the registers), and a BE lamp.
 *
 * Revision 2, the OO-2's (`console ... rev=2`; oo-2's hw/design.md, "Front Panel", "Taking the bus: the CPU card's
 * grant" and "Console registers"), at the OO-2's block ($F8E000), ID $E2:
 *
 * - SWR, BPADDR, LADDR and PADDR are 24 bits, and the comparator and the latch take A0-A23 as the bus carries them
 *   (Decoder::last_access(), physical_long() for a fetch breakpoint: may_run_long()).
 * - CTRL's bit 4 TOPRAM: EXAM and DEP drive /TOPRAM, so $F00000-$FFFFFF is the RAM under the top megabyte.
 *   BPCTRL's bit 5 TOPRAM: the breakpoint matches only cycles with /TOPRAM low (0: only those with it high), and
 *   LSTAT's bit 5 says the latched cycle had it low.
 * - EXAM and DEP take the bus through the CPU card's arbiter (an ExternalMaster): the card asks by RDY, and each
 *   is one cycle at a 24-bit physical address, routed as the backplane carries it (Oo2Bridge::external_route(): the
 *   RAM, the aperture, an I/O cycle at $F8xxxx with a register's read side effects, $FF from the CPU card's own),
 *   between the grant and the card's idle cycle (Decoder::grant_external()). While halted, time stands still: the
 *   grant is untimed, its cycles in the trace only (batch 6's point 10). While the CPU runs, an EXAM or DEP
 *   (pressed, or KEYS written, by the remote or a program) waits for the arbiter's grant at the next cycle boundary
 *   outside a DMA take and the CPU's lock, and takes its cycles from the CPU, as a DMA take does; the OO-1's card
 *   ignores them then, as the PDP-11 does (an open point for oo-2: its text says "only while halted"). exam() and
 *   deposit() give the last one's byte. The lamps keep A0-A19 (Lights::addr), with A20-A23 in Lights::addr_top,
 *   and the TOPRAM lamp in Lights::topram (0.3.0): the share of cycles with /TOPRAM low, or, halted, whether the
 *   cycle shown had it (LSTAT's bit 5).
 */

#include <array>
#include <cstdint>
#include <vector>

#include "bus_cycle.h"
#include "decoder.h"
#include "device.h"

namespace ooe::emu
{
    class ConsoleCard : public Device, public CycleObserver, public ExternalMaster
    {
    public:
        static constexpr uint8_t MODULE = 0xE;
        static constexpr uint8_t ID = MODULE << 4 | 1; ///< +$7F: type (module ID) and revision; the OO-1's
        static constexpr uint8_t ID_V2 = MODULE << 4 | 2; ///< the OO-2's: 24 bits, TOPRAM, the grant

        /// `revision` 1 (the OO-1's) or 2 (the OO-2's).
        explicit ConsoleCard(unsigned revision = 1)
            : rev2_(revision == 2), addr_mask_(revision == 2 ? PHYSICAL_SPACE - 1 : ADDRESS_20)
        {
        }
        unsigned revision() const { return rev2_ ? 2 : 1; }

        enum Reg : uint8_t
        {
            SWR = 0x00,
            PANEL = 0x03,
            KEYS = 0x04,
            DISPLAY = 0x05,
            CTRL = 0x06,
            BPADDR = 0x08,
            BPCTRL = 0x0B,
            STATUS = 0x0C,
            LADDR = 0x10,
            LDATA = 0x13,
            LSTAT = 0x14,
            PADDR = 0x15,
            IEN = 0x18,
            ISR = 0x19,
            ID_REG = 0x7F,
        };
        // PANEL
        static constexpr uint8_t HALT_SWITCH = 0x01, BUS_CYCLE = 0x02;
        // KEYS
        static constexpr uint8_t LOAD_ADRS = 0x01, EXAM = 0x02, DEP = 0x04, CONT = 0x08;
        // CTRL
        static constexpr uint8_t CTRL_HALT = 0x01, LOCK = 0x04, SHOW_DISPLAY = 0x08;
        static constexpr uint8_t CTRL_TOPRAM = 0x10; ///< revision 2: EXAM and DEP drive /TOPRAM
        // BPCTRL
        static constexpr uint8_t BP_ENABLE = 0x01, BP_FETCH = 0x02, BP_READ = 0x04, BP_WRITE = 0x08,
                                 BP_NMI = 0x10;
        static constexpr uint8_t BP_TOPRAM = 0x20; ///< revision 2: match only cycles with /TOPRAM low
        // STATUS
        static constexpr uint8_t HALTED = 0x01, HIT = 0x02, KEY_PRESSED = 0x04;
        // LSTAT
        static constexpr uint8_t L_SYNC = 0x01, L_RWB = 0x02, L_VPB = 0x04, L_BE = 0x08, L_AMODE = 0x10;
        static constexpr uint8_t L_TOPRAM = 0x20; ///< revision 2: the cycle had /TOPRAM low

        static constexpr unsigned ADDRESS_LIGHTS = 20;
        static constexpr unsigned DATA_LIGHTS = 8;

        /// How bright each lamp is, 0 to 1: the share of bus cycles the
        /// line was high since the last lights() call, or 0/1 while halted.
        struct Lights
        {
            std::array<float, ADDRESS_LIGHTS> addr{};
            std::array<float, DATA_LIGHTS> data{};
            float sync{0}, rwb{0}, vpb{0}, rdy{0};
            uint64_t cycles{0}; ///< the bus cycles they average over (0 while halted)
            std::array<float, 4> addr_top{}; ///< A20-A23: revision 2's (0 on revision 1)
            float topram{0};                 ///< /TOPRAM low: revision 2's TOPRAM lamp (0 on revision 1)
        };

        /// The decoder it watches (physical addresses, wait states) and
        /// reaches for EXAM and DEP. Not owned.
        void attach(Decoder *decoder) { decoder_ = decoder; }

        // Device: the registers at $C700
        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override;
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        bool irq() const override { return isr_ != 0; }
        void bus_reset() override { reset_card(); }

        // CycleObserver: the CPLD's view of each bus cycle
        void on_cycle(const BusCycle &c) override;

        // The panel
        void set_switches(uint32_t swr) { swr_ = swr & addr_mask_; }
        void set_halt_switch(bool halt) { panel_ = static_cast<uint8_t>(halt ? panel_ | HALT_SWITCH : panel_ & ~HALT_SWITCH); }
        void set_bus_cycle_switch(bool bus_cycle)
        {
            panel_ = static_cast<uint8_t>(bus_cycle ? panel_ | BUS_CYCLE : panel_ & ~BUS_CYCLE);
        }
        /// The keyswitch at LOCK: the same as CTRL bit 2.
        void set_lock_switch(bool locked) { lock_switch_ = locked; }
        /// Panel keys (KEYS bits). Ignored while locked.
        void press(uint8_t keys);
        /// The START key. Ignored while locked.
        void press_start();

        // For the run loop, between instructions
        /// The HALT switch, CTRL's HALT, or a breakpoint.
        bool halted() const;
        /// Before each instruction at `pc`: false if the CPU must not run it
        /// (halted, or a fetch breakpoint just hit). While halted, CONT
        /// lets exactly one instruction through.
        bool may_run(uint16_t pc);
        /// The same for a 65816, `addr` its PBR and PC: the fetch breakpoint at the physical address the bridge
        /// routes it to (Decoder::physical_long()). Revision 1 compares A0-A19 of it, as may_run() does.
        bool may_run_long(uint32_t addr);
        /// A breakpoint asked for /NMI; true once per request.
        bool take_nmi();
        /// START was pressed; true once per press. The run loop resets the
        /// bus and CPU; the card has already reset itself.
        bool take_start();
        /// Run on, as CONT with the HALT switch at ENABLE: for a debugger
        /// that stopped because of the card and is now resuming.
        void resume();
        /// (ooe-6502 issue 127) A host debugger's fetch breakpoint at `addr` (PBR and PC; a 6502's PC) just matched,
        /// before the instruction: halted there as by the card's own compare, STATUS's hit and LADDR, LDATA and LSTAT
        /// the fetch's (its physical address, as the bridge routes it). For a CPU card whose fetches the backplane
        /// never carries (the OO-2's revision 6 with MONSEL 0, as on the real card). CONT runs on as after its own.
        void host_break(uint32_t addr);

        // Revision 2's EXAM and DEP on the bus (the external grant)
        /// ExternalMaster: an EXAM or DEP waits for its grant (RDY held low).
        bool bus_request() const override { return !ops_.empty(); }
        /// ExternalMaster: granted; each waiting EXAM and DEP makes its cycle.
        void use_bus(Decoder &bus) override;
        /// The byte the last EXAM read or DEP wrote, once made (for a test or a remote panel's display).
        uint8_t exam() const { return exam_data_; }
        /// EXAMs and DEPs made since power-on (revision 2), each on the bus.
        uint64_t bus_cycles_made() const { return made_; }
        /// Let RDY go with the EXAMs and DEPs still waiting for the bus (a remote that gave up on them).
        void cancel_bus_request() { ops_.clear(); }

        /// Start or stop accumulating lamp duty (it costs per cycle).
        void set_lights(bool on) { lights_on_ = on; }
        /// The lamps since the last call; starts the next period.
        Lights lights();

    private:
        struct Cycle
        {
            uint32_t addr{0};
            uint8_t data{0};
            uint8_t stat{0}; ///< LSTAT bits
        };

        /// A revision 2 EXAM or DEP waiting for the bus.
        struct Op
        {
            uint32_t addr{0};
            uint8_t data{0};
            bool write{false};
            bool topram{false};
        };

        bool locked() const { return lock_switch_ || (ctrl_ & LOCK); }
        /// Revision 2: what may_run() and may_run_long() share, the fetch at physical `phys`.
        bool may_run_at(uint32_t phys, uint32_t cpu_addr, bool is_long);
        void apply(uint8_t keys);
        /// Freeze LADDR/LDATA/LSTAT (and the lights) at `c`, unless already frozen.
        void latch(const Cycle &c);
        void hit(const Cycle &c);
        void reset_card();

        Decoder *decoder_{nullptr};
        bool rev2_{false};
        uint32_t addr_mask_{ADDRESS_20}; ///< A0-A19 (revision 1) or A0-A23 (revision 2)
        std::vector<Op> ops_;            ///< revision 2's EXAMs and DEPs waiting for the bus
        uint64_t made_{0};
        uint8_t exam_data_{0xFF};
        uint32_t swr_{0};
        uint8_t panel_{0};
        bool lock_switch_{false};
        uint8_t keys_{0};
        uint8_t display_{0};
        uint8_t ctrl_{0};
        uint32_t bpaddr_{0};
        uint8_t bpctrl_{0};
        uint8_t status_hit_{0};
        uint32_t paddr_{0};
        uint8_t last_key_{0};   ///< EXAM or DEP: the next of the same kind advances PADDR
        uint8_t ien_{0};
        uint8_t isr_{0};

        bool bp_halt_{false};
        bool frozen_{false};    ///< latched_ holds the stop cycle
        bool step_{false};      ///< CONT while halted: one instruction may run
        bool skip_fetch_{false}; ///< the next instruction ignores a fetch breakpoint
        bool nmi_{false};
        bool start_{false};
        Cycle last_;            ///< the latest bus cycle
        Cycle latched_;         ///< LADDR/LDATA/LSTAT
        Cycle shown_;           ///< what the lights show while halted (the stop cycle, or EXAM/DEP's)

        bool lights_on_{false};
        std::array<uint64_t, ADDRESS_LIGHTS> addr_high_{};
        std::array<uint64_t, 4> addr_top_high_{}; ///< A20-A23, revision 2
        std::array<uint64_t, DATA_LIGHTS> data_high_{};
        uint64_t sync_high_{0}, rwb_high_{0}, vpb_high_{0}, rdy_held_{0}, lit_cycles_{0};
        uint64_t topram_low_{0}; ///< cycles with /TOPRAM low, revision 2
    };
} // namespace ooe::emu
