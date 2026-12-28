#pragma once

/**
 * @file tl16c552a.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief TL16C552A: two 16550-class UARTs and a parallel port, the serial card's chip.
 * @version 0.2.0
 * @date 2026-11-28
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The serial card's one chip (hw/design.md, "the serial and parallel
 * card"): COM1 and COM2, each a UartChannel, and the LPT, a ParallelPort.
 * The card (serial_card.h) decodes the block and gives each its registers;
 * here a channel sees its own eight, in a PC's order:
 *
 *   0  RBR (read) / THR (write); DLL while LCR's DLAB (bit 7) is set
 *   1  IER, bits 0-3: data, THR empty, line status, modem status;
 *      DLM while DLAB is set
 *   2  IIR (read) / FCR (write, so never read back)
 *   3  LCR   4  MCR   5  LSR   6  MSR   7  SCR
 *
 * Written from the 16550 family's documented behaviour, not from any one
 * data sheet's text. Its rules:
 *
 * - The FIFOs (FCR bit 0) are 16 bytes each way; with them off the chip is
 *   a 16450, one byte each way. Changing FCR bit 0 empties both; bits 1 and
 *   2 empty the receive or the transmit FIFO (the shift registers run on).
 *   Bits 7-6 are the receive trigger, 1, 4, 8 or 14 bytes; bit 3 DMA mode 1.
 * - A byte's parity, framing and break flags travel with it through the
 *   FIFO and show in LSR (bits 2-4) when it reaches the top. LSR's bit 7 is
 *   set while any byte in the FIFO has one. Reading LSR clears bits 1-4.
 * - Overrun: a byte arriving with the receive FIFO full is lost, OE (LSR
 *   bit 1) is set and the FIFO's contents are kept. As a 16450 the new byte
 *   replaces the unread one, as there.
 * - The character timeout: with the FIFOs on, a byte waiting and nothing
 *   received or read for 4 character times, the data interrupt's timeout
 *   (IIR $0C) is raised; an RBR read clears it.
 * - IIR's priority: line status ($06) > data ($04) or timeout ($0C) > THR
 *   empty ($02) > modem status ($00); $01 none; bits 7-6 11 with the FIFOs
 *   on. What clears each: line status, an LSR read; data, the FIFO falling
 *   below the trigger; timeout, an RBR read; THR empty, an IIR read that
 *   reports it, or a THR write; modem status, an MSR read.
 * - Loopback (MCR bit 4): the transmitter's bytes come back to its own
 *   receiver, a character time after they leave the shift register; RTS
 *   reads back as CTS, DTR as DSR, OUT1 as RI and OUT2 as DCD; nothing
 *   reaches the host, and nothing from the host gets in.
 * - Reset (/RESET, the owner's answer 3, 2026-11-28: the backplane's reaches
 *   the chip): IER 0, IIR $01, FCR 0, LCR 0, MCR 0, LSR $60, both FIFOs
 *   empty. The divisor latches and SCR keep their values (power-up: 0, a
 *   divisor of 0 counted as 65,536).
 * - No automatic flow control: MCR's bit 5 reads 0, and RTS and CTS are
 *   software's to drive and read.
 *
 * Timing (phase B, B-3b): a character is (start + data + parity + stop) bits
 * of 16 clocks of the 1.8432 MHz crystal divided by the divisor. The crystal
 * is a clock domain of its own on the master tick (timebase.h: a clock is
 * 109,375 / 704 ticks), and the chip counts in 704ths of a tick, so a stream
 * is exact (no rounding drifts over it) and the line keeps real time at any
 * CPU clock: at 19,200 baud 8-N-1 a character is 4,261.4 cycles of the
 * 8.18 MHz CPU, at 115,200 710.2.
 *
 * The host side (UartChannel's "line side"): receive() is the waiting
 * sender, a terminal with flow control: a byte goes into the FIFO at once,
 * refused while the FIFO is full, RTS is low or loopback is on.
 * send_paced() is a sender with a clock: one byte a period, whatever the
 * chip holds, waiting before each byte while RTS is low if told to honour
 * it. A byte the CPU writes reaches the host as it is written; THRE, TEMT
 * and the FIFO's room still follow the line's rate.
 *
 * The parallel port (ParallelPort), at the LPT's three registers: data,
 * status (bit 7 not BUSY, 6 ACK high, 5 PE, 4 SLCT, 3 not ERROR, 2 the ACK
 * interrupt's latch, 0 while pending), control (bit 0 STROBE, 1 AUTOFD,
 * 2 INIT high, 3 SLIN, 4 the ACK interrupt's enable, 5 the direction:
 * data reads the port's input when set). Its host is a printer: STROBE
 * latches the byte, BUSY is held a while, then ACK pulses and BUSY clears.
 * With no printer, SLCT and the not-ERROR bit read 0. The port's line
 * (set_line()) can instead be a cable with nothing at its end, its status
 * inputs pulled up (BUSY, PE, SLCT and not-ERROR high, so status reads $78
 * and the IRQ latch), or a printer out of paper (BUSY, PE and SLCT high,
 * ERROR asserted: $70); a STROBE then prints nothing. A printer told to
 * honour SELECT IN (honour_select_in()) is deselected, SLCT low and its
 * strobes ignored, while control's SLIN bit (nSelectIn asserted) is clear.
 *
 * A UART's cable (set_cable()): with none, CTS, DSR, DCD and RI read
 * deasserted (an open RS-232 receiver reads as mark) and nothing sends.
 *
 * FOR THE BENCH (assumptions a real chip must confirm, hw/design.md):
 * 1. OUT2 (MCR bit 3) gates each channel's interrupt output, as on a PC's
 *    card: with it clear the channel's sources still show in IIR but INT is
 *    not driven.
 * 2. The timeout is exactly 4 character times at the current format.
 * 3. Setting IER's THR-empty bit while THRE is set raises that interrupt at
 *    once (the 16550's usual behaviour), rather than waiting for the next
 *    byte to leave.
 * 4. The chip has no automatic RTS/CTS flow control.
 * 5. The LPT's ACK interrupt latches at the end of ACK's pulse, shows as
 *    status bit 2 low and is cleared by a status read.
 *
 * Not modelled: the second wait state for back-to-back accesses (the
 * card's), break generation beyond LCR's bit (a break sent reaches nobody),
 * PE and ERROR changing, the LPT's input modes beyond the direction bit,
 * and a received byte's format checked against LCR's.
 */

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>

#include "timebase.h"
#include "serial_line.h"

namespace ooe::emu
{
    /// next_event()'s answer for a part waiting on nothing (Device::NO_EVENT's value).
    inline constexpr timebase::Tick CHIP_NO_EVENT = UINT64_MAX;

    /// (issue 126) The card around the chip, told of a host's call into it (the terminal's bytes and lines, a
    /// printer): `before`, catch the card up to now; after, ask its next event again (Device::catch_up_self(),
    /// reschedule()). Any host then sees the chip's timing as before, whether it keeps the IRQ line or not.
    class ChipHost
    {
    public:
        virtual void host_call(bool before) const = 0;

    protected:
        ~ChipHost() = default;
    };

    /// A host's call into the chip, from its start to its end (ChipHost); nested calls tell it once.
    class HostCall
    {
    public:
        HostCall(const ChipHost *host, unsigned &depth) : host_(host), depth_(depth)
        {
            if (depth_++ == 0 && host_)
                host_->host_call(true);
        }
        ~HostCall()
        {
            if (--depth_ == 0 && host_)
                host_->host_call(false);
        }
        HostCall(const HostCall &) = delete;
        HostCall &operator=(const HostCall &) = delete;

    private:
        const ChipHost *host_;
        unsigned &depth_;
    };

    /// One of the TL16C552A's two 16550-class UARTs.
    class UartChannel : public SerialLine
    {
    public:
        static constexpr uint32_t XTAL_HZ = 1'843'200;
        static constexpr unsigned FIFO = 16;

        // Registers (offset 0-7).
        static constexpr uint32_t RBR = 0, THR = 0, DLL = 0, IER = 1, DLM = 1, IIR = 2, FCR = 2, LCR = 3, MCR = 4,
                                  LSR = 5, MSR = 6, SCR = 7;
        static constexpr uint8_t IER_DATA = 0x01, IER_THRE = 0x02, IER_LINE = 0x04, IER_MODEM = 0x08;
        static constexpr uint8_t IIR_NONE = 0x01, IIR_LINE = 0x06, IIR_DATA = 0x04, IIR_TIMEOUT = 0x0C,
                                 IIR_THRE = 0x02, IIR_MODEM = 0x00, IIR_FIFOS = 0xC0;
        static constexpr uint8_t FCR_ENABLE = 0x01, FCR_RXRESET = 0x02, FCR_TXRESET = 0x04, FCR_DMA = 0x08;
        static constexpr uint8_t LCR_DLAB = 0x80, LCR_BREAK = 0x40, LCR_PARITY = 0x08;
        static constexpr uint8_t MCR_DTR = 0x01, MCR_RTS = 0x02, MCR_OUT1 = 0x04, MCR_OUT2 = 0x08, MCR_LOOP = 0x10;
        static constexpr uint8_t LSR_DR = 0x01, LSR_OE = 0x02, LSR_PE = 0x04, LSR_FE = 0x08, LSR_BI = 0x10,
                                 LSR_THRE = 0x20, LSR_TEMT = 0x40, LSR_FIFOERR = 0x80;
        static constexpr uint8_t MSR_DCTS = 0x01, MSR_DDSR = 0x02, MSR_TERI = 0x04, MSR_DDCD = 0x08,
                                 MSR_CTS = 0x10, MSR_DSR = 0x20, MSR_RI = 0x40, MSR_DCD = 0x80;

        // --- the CPU side ------------------------------------------------------
        uint8_t read(uint32_t reg);
        uint8_t peek(uint32_t reg) const;
        void write(uint32_t reg, uint8_t data);
        /// /RESET: the registers' reset values (above); the host's side is untouched.
        void reset();
        /// Time has reached master tick `t` (the card's catch-up).
        void advance_to(timebase::Tick t);
        /// (issue 126) The first tick at which advance_to() would change something with no access: a character
        /// shifted out, a paced byte in (or one to start), the receive timeout; or CHIP_NO_EVENT.
        timebase::Tick next_event() const;
        timebase::Tick now() const { return now_; }
        /// The crystal, and the unit the chip counts in: a clock is XTAL's ticks_per_cycle() (109,375 / 704
        /// ticks), so a 704th of a tick.
        static constexpr timebase::ClockDomain XTAL = *timebase::ClockDomain::rational({XTAL_HZ, 1});
        static constexpr uint64_t UNITS_PER_TICK = XTAL.ticks_per_cycle().den;
        static constexpr uint64_t UNITS_PER_CLOCK = XTAL.ticks_per_cycle().num;
        /// INT: a source pending and OUT2 set (bench assumption 1).
        bool irq() const { return pending() && (mcr_ & MCR_OUT2); }
        /// IIR bit 0 clear: some enabled source is pending.
        bool pending() const { return !(iir() & IIR_NONE); }
        /// RXRDY: mode 0 (or FIFOs off), a byte waiting; mode 1, from the trigger or a timeout until empty.
        bool rxrdy() const;
        /// TXRDY: mode 0 (or FIFOs off), the transmit FIFO empty; mode 1, room in it.
        bool txrdy() const;

        // --- the line side -------------------------------------------------------
        /// A byte from the waiting sender, with its line errors (LSR_PE, LSR_FE, LSR_BI) if any.
        /// @return false, not taken, while the FIFO is full, RTS is low or loopback is on
        bool receive(uint8_t byte, uint8_t errors);
        bool receive(uint8_t byte) override { return receive(byte, 0); }
        /// A break: a 0 byte with LSR_BI, as the chip receives the line held at space.
        bool receive_break() override { return receive(0, LSR_BI); }
        /// The console's terminal offers its keys whenever the line isn't in loopback: the UART receives
        /// whatever DTR says, and the waiting sender holds a key back while RTS is low (receive()), so keys
        /// typed while the machine starts (MCR 0 after /RESET) wait for the BIOS's set-up rather than go.
        bool listening() const override { return cable_ && !(mcr_ & MCR_LOOP); }
        /// Bytes on the paced line, after any still waiting there: one a period (`ticks_per_byte` master ticks,
        /// or 0 for the chip's own character time at each byte). `honour_rts`: the sender waits while RTS is low
        /// before starting each byte; a byte begun arrives whatever RTS does.
        void send_paced(const std::string &bytes, timebase::Tick ticks_per_byte = 0, bool honour_rts = false);
        size_t paced_waiting() const { return paced_.size(); }
        /// Bytes lost to an overrun (from either sender, or the loopback).
        uint64_t overruns() const { return overruns_; }
        /// Called with each byte the CPU transmits (not in loopback).
        void on_transmit(std::function<void(uint8_t)> f) override { transmit_ = std::move(f); }
        /// RTS and DTR as the host sees them (asserted); never in loopback.
        bool rts() const { return (mcr_ & (MCR_RTS | MCR_LOOP)) == MCR_RTS; }
        bool dtr() const { return (mcr_ & (MCR_DTR | MCR_LOOP)) == MCR_DTR; }
        /// The host's modem lines, asserted or not (a terminal: CTS, DSR and DCD asserted, RI not).
        void set_cts(bool on) { set_line(cts_, on); }
        void set_dsr(bool on) { set_line(dsr_, on); }
        void set_dcd(bool on) { set_line(dcd_, on); }
        void set_ri(bool on) { set_line(ri_, on); }
        /// A cable to a far end (true, the default: a terminal, CTS, DSR and DCD asserted), or none: every modem
        /// line deasserted and the terminal not listening (nothing typed reaches the UART).
        void set_cable(bool connected);
        bool cable() const { return cable_; }
        /// (issue 126) The card the host's calls above are told to (Tl16c552a::set_host()).
        void set_host(const ChipHost *host, unsigned *depth)
        {
            host_ = host;
            depth_ = depth;
        }

        // --- for tests and the debugger -----------------------------------------
        /// A character's master ticks at the current format and divisor, to the nearest.
        timebase::Tick period() const;
        uint8_t ier() const { return ier_; }
        uint8_t lcr() const { return lcr_; }
        uint8_t mcr() const { return mcr_; }
        uint8_t fcr() const { return fcr_; } ///< as last written, bits 1-2 cleared
        uint16_t divisor() const { return static_cast<uint16_t>(dll_ | dlm_ << 8); }
        unsigned rx_count() const { return static_cast<unsigned>(rx_.size()); }
        unsigned tx_count() const { return static_cast<unsigned>(tx_.size()); }
        unsigned trigger() const;

    private:
        const ChipHost *host_{nullptr};
        unsigned own_depth_{0};
        unsigned *depth_{&own_depth_};
        struct Rx
        {
            uint8_t byte;
            uint8_t errors;
        };
        bool fifos() const { return fcr_ & FCR_ENABLE; }
        unsigned depth() const { return fifos() ? FIFO : 1; }
        uint8_t iir() const;
        uint8_t lsr() const;
        uint8_t msr_lines() const;
        uint8_t mask() const { return static_cast<uint8_t>(0xFF >> (3 - (lcr_ & 3))); }
        /// A character's length in the chip's units (UNITS_PER_TICK a tick): the exact accumulator's.
        uint64_t char_units() const;
        void arrive(uint8_t byte, uint8_t errors);
        void reveal(); ///< the top byte's errors into LSR
        void start_tx();
        void tx_emptied() { thre_pending_ = true; }
        void set_line(bool &line, bool on);
        void lines_changed(uint8_t before);
        void update_rxrdy();
        void clear_rx();

        uint8_t ier_{0}, lcr_{0}, mcr_{0}, fcr_{0}, scr_{0}, dll_{0}, dlm_{0};
        uint8_t lsr_errors_{0}; ///< OE, and PE, FE, BI of a byte that reached the top, until LSR is read
        uint8_t deltas_{0};     ///< MSR bits 0-3
        uint8_t rbr_last_{0};
        bool thre_pending_{false};
        bool timeout_{false};
        bool rxrdy_latch_{false};
        std::deque<Rx> rx_;
        std::deque<uint8_t> tx_;
        bool shifting_{false};
        uint8_t shift_byte_{0};
        uint64_t shift_left_{0}; ///< units to the shift register's last stop bit
        uint64_t idle_{0};       ///< units since the receive FIFO last took or gave a byte
        bool cts_{true}, dsr_{true}, dcd_{true}, ri_{false};
        bool cable_{true};
        std::function<void(uint8_t)> transmit_;
        std::deque<uint8_t> paced_;
        timebase::Tick paced_period_{0}; ///< master ticks; 0: the chip's character time
        bool paced_honour_{false};
        bool paced_on_{false};     ///< a paced byte under way
        uint64_t paced_left_{0};   ///< its units to arrival
        uint64_t overruns_{0};
        timebase::Tick now_{0}; ///< the tick the channel has been brought to
    };

    /// The TL16C552A's parallel port, with a printer as its host.
    class ParallelPort
    {
    public:
        static constexpr uint32_t DATA = 0, STATUS = 1, CONTROL = 2;
        static constexpr uint8_t STATUS_IRQ = 0x04, STATUS_NERROR = 0x08, STATUS_SLCT = 0x10, STATUS_PE = 0x20,
                                 STATUS_ACK = 0x40, STATUS_NBUSY = 0x80;
        static constexpr uint8_t CTRL_STROBE = 0x01, CTRL_AUTOFD = 0x02, CTRL_INIT = 0x04, CTRL_SLIN = 0x08,
                                 CTRL_IRQEN = 0x10, CTRL_DIR = 0x20;
        /// The printer's default: busy 8.8 us, then ACK for 4.4 us, in master ticks (72 and 36 cycles of the
        /// 8.18 MHz CPU, the figures the emulator has always had).
        static constexpr timebase::Tick BUSY_TICKS = 2'520;
        static constexpr timebase::Tick ACK_TICKS = 1'260;

        uint8_t read(uint32_t reg);
        uint8_t peek(uint32_t reg) const;
        void write(uint32_t reg, uint8_t data);
        void reset();
        /// Time has reached master tick `t`.
        void advance_to(timebase::Tick t);
        /// (issue 126) BUSY's or ACK's end, or CHIP_NO_EVENT.
        timebase::Tick next_event() const;
        timebase::Tick now() const { return now_; }
        /// The ACK interrupt latched and enabled.
        bool irq() const { return irq_latch_ && (control_ & CTRL_IRQEN); }

        // --- the printer ------------------------------------------------------
        /// What is at the port's connector: a printer (attach()'s, or none: SLCT low), a cable with nothing at
        /// its end (the status inputs pulled up), or a printer out of paper.
        enum class Line : uint8_t
        {
            Printer,
            NoCable,
            PaperOut,
        };
        void set_line(Line line)
        {
            const HostCall call(host_, *depth_);
            line_ = line;
        }
        Line line() const { return line_; }
        /// The printer honours SELECT IN: deselected (SLCT low, strobes ignored) while SLIN is clear.
        void honour_select_in(bool on)
        {
            const HostCall call(host_, *depth_);
            honour_slin_ = on;
        }
        /// A printer on line, given each byte it takes, busy and then acknowledging for those master ticks;
        /// nullptr: none (SLCT low).
        void attach(std::function<void(uint8_t)> sink, timebase::Tick busy_ticks = BUSY_TICKS,
                    timebase::Tick ack_ticks = ACK_TICKS);
        /// A printer attached, on line and selected.
        bool online() const
        {
            return static_cast<bool>(sink_) && line_ == Line::Printer && (!honour_slin_ || (control_ & CTRL_SLIN));
        }
        bool busy() const { return busy_left_ != 0 || ack_left_ != 0; }
        /// What the port reads with the direction bit set.
        void set_input(uint8_t v) { input_ = v; }
        /// The byte latched, and a STROBE as the card's AUTOSTROBE makes one (a DMA grant).
        void strobe_byte(uint8_t data);
        /// Strobes the printer ignored, coming while it was BUSY.
        uint64_t ignored() const { return ignored_; }
        /// (issue 126) The card the host's calls above are told to (Tl16c552a::set_host()).
        void set_host(const ChipHost *host, unsigned *depth)
        {
            host_ = host;
            depth_ = depth;
        }

    private:
        const ChipHost *host_{nullptr};
        unsigned own_depth_{0};
        unsigned *depth_{&own_depth_};
        void strobe();

        uint8_t data_{0}, control_{0}, input_{0xFF};
        bool irq_latch_{false};
        std::function<void(uint8_t)> sink_;
        timebase::Tick busy_ticks_{BUSY_TICKS}, ack_ticks_{ACK_TICKS};
        timebase::Tick busy_left_{0}, ack_left_{0};
        timebase::Tick now_{0}; ///< the tick the port has been brought to
        uint64_t ignored_{0};
        Line line_{Line::Printer};
        bool honour_slin_{false};
    };

    /// The chip: COM1, COM2 and the LPT, brought up and reset together.
    class Tl16c552a
    {
    public:
        UartChannel &com(unsigned n) { return n ? com2_ : com1_; }
        const UartChannel &com(unsigned n) const { return n ? com2_ : com1_; }
        ParallelPort &lpt() { return lpt_; }
        const ParallelPort &lpt() const { return lpt_; }
        /// Time has reached master tick `t`.
        void advance_to(timebase::Tick t)
        {
            com1_.advance_to(t);
            com2_.advance_to(t);
            lpt_.advance_to(t);
        }
        /// (issue 126) The first of the three's next events.
        timebase::Tick next_event() const
        {
            return std::min({com1_.next_event(), com2_.next_event(), lpt_.next_event()});
        }
        void reset()
        {
            com1_.reset();
            com2_.reset();
            lpt_.reset();
        }
        /// (issue 126) The card a host's calls into the three are told to (ChipHost), once however they nest.
        void set_host(const ChipHost *host)
        {
            com1_.set_host(host, &depth_);
            com2_.set_host(host, &depth_);
            lpt_.set_host(host, &depth_);
        }

    private:
        UartChannel com1_, com2_;
        ParallelPort lpt_;
        unsigned depth_{0};
    };
} // namespace ooe::emu
