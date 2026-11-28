/**
 * @file serial_card.cpp
 * @brief The serial card: its block decoded, its CPLD's registers and DMA streams.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "serial_card.h"

namespace ooe::emu
{
    uint8_t SerialCard::intstat() const
    {
        return static_cast<uint8_t>((chip_.com(0).irq() ? INT_COM1 : 0) | (chip_.com(1).irq() ? INT_COM2 : 0) |
                                    (chip_.lpt().irq() ? INT_LPT : 0) | (via_ && via_->irq() ? INT_VIA : 0));
    }

    uint8_t SerialCard::peek(uint32_t offset) const
    {
        offset &= 0x7F;
        if (offset < COM2)
            return chip_.com(0).peek(offset);
        if (offset < LPT)
            return chip_.com(1).peek(offset - COM2);
        if (offset < LPT + 3)
            return chip_.lpt().peek(offset - LPT);
        switch (offset)
        {
        case DMASEL1: return dmasel1_;
        case DMASEL3: return dmasel3_;
        case INTSTAT: return intstat();
        case LPTCTL: return lptctl_;
        case DMASTREAM: return dmastream_;
        case ID_REG: return ID;
        default: return 0xFF;
        }
    }

    uint8_t SerialCard::read(uint32_t offset)
    {
        offset &= 0x7F;
        if (offset < COM2)
            return chip_.com(0).read(offset);
        if (offset < LPT)
            return chip_.com(1).read(offset - COM2);
        if (offset < LPT + 3)
            return chip_.lpt().read(offset - LPT);
        return peek(offset);
    }

    void SerialCard::write(uint32_t offset, uint8_t data)
    {
        offset &= 0x7F;
        if (offset < COM2)
            chip_.com(0).write(offset, data);
        else if (offset < LPT)
            chip_.com(1).write(offset - COM2, data);
        else if (offset < LPT + 3)
            chip_.lpt().write(offset - LPT, data);
        else if (offset == DMASEL1)
            dmasel1_ = static_cast<uint8_t>(data & 7);
        else if (offset == DMASEL3)
            dmasel3_ = static_cast<uint8_t>(data & 7);
        else if (offset == LPTCTL)
            lptctl_ = static_cast<uint8_t>(data & LPTCTL_AUTOSTROBE);
        else if (offset == DMASTREAM)
            dmastream_ = static_cast<uint8_t>(data & 1);
    }

    void SerialCard::bus_reset()
    {
        chip_.reset();
        dmasel1_ = dmasel3_ = lptctl_ = dmastream_ = 0;
    }

    bool SerialCard::drq() const
    {
        switch (source())
        {
        case SRC_COM1_RX: return chip_.com(0).rxrdy();
        case SRC_COM1_TX: return chip_.com(0).txrdy();
        case SRC_COM2_RX: return chip_.com(1).rxrdy();
        case SRC_COM2_TX: return chip_.com(1).txrdy();
        case SRC_LPT: return (lptctl_ & LPTCTL_AUTOSTROBE) && chip_.lpt().online() && !chip_.lpt().busy();
        default: return false;
        }
    }

    uint8_t SerialCard::dack_read(bool tc)
    {
        (void)tc;
        switch (source())
        {
        case SRC_COM1_RX: return chip_.com(0).read(UartChannel::RBR);
        case SRC_COM2_RX: return chip_.com(1).read(UartChannel::RBR);
        default: return 0xFF; // a transmit stream or none: nothing drives the bus
        }
    }

    void SerialCard::dack_write(uint8_t data, bool tc)
    {
        (void)tc;
        switch (source())
        {
        case SRC_COM1_TX: chip_.com(0).write(UartChannel::THR, data); break;
        case SRC_COM2_TX: chip_.com(1).write(UartChannel::THR, data); break;
        case SRC_LPT:
            if (lptctl_ & LPTCTL_AUTOSTROBE)
                chip_.lpt().strobe_byte(data); // latched, STROBE pulsed by the card
            else
                chip_.lpt().write(ParallelPort::DATA, data);
            break;
        default: break;
        }
    }
} // namespace ooe::emu
