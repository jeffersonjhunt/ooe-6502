/**
 * @file tl16c552a.cpp
 * @brief TL16C552A implementation: the UART channels and the parallel port.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "tl16c552a.h"

#include <algorithm>

namespace ooe::emu
{
    // --- UartChannel -------------------------------------------------------------

    unsigned UartChannel::trigger() const
    {
        static constexpr unsigned levels[4] = {1, 4, 8, 14};
        return levels[fcr_ >> 6];
    }

    uint64_t UartChannel::char_units() const
    {
        const uint64_t data = 5 + (lcr_ & 3);
        const uint64_t parity = (lcr_ & LCR_PARITY) ? 1 : 0;
        const uint64_t stop_halves = (lcr_ & 0x04) ? (data == 5 ? 3 : 4) : 2; // 1.5 stop bits for 5 data bits
        const uint64_t halves = 2 * (1 + data + parity) + stop_halves;
        const uint64_t div = divisor() ? divisor() : 0x10000;
        return halves * 8 * div * UNITS_PER_CLOCK; // 16 clocks a bit
    }

    timebase::Tick UartChannel::period() const { return (char_units() + UNITS_PER_TICK / 2) / UNITS_PER_TICK; }

    uint8_t UartChannel::lsr() const
    {
        uint8_t v = lsr_errors_;
        if (!rx_.empty())
            v |= LSR_DR;
        if (tx_.empty())
            v |= LSR_THRE;
        if (tx_.empty() && !shifting_)
            v |= LSR_TEMT;
        if (fifos() && std::any_of(rx_.begin(), rx_.end(), [](const Rx &r) { return r.errors != 0; }))
            v |= LSR_FIFOERR;
        return v;
    }

    uint8_t UartChannel::iir() const
    {
        uint8_t v = IIR_NONE;
        if ((ier_ & IER_LINE) && (lsr_errors_ & (LSR_OE | LSR_PE | LSR_FE | LSR_BI)))
            v = IIR_LINE;
        else if ((ier_ & IER_DATA) && rx_.size() >= (fifos() ? trigger() : 1))
            v = IIR_DATA;
        else if ((ier_ & IER_DATA) && timeout_)
            v = IIR_TIMEOUT;
        else if ((ier_ & IER_THRE) && thre_pending_)
            v = IIR_THRE;
        else if ((ier_ & IER_MODEM) && deltas_)
            v = IIR_MODEM;
        return static_cast<uint8_t>(v | (fifos() ? IIR_FIFOS : 0));
    }

    uint8_t UartChannel::msr_lines() const
    {
        if (mcr_ & MCR_LOOP)
            return static_cast<uint8_t>(((mcr_ & MCR_RTS) ? MSR_CTS : 0) | ((mcr_ & MCR_DTR) ? MSR_DSR : 0) |
                                        ((mcr_ & MCR_OUT1) ? MSR_RI : 0) | ((mcr_ & MCR_OUT2) ? MSR_DCD : 0));
        return static_cast<uint8_t>((cts_ ? MSR_CTS : 0) | (dsr_ ? MSR_DSR : 0) | (ri_ ? MSR_RI : 0) |
                                    (dcd_ ? MSR_DCD : 0));
    }

    uint8_t UartChannel::peek(uint32_t reg) const
    {
        const bool dlab = lcr_ & LCR_DLAB;
        switch (reg & 7)
        {
        case RBR: return dlab ? dll_ : rx_.empty() ? rbr_last_ : rx_.front().byte;
        case IER: return dlab ? dlm_ : ier_;
        case IIR: return iir();
        case LCR: return lcr_;
        case MCR: return mcr_;
        case LSR: return lsr();
        case MSR: return static_cast<uint8_t>(msr_lines() | deltas_);
        default: return scr_;
        }
    }

    uint8_t UartChannel::read(uint32_t reg)
    {
        const uint8_t v = peek(reg);
        switch (reg & 7)
        {
        case RBR:
            if ((lcr_ & LCR_DLAB) || rx_.empty())
                break;
            rbr_last_ = rx_.front().byte;
            rx_.pop_front();
            timeout_ = false; // an RBR read clears the timeout and restarts its timer
            idle_ = 0;
            reveal();
            update_rxrdy();
            break;
        case IIR:
            if ((v & 0x0F) == IIR_THRE)
                thre_pending_ = false; // reported, so cleared
            break;
        case LSR:
            lsr_errors_ = 0;
            break;
        case MSR:
            deltas_ = 0;
            break;
        default:
            break;
        }
        return v;
    }

    void UartChannel::write(uint32_t reg, uint8_t data)
    {
        const bool dlab = lcr_ & LCR_DLAB;
        switch (reg & 7)
        {
        case THR:
            if (dlab)
            {
                dll_ = data;
                break;
            }
            if (tx_.size() >= depth())
                break; // no room: the byte goes nowhere
            if (!(mcr_ & MCR_LOOP) && transmit_)
                transmit_(static_cast<uint8_t>(data & mask()));
            tx_.push_back(static_cast<uint8_t>(data & mask()));
            thre_pending_ = false;
            start_tx();
            break;
        case IER:
            if (dlab)
            {
                dlm_ = data;
                break;
            }
            // Bench assumption 3: THR-empty enabled while THRE is set interrupts at once.
            if (!(ier_ & IER_THRE) && (data & IER_THRE) && tx_.empty())
                thre_pending_ = true;
            ier_ = static_cast<uint8_t>(data & 0x0F);
            break;
        case FCR:
        {
            const bool was = fifos();
            fcr_ = (data & FCR_ENABLE) ? static_cast<uint8_t>(data & 0xC9) : 0; // bits 1-7 need bit 0
            if (was != fifos())
            {
                clear_rx();
                if (!tx_.empty())
                {
                    tx_.clear();
                    tx_emptied();
                }
            }
            if (data & FCR_RXRESET)
                clear_rx();
            if ((data & FCR_TXRESET) && !tx_.empty())
            {
                tx_.clear();
                tx_emptied();
            }
            update_rxrdy();
            break;
        }
        case LCR:
            lcr_ = data;
            break;
        case MCR:
        {
            const uint8_t before = msr_lines();
            mcr_ = static_cast<uint8_t>(data & 0x1F); // bit 5 (automatic flow control) isn't there: reads 0
            lines_changed(before);
            break;
        }
        case LSR:
        case MSR:
            break; // the factory's test registers: no effect here
        default:
            scr_ = data;
            break;
        }
    }

    void UartChannel::reset()
    {
        ier_ = lcr_ = mcr_ = fcr_ = 0;
        lsr_errors_ = 0;
        deltas_ = 0;
        thre_pending_ = false;
        rx_.clear();
        tx_.clear();
        shifting_ = false;
        shift_left_ = 0;
        timeout_ = false;
        idle_ = 0;
        rxrdy_latch_ = false;
    }

    void UartChannel::clear_rx()
    {
        rx_.clear();
        timeout_ = false;
        idle_ = 0;
        update_rxrdy();
    }

    void UartChannel::reveal()
    {
        if (!rx_.empty())
            lsr_errors_ = static_cast<uint8_t>(lsr_errors_ | rx_.front().errors);
    }

    void UartChannel::update_rxrdy()
    {
        if (rx_.empty())
            rxrdy_latch_ = false;
        else if (rx_.size() >= trigger() || timeout_)
            rxrdy_latch_ = true;
    }

    bool UartChannel::rxrdy() const
    {
        if (!fifos() || !(fcr_ & FCR_DMA))
            return !rx_.empty();
        return rxrdy_latch_;
    }

    bool UartChannel::txrdy() const
    {
        if (!fifos() || !(fcr_ & FCR_DMA))
            return tx_.empty();
        return tx_.size() < FIFO;
    }

    void UartChannel::arrive(uint8_t byte, uint8_t errors)
    {
        errors = static_cast<uint8_t>(errors & (LSR_PE | LSR_FE | LSR_BI));
        byte = (errors & LSR_BI) ? 0 : static_cast<uint8_t>(byte & mask());
        idle_ = 0;
        if (rx_.size() >= depth())
        {
            ++overruns_;
            lsr_errors_ = static_cast<uint8_t>(lsr_errors_ | LSR_OE);
            if (!fifos()) // a 16450: the new byte replaces the unread one
            {
                rx_.back() = Rx{byte, errors};
                reveal();
            }
            update_rxrdy();
            return;
        }
        rx_.push_back(Rx{byte, errors});
        if (rx_.size() == 1)
            reveal();
        update_rxrdy();
    }

    void UartChannel::start_tx()
    {
        if (shifting_ || tx_.empty())
            return;
        shift_byte_ = tx_.front();
        tx_.pop_front();
        shifting_ = true;
        shift_left_ = char_units();
        if (tx_.empty())
            tx_emptied();
    }

    void UartChannel::set_cable(bool connected)
    {
        const HostCall call(host_, *depth_);
        const uint8_t before = msr_lines();
        cable_ = connected;
        cts_ = dsr_ = dcd_ = connected;
        ri_ = false;
        lines_changed(before);
    }

    void UartChannel::set_line(bool &line, bool on)
    {
        const HostCall call(host_, *depth_);
        const uint8_t before = msr_lines();
        line = on;
        lines_changed(before);
    }

    void UartChannel::lines_changed(uint8_t before)
    {
        const uint8_t after = msr_lines();
        const uint8_t ch = before ^ after;
        uint8_t d = 0;
        if (ch & MSR_CTS)
            d |= MSR_DCTS;
        if (ch & MSR_DSR)
            d |= MSR_DDSR;
        if (ch & MSR_DCD)
            d |= MSR_DDCD;
        if ((before & MSR_RI) && !(after & MSR_RI))
            d |= MSR_TERI; // RI's trailing edge
        deltas_ = static_cast<uint8_t>(deltas_ | d);
    }

    bool UartChannel::receive(uint8_t byte, uint8_t errors)
    {
        const HostCall call(host_, *depth_);
        if ((mcr_ & MCR_LOOP) || rx_.size() >= depth() || !rts())
            return false;
        arrive(byte, errors);
        return true;
    }

    void UartChannel::send_paced(const std::string &bytes, timebase::Tick ticks_per_byte, bool honour_rts)
    {
        const HostCall call(host_, *depth_);
        if (paced_.empty() && !paced_on_)
        {
            paced_period_ = ticks_per_byte;
            paced_honour_ = honour_rts;
        }
        for (const char c : bytes)
            paced_.push_back(static_cast<uint8_t>(c));
    }

    timebase::Tick UartChannel::next_event() const
    {
        // advance_to()'s steps, from now_: a paced byte to start goes at the next advance; else the nearest of the
        // shift's end, the paced byte's arrival and the timeout, in whole ticks (rounded up, as advance_to() counts).
        if (!paced_on_ && !paced_.empty() && (!paced_honour_ || rts()))
            return now_ + 1;
        uint64_t units = UINT64_MAX;
        if (shifting_)
            units = std::min(units, shift_left_);
        if (paced_on_)
            units = std::min(units, paced_left_);
        if (fifos() && !rx_.empty() && !timeout_)
        {
            const uint64_t timeout = 4 * char_units();
            units = std::min(units, timeout > idle_ ? timeout - idle_ : 0);
        }
        if (units == UINT64_MAX)
            return CHIP_NO_EVENT;
        return now_ + std::max<uint64_t>(1, (units + UNITS_PER_TICK - 1) / UNITS_PER_TICK);
    }

    void UartChannel::advance_to(timebase::Tick t)
    {
        if (t <= now_)
            return;
        uint64_t left = (t - now_) * UNITS_PER_TICK;
        now_ = t;
        for (;;)
        {
            if (!paced_on_ && !paced_.empty() && (!paced_honour_ || rts()))
            {
                paced_on_ = true; // the sender starts the byte: it arrives a period on
                paced_left_ = paced_period_ ? paced_period_ * UNITS_PER_TICK : char_units();
            }
            const uint64_t timeout = 4 * char_units(); // bench assumption 2
            const bool timing = fifos() && !rx_.empty() && !timeout_;
            uint64_t step = left;
            if (shifting_)
                step = std::min(step, shift_left_);
            if (paced_on_)
                step = std::min(step, paced_left_);
            if (timing)
                step = std::min(step, timeout > idle_ ? timeout - idle_ : 0);
            if (shifting_)
                shift_left_ -= step;
            if (paced_on_)
                paced_left_ -= step;
            idle_ = std::min(idle_ + step, timeout);
            left -= step;

            bool event = false;
            if (shifting_ && shift_left_ == 0)
            {
                shifting_ = false;
                if (mcr_ & MCR_LOOP)
                    arrive(shift_byte_, 0); // its last stop bit in: the receiver has it
                start_tx();
                event = true;
            }
            if (paced_on_ && paced_left_ == 0)
            {
                paced_on_ = false;
                const uint8_t byte = paced_.front();
                paced_.pop_front();
                if (!(mcr_ & MCR_LOOP))
                    arrive(byte, 0);
                event = true;
            }
            if (timing && idle_ >= timeout && !rx_.empty())
            {
                timeout_ = true;
                update_rxrdy();
                event = true;
            }
            if (left == 0 && !event)
                break;
        }
    }

    // --- ParallelPort ------------------------------------------------------------

    uint8_t ParallelPort::peek(uint32_t reg) const
    {
        switch (reg)
        {
        case DATA: return (control_ & CTRL_DIR) ? input_ : data_;
        case STATUS:
        {
            const uint8_t irq = irq_latch_ ? 0 : STATUS_IRQ;
            if (line_ == Line::NoCable) // the inputs pulled up: BUSY (not-BUSY low), ACK, PE, SLCT, not-ERROR high
                return static_cast<uint8_t>(STATUS_ACK | STATUS_PE | STATUS_SLCT | STATUS_NERROR | irq);
            if (line_ == Line::PaperOut) // BUSY, PE and SLCT high, ERROR asserted
                return static_cast<uint8_t>(STATUS_ACK | STATUS_PE | STATUS_SLCT | irq);
            uint8_t v = static_cast<uint8_t>((busy() ? 0 : STATUS_NBUSY) | (ack_left_ ? 0 : STATUS_ACK) | irq);
            if (online())
                v |= STATUS_SLCT | STATUS_NERROR;
            return v;
        }
        default: return control_;
        }
    }

    uint8_t ParallelPort::read(uint32_t reg)
    {
        const uint8_t v = peek(reg);
        if (reg == STATUS)
            irq_latch_ = false; // bench assumption 5
        return v;
    }

    void ParallelPort::write(uint32_t reg, uint8_t data)
    {
        if (reg == DATA)
            data_ = data;
        else if (reg == CONTROL)
        {
            const bool rising = !(control_ & CTRL_STROBE) && (data & CTRL_STROBE);
            control_ = static_cast<uint8_t>(data & 0x3F);
            if (rising)
                strobe();
        }
    }

    void ParallelPort::reset()
    {
        data_ = 0;
        control_ = 0;
        irq_latch_ = false;
    }

    void ParallelPort::attach(std::function<void(uint8_t)> sink, timebase::Tick busy_ticks, timebase::Tick ack_ticks)
    {
        const HostCall call(host_, *depth_);
        sink_ = std::move(sink);
        busy_ticks_ = std::max<timebase::Tick>(busy_ticks, 1);
        ack_ticks_ = std::max<timebase::Tick>(ack_ticks, 1);
    }

    void ParallelPort::strobe()
    {
        if (!online())
            return; // no printer, none selected, or none that can print: the byte goes nowhere
        if (busy())
        {
            ++ignored_;
            return;
        }
        sink_(data_);
        busy_left_ = busy_ticks_;
    }

    void ParallelPort::strobe_byte(uint8_t data)
    {
        data_ = data;
        strobe();
    }

    timebase::Tick ParallelPort::next_event() const
    {
        if (busy_left_)
            return now_ + busy_left_;
        if (ack_left_)
            return now_ + ack_left_;
        return CHIP_NO_EVENT;
    }

    void ParallelPort::advance_to(timebase::Tick t)
    {
        if (t <= now_)
            return;
        uint64_t ticks = t - now_;
        now_ = t;
        while (ticks)
        {
            if (busy_left_)
            {
                const uint64_t n = std::min(ticks, busy_left_);
                busy_left_ -= n;
                ticks -= n;
                if (!busy_left_)
                    ack_left_ = ack_ticks_; // done: ACK's pulse, BUSY held to its end
            }
            else if (ack_left_)
            {
                const uint64_t n = std::min(ticks, ack_left_);
                ack_left_ -= n;
                ticks -= n;
                if (!ack_left_)
                    irq_latch_ = true;
            }
            else
                break;
        }
    }
} // namespace ooe::emu
