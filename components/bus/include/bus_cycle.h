#pragma once

/**
 * @file bus_cycle.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief One bus cycle as the CPU's pins show it, and things that watch them.
 * @version 0.8.0
 * @date 2026-12-27
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The CPU reports every access to a CycleObserver (cpu6502.h). It lives
 * with the bus rather than the CPU because the watchers are bus things too:
 * the bus spy's trace, and the Console card, whose CPLD latches every cycle
 * for its lights and breakpoint.
 *
 * The CPU takes one observer; a CycleTee hands each cycle to several.
 *
 * A MachineObserver is a caller's observer on a whole machine, which a run loop (Session::set_observer()) keeps on
 * every machine it builds: it is told of each one before its first cycle, with its bus (for the cycles bus masters
 * take, Decoder::stolen_cycles()) and a way to read the CPU's count, S and P between cycles. The cycle profiler
 * (components/debug, cycle_profiler.h) is one. With the dual-816 card's CPU 1 fitted (0.7.0, ooe-6502 issue 114) it
 * is told of CPU 1 too (attach_cpu1(), after attach()), whose cycles come with BusCycle::STATUS_CPU1 set and its own
 * count in BusCycle::cycle; an observer that doesn't override it is told nothing more.
 *
 * A bus master's word cycle (step B4's WIDE: D0-D15, at an even address)
 * is one BusCycle: `word` set, `data` the even byte (D0-D7) and
 * `data_high` the odd one (D8-D15). The CPU's cycles are bytes.
 *
 * A W65C816S's cycle adds its bank (A16-A23) and the pins a 6502 hasn't
 * (`status`, STATUS_*): VDA and VPA (an internal cycle has neither, and its
 * address selects nothing), E, the M and X widths its MX pin shows, and MLB.
 * `sync` is VDA and VPA both (an opcode fetch) and `vector_pull` is VPB. A
 * 6502's cycles leave `bank` and `status` 0.
 *
 * The OO-2's external grant (oo-2's hw/design.md, "Taking the bus: the CPU card's grant"; Decoder::grant_external())
 * makes cycles of its own, which `master` names: the arbiter's grant cycle (/DMA and /IACK low, PS0-PS3 $E), then
 * the external master's take (BE low, PS0-PS3 $E, /MEM and /OE high), its accesses, and its idle cycle before it
 * lets the bus go. Every other cycle leaves `master` 0.
 */

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ooe::emu
{
    /// One bus cycle, as a logic analyser on the CPU's pins would see it.
    struct BusCycle
    {
        uint64_t cycle{0};        ///< Cpu6502::cycles() including this access
        uint16_t addr{0};
        uint8_t data{0};
        bool write{false};        ///< RWB low
        bool sync{false};         ///< SYNC high: an opcode fetch
        bool vector_pull{false};  ///< VPB low: a reset/interrupt vector read (a W65C02S pin; reported for NMOS too)
        bool dma{false};          ///< BE low: a bus master's cycle (Decoder::set_dma_observer()); addr is A0-A15
        bool word{false};         ///< a word cycle on D0-D15 (a bus master's, under WIDE), at an even address
        uint8_t data_high{0};     ///< D8-D15 on a word cycle; 0 on a byte cycle
        uint8_t bank{0};          ///< A16-A23: a 65816's bank byte; 0 on a 6502
        uint8_t status{0};        ///< a 65816's pins (STATUS_*); 0 on a 6502
        uint8_t master{0};        ///< an external grant's cycle (MASTER_*); 0 for any other

        static constexpr uint8_t STATUS_VDA = 0x01;   ///< valid data address
        static constexpr uint8_t STATUS_VPA = 0x02;   ///< valid program address
        static constexpr uint8_t STATUS_E = 0x04;     ///< emulation mode
        static constexpr uint8_t STATUS_M = 0x08;     ///< MX shows M: 8-bit memory and accumulator
        static constexpr uint8_t STATUS_X = 0x10;     ///< MX shows X: 8-bit index registers
        static constexpr uint8_t STATUS_MLB = 0x20;   ///< memory lock: a read-modify-write's cycles
        /// Not a pin: the dual-816 card's CPU 1 made the cycle (Cpu65816::set_cpu(); 0.6.0). CPU 0's leave it clear.
        static constexpr uint8_t STATUS_CPU1 = 0x40;
        static constexpr uint8_t STATUS_65816 = 0x80; ///< the other bits are a 65816's pins

        static constexpr uint8_t MASTER_GRANT = 1;  ///< the arbiter's external grant cycle
        static constexpr uint8_t MASTER_TAKE = 2;   ///< the external master's first cycle: BE low, nothing selected
        static constexpr uint8_t MASTER_ACCESS = 3; ///< its access: a memory cycle, or an I/O cycle at $F8xxxx
        static constexpr uint8_t MASTER_IDLE = 4;   ///< its idle cycle, everything inactive, before it lets go
    };

    class CycleObserver
    {
    public:
        virtual ~CycleObserver() = default;
        virtual void on_cycle(const BusCycle &c) = 0;
    };

    /// Several observers on one CPU, called in the order added. Not owned.
    class CycleTee : public CycleObserver
    {
    public:
        void add(CycleObserver *observer)
        {
            if (observer)
                observers_.push_back(observer);
        }
        bool empty() const { return observers_.empty(); }
        /// (ooe-6502 issue 123's C3) The one observer, when there is exactly one: given in the tee's place, its
        /// cycles skip a call. Else nullptr.
        CycleObserver *single() const { return observers_.size() == 1 ? observers_.front() : nullptr; }
        void on_cycle(const BusCycle &c) override
        {
            for (CycleObserver *o : observers_)
                o->on_cycle(c);
        }

    private:
        std::vector<CycleObserver *> observers_;
    };

    class Decoder;

    /// A caller's observer on a whole machine: CPU cycles (on_cycle()), and the bus masters' (BusCycle::dma, master)
    /// as the run loop passes them on, told of each machine it watches before that machine's first cycle.
    class MachineObserver : public CycleObserver
    {
    public:
        /// The CPU as it is between cycles: read on an opcode fetch, its S and P are as the last instruction (or
        /// an interrupt's entry) left them.
        struct CpuState
        {
            uint64_t cycles{0}; ///< the CPU's count (BusCycle::cycle's), its idle cycles too
            uint16_t s{0};      ///< S; a 6502's is $0100 | S
            uint8_t p{0};       ///< P
        };
        using ReadCpu = std::function<CpuState()>;

        /// A machine to watch, before its first cycle (built, or built again by a power cycle or a reload): `bus`
        /// its decoder, `cpu` its CPU's name (a machine file's `cpu` line: "w65c816s", "w65c02s", "6502"), `read`
        /// the CPU's state. All three stay valid until detach().
        virtual void attach(const Decoder &bus, const std::string &cpu, ReadCpu read) = 0;
        /// The machine is going, or the observer is taken off it: forget what attach() gave.
        virtual void detach() = 0;
        /// (0.7.0) The machine attach() gave has the dual-816 card's CPU 1 fitted: `read` is its state, as attach()'s
        /// is CPU 0's, valid until detach(). Called after attach(), before the machine's first cycle; never for a
        /// machine with one CPU. By default nothing is kept.
        virtual void attach_cpu1(ReadCpu read) { (void)read; }
    };
} // namespace ooe::emu
