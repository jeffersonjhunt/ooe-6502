/**
 * @file sound_card3.cpp
 * @brief The sound card, revision 3: the front end (sound_card3.h).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "sound_card3.h"

#include <algorithm>

namespace ooe::emu
{
    SoundCard3::SoundCard3(unsigned memsize_units) : engine_(memsize_units) {}

    SoundCard3::~SoundCard3() = default;

    void SoundCard3::catch_up() { take_edges(); }

    void SoundCard3::take_edges()
    {
        if (fw().take_xdone())
            isr_ |= INT_XDONE;
        if (fw().take_cmdroom())
            isr_ |= INT_CMDROOM;
        if (fw().take_ready())
            isr_ |= INT_READY;
    }

    uint8_t SoundCard3::status() const
    {
        unsigned s = 0;
        s |= fw().ready() ? STATUS_READY : 0u;
        s |= fw().cmd_ready() ? STATUS_CMDRDY : 0u;
        s |= fw().evt_len() ? STATUS_EVT : 0u;
        s |= fw().xfer_open() ? STATUS_XFER | STATUS_DATA : 0u;
        s |= fw().evlost() ? STATUS_EVLOST : 0u;
        s |= fw().err() ? STATUS_ERR : 0u;
        s |= irq() ? STATUS_IRQ : 0u;
        return static_cast<uint8_t>(s);
    }

    uint8_t SoundCard3::peek(uint32_t offset) const
    {
        switch (offset & 0x7F)
        {
        case CTRL: return ctrl_ & CTRL_DRQ;
        case STATUS: return status();
        case ERROR: return fw().error();
        case CMDFREE: return static_cast<uint8_t>(std::min<size_t>(fw().cmd_free(), 255));
        case EVTLEN: return static_cast<uint8_t>(std::min<size_t>(fw().evt_len(), 255));
        case XLEFT: return static_cast<uint8_t>(fw().xleft());
        case XLEFT + 1: return static_cast<uint8_t>(fw().xleft() >> 8); // live: the latch is the CPU's reads'
        case XLEFT + 2: return static_cast<uint8_t>(fw().xleft() >> 16);
        case XTAG: return fw().xtag();
        case IEN: return ien_;
        case ISR: return isr();
        case MEMSIZE: return fw().memsize();
        case FEATURES: return fw().features();
        case FWVER: return fw().version_major();
        case FWVER + 1: return fw().version_minor();
        case ID_REG: return ID;
        default: return 0; // EVT's next byte is a read's, which takes it
        }
    }

    uint8_t SoundCard3::read(uint32_t offset)
    {
        catch_up();
        switch (offset & 0x7F)
        {
        case EVT: return fw().evt_read();
        case XLEFT:
            xlatch_ = fw().xleft(); // all three, so a read across a carry isn't torn
            return static_cast<uint8_t>(xlatch_);
        case XLEFT + 1: return static_cast<uint8_t>(xlatch_ >> 8); // the CPU's: as latched by its read of XLEFT
        case XLEFT + 2: return static_cast<uint8_t>(xlatch_ >> 16);
        default: return peek(offset);
        }
    }

    void SoundCard3::write(uint32_t offset, uint8_t data)
    {
        catch_up();
        switch (offset & 0x7F)
        {
        case CTRL:
            if (data & CTRL_RESET)
            {
                strobe_reset();
                break;
            }
            if (data & CTRL_FWRESTART)
                fw().restart();
            ctrl_ = data & CTRL_DRQ;
            break;
        case CMD:
            fw().cmd_write(data, engine_.sample_fraction()); // the byte's place in its sample
            break;
        case DATA:
            if (!fw().data_write(data))
                ++dropped_;
            break;
        case IEN:
            ien_ = data & (INT_EVT | INT_XDONE | INT_CMDROOM | INT_READY);
            break;
        case ISR:
            isr_ = static_cast<uint8_t>(isr_ & ~(data & (INT_XDONE | INT_CMDROOM | INT_READY)));
            break;
        default:
            break;
        }
        take_edges();
    }

    void SoundCard3::dack_write(uint8_t data, bool tc)
    {
        (void)tc;
        catch_up();
#ifdef EMU_FAULT_HOOKS
        if (dma_drop_ && --dma_drop_ == 0)
            return; // set_dma_drop()'s byte: lost
        if (dma_corrupt_ && --dma_corrupt_ == 0)
            data = static_cast<uint8_t>(~data); // set_dma_corrupt()'s byte: every bit flipped
#endif
        if (!fw().data_write(data))
            ++dropped_;
        take_edges();
    }

    void SoundCard3::dack_write_word(uint16_t data, bool tc)
    {
        (void)tc;
        catch_up();
        for (uint8_t b : {static_cast<uint8_t>(data), static_cast<uint8_t>(data >> 8)})
        {
#ifdef EMU_FAULT_HOOKS
            // The faults count DMA's bytes, a word grant's two as a byte grant's one (WIDE in use, OODOS 0.21).
            if (dma_drop_ && --dma_drop_ == 0)
                continue; // set_dma_drop()'s byte: lost
            if (dma_corrupt_ && --dma_corrupt_ == 0)
                b = static_cast<uint8_t>(~b); // set_dma_corrupt()'s byte: every bit flipped
#endif
            if (!fw().data_write(b))
                ++dropped_;
        }
        take_edges();
    }

    void SoundCard3::strobe_reset()
    {
        fw().reset();
        ctrl_ = ien_ = isr_ = 0;
    }

    void SoundCard3::bus_reset() { strobe_reset(); }
} // namespace ooe::emu
