#pragma once

/**
 * @file bus_cycle.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief One bus cycle as the CPU's pins show it, and things that watch them.
 * @version 0.4.0
 * @date 2026-12-03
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
        void on_cycle(const BusCycle &c) override
        {
            for (CycleObserver *o : observers_)
                o->on_cycle(c);
        }

    private:
        std::vector<CycleObserver *> observers_;
    };
} // namespace ooe::emu
