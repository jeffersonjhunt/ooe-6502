#pragma once

/**
 * @file serial_card.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The serial card (module 6): a TL16C552A, its CPLD's registers, and a link to its VIA.
 * @version 0.2.0
 * @date 2026-11-28
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md, "the serial and parallel card": the block $C300-$C37F,
 *
 *   $00-$07  COM1 (tl16c552a.h's UartChannel)   $08-$0F  COM2
 *   $10-$12  the LPT (ParallelPort)
 *   $20 DMASEL1  $21 DMASEL3: a stream's source, 0 none, 1 COM1 receive,
 *            2 COM1 transmit, 3 COM2 receive, 4 COM2 transmit, 5 the LPT
 *   $22 INTSTAT  read only: bit 0 COM1, 1 COM2, 2 the LPT, 3 the VIA
 *   $23 LPTCTL   bit 0 AUTOSTROBE
 *   $24 DMASTREAM bit 0: which of DMASEL1 (0) and DMASEL3 (1) /DREQ and the
 *            fly-by data follow
 *   $7F ID, $61 (module 6, revision 1)
 *
 * and every other offset reads $FF, writes ignored. The W65C22S VIA at
 * $40-$4F is its own chip (via6522.h), on its own machine line after the
 * card's, which answers there; Machine::build links it here for INTSTAT's
 * bit 3, the VIA's IRQ as of its last catch-up (the bus's IRQ check, which a
 * running CPU makes each instruction). The card's own interrupt (irq()) is its chip's: COM1, COM2 and the
 * LPT, which pull IRQL bit 6 as the VIA does.
 *
 * DMA (the owner's B2 decision): drq() is the chosen stream's request: a
 * receive stream the channel's RXRDY (DMA mode 1: from the trigger or a
 * timeout until empty), a transmit stream its TXRDY (mode 1: while the FIFO
 * has room), the LPT with AUTOSTROBE set while a printer is on line and not
 * BUSY. A grant reaches that source's data register (RBR, THR, or the LPT's
 * data, then STROBE with AUTOSTROBE set). The registers are bytes: WIDE
 * stays 0 on a channel naming module 6.
 *
 * /WAIT: the TL16C552A needs a wait state on every access (design.md, "Bus
 * timing"): a `serial` line holds one unless it says another `wait=`. The
 * mapping's wait covers the CPLD's own registers too, which a real CPLD
 * might answer without (a slight over-count); the second wait state for
 * back-to-back accesses isn't modelled. /RESET reaches the chip (the
 * owner's answer 3, 2026-11-28) and clears the card's registers.
 */

#include <cstdint>

#include "device.h"
#include "tl16c552a.h"

namespace ooe::emu
{
    class SerialCard : public Device, private ChipHost
    {
    public:
        SerialCard() { chip_.set_host(this); }
        SerialCard(const SerialCard &) = delete;
        SerialCard &operator=(const SerialCard &) = delete;
        static constexpr uint8_t MODULE = 0x6;
        static constexpr uint8_t ID = 0x61;
        static constexpr unsigned WAIT = 1; ///< the line's /WAIT unless it says otherwise
        static constexpr uint32_t COM1 = 0x00, COM2 = 0x08, LPT = 0x10, DMASEL1 = 0x20, DMASEL3 = 0x21,
                                  INTSTAT = 0x22, LPTCTL = 0x23, DMASTREAM = 0x24, ID_REG = 0x7F;
        static constexpr uint8_t SRC_NONE = 0, SRC_COM1_RX = 1, SRC_COM1_TX = 2, SRC_COM2_RX = 3, SRC_COM2_TX = 4,
                                 SRC_LPT = 5;
        static constexpr uint8_t INT_COM1 = 0x01, INT_COM2 = 0x02, INT_LPT = 0x04, INT_VIA = 0x08;
        static constexpr uint8_t LPTCTL_AUTOSTROBE = 0x01;

        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override;
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        void bus_reset() override;
        bool irq() const override { return chip_.com(0).irq() || chip_.com(1).irq() || chip_.lpt().irq(); }
        bool timed() const override { return true; }
        void advance_to(timebase::Tick t) override { chip_.advance_to(t); }
        /// (issue 126) Scheduled: the chip says when it next changes with no access (Tl16c552a::next_event()), and
        /// the host's calls (the terminal's keys, paced bytes, the lines) take its time as the run left it.
        bool scheduled() const override { return true; }
        timebase::Tick next_event() const override { return chip_.next_event(); }
        bool fed_by_host() const override { return true; }
        bool drq() const override;
        uint8_t dack_read(bool tc) override;
        void dack_write(uint8_t data, bool tc) override;

        /// The card's VIA, for INTSTAT's bit 3 (Machine::build); nullptr: none fitted.
        void set_via(const Device *via) { via_ = via; }
        Tl16c552a &chip() { return chip_; }
        UartChannel &com(unsigned n) { return chip_.com(n); }
        const UartChannel &com(unsigned n) const { return chip_.com(n); }
        ParallelPort &lpt() { return chip_.lpt(); }

    private:
        /// (issue 126) A host's call into the chip: caught up first, its next event asked again after.
        void host_call(bool before) const override
        {
            if (before)
                catch_up_self();
            else
                reschedule();
        }
        uint8_t source() const { return dmastream_ ? dmasel3_ : dmasel1_; }
        uint8_t intstat() const;

        Tl16c552a chip_;
        const Device *via_{nullptr};
        uint8_t dmasel1_{0}, dmasel3_{0}, lptctl_{0}, dmastream_{0};
    };
} // namespace ooe::emu
