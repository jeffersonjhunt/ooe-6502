#pragma once

/**
 * @file sound_card.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The sound card's chips: two SIDs, and a 6510 of its own.
 * @version 0.1.0
 * @date 2026-10-25
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The sound card's chips: revision 3 (sound_card3.h, the card as a device)
 * uses this class as its SIDs, its 6510 and the 64 KB the 6510 sees, its
 * firmware (sound_fw.h) on the host's side of it; sidcheck, sid_file.h and
 * the tests drive it alone. No machine line builds it on the bus. Its
 * registers, as an offset into its 128 bytes:
 *
 *   $00-$1C SID A   $20-$3C SID B   $40 CTRL   $41 STATUS   $42 IEN
 *   $43-$44 RAMADDR   $45 RAMDATA   $46 MBOUT   $47 MBIN   the rest $FF
 *
 * The host's side: the SIDs' registers, the card's 64 KB through RAMADDR
 * and RAMDATA, and the mailbox. The card's side: its own 6510, an NMOS
 * 6502 with the undocumented opcodes (cpu6502.h), which runs while CTRL
 * RUN is set, one cycle per SID clock: PAL 985,248 Hz, or NTSC 1,022,727 Hz
 * with CTRL bit 0. Its map, modelled on the C64's:
 *
 *   $0000-$FFFF  the card's 64 KB
 *   $0000/$0001  the 6510's port: DDR and data, as on the C64. Bits 0-2
 *                bank $D000-$DFFF: I/O while bit 2 and bit 0 or 1 are high
 *                (inputs read high), RAM otherwise. An input bit reads 1,
 *                but 6 and 7, unconnected, hold what was last written, so
 *                DDR $2F with $37 reads $37 as on a C64. Writes to $00/$01
 *                go to the RAM under them too.
 *   $D011/$D012  with FRAMEEN bit 1 (below), the VIC-II's raster line, read
 *                only, from the card's frame: $D012 its low 8 bits, $D011
 *                bit 7 its ninth (the rest of $D011 reads 1); $FF without
 *   $D400        SID A, repeating every 32 bytes to $D7FF, except where
 *                SID B is: $D420-$D43F, or $D500-$D51F with CTRL bit 3
 *   $DC00        CIA 1, imitated: timer A ($DC04/$DC05), its interrupt
 *                ($DC0D) and control ($DC0E), repeating every 16 bytes
 *   $DE03/$DE04  FRAME and FRAMEEN: the card's frame interrupt, for the
 *                host's stub, and the raster line's switch (below)
 *   $DE00/$DE01  the mailbox and its status
 *   $DE02        STOP: any write clears CTRL RUN, so a one-shot hands the
 *                SIDs back to the host when done
 *
 * The rest of $D000-$DFFF (the rest of the VIC-II, colour RAM, CIA 2, the
 * rest of $DE00-$DFFF) reads $FF
 * and ignores writes while I/O is in. The timer counts down one each SID
 * clock and underflows after latch + 1 of them: it reloads from the latch,
 * sets ICR bit 0, and pulls the 6510's /IRQ while ICR's mask has bit 0.
 * CRA bit 0 starts it, bit 3 makes it one-shot, bit 4 loads the latch now.
 * Writing the latch's high byte while the timer is stopped loads it too.
 *
 * The frame: a C64's, 19,656 SID clocks PAL (312 lines of 63) or 17,095
 * NTSC (263 of 65), counted while RUN is set from the 6510's reset, whether
 * it uses it or not (it stops with the 6510); the raster line above is
 * where in it the clock is. Its interrupt is
 * the card's own, for the host's player stub (sid_file.h), at addresses the
 * C64 leaves free so a tune can't turn it on by accident: $DE03 FRAME bit 0
 * latches at each frame's start and a 1 written there clears it, bit 7 reads
 * 1 while it pulls /IRQ (the other bits read 0); $DE04 FRAMEEN bit 0 lets it,
 * and bit 1 shows the raster line at $D011/$D012. The stub sets bit 1 for
 * a PSID only: an RSID expects a whole C64, and one that gets past a raster
 * wait it can't otherwise pass may go on to what the card lacks and jam.
 *
 * CTRL RESET resets the 6510 (its vector at $FFFC in the card's RAM), the
 * CIA and the frame (FRAMEEN clear, the frame starting over). The usual start: RUN = 0, load the code through RAMDATA, write the
 * reset vector, then CTRL = RUN | RESET. Time (phase B, B-3b): the card is a
 * timed device on the master tick (advance_to()); its crystal, PAL or NTSC
 * (CTRL), is a clock domain of its own (timebase.h), counted from where it
 * was last chosen, so the card keeps its own clock's time whatever the
 * host's, with nothing carried; advance_clocks() runs it by its own clocks.
 *
 * SIDs. A host write to $00-$1C goes to SID A, unless CTRL RUN is set: the
 * card's 6510 owns the chips then, and the write is dropped. With CTRL BOTH,
 * a write to SID A also goes to SID B, from either side. Reads always work:
 * the card answers the 25 write-only registers from what was last written to
 * each, and $19-$1C (POTX, POTY, OSC3, ENV3) from the chip (sid.h): no
 * paddles are connected, so POTX and POTY read $FF; OSC3 and ENV3 are voice
 * 3's waveform and envelope, as of that clock. The chips run from the SID
 * clock whether the 6510 runs or not, and are brought up to date whenever
 * they are written or read (by either side, or the debugger), so a quiet
 * card costs nothing. The RP2350 forwards a write at once in the
 * emulator, so STATUS BUSY never sets.
 *
 * RAM. RAMADDR is the next address; a RAMDATA access, read or write, moves
 * it on, wrapping at 64 KB.
 *
 * Mailbox. Two one-byte boxes. MBOUT puts a byte in the card's box (STATUS
 * bit 1 until the card takes it; a second write replaces the first). The
 * card's byte waits in MBIN (STATUS bit 2), and reading MBIN empties it.
 * With IEN bit 2, a byte waiting in MBIN interrupts (irq(), STATUS bit 7).
 * The card sees the same two boxes from its side: $DE00 reads the
 * host's byte and writes its own; $DE01 bit 0 is "a byte from the host
 * waiting", bit 1 "my byte not yet taken".
 *
 * Audio. With set_audio_rate(), the card also makes the SIDs' sound
 * (sid.h's output stage) at that rate, stereo: SID A left, SID B right (a
 * mono tune plays on both with CTRL BOTH). Each sample averages the chips'
 * output over the SID clocks it spans, then a high-pass at 16 Hz takes out
 * the DC, as the C64's output capacitor does, and the result is scaled by
 * 1/8 (a voice at full envelope peaks at about -18 dBFS: room for three,
 * resonance and the 6581's DC steps) and clipped to -1..1. Samples wait, at most half a
 * second of them, oldest dropped first, until take_audio() collects them;
 * that brings the chips up to now first. Of a backlog over two seconds
 * (nobody collecting), only the last second is made: the rest, whose
 * samples would be dropped, is clocked in bulk. Off (rate 0, the default)
 * the chips are clocked in bulk and nothing is made. The model, 6581 or 8580,
 * is the replacement chips' jumper (set_model()), not a register.
 *
 * /RESET (reset()) stops the card's 6510 and silences the SIDs (their
 * registers cleared, as the SID's /RES pin does), resets the CIA and the
 * 6510's port, and empties the mailbox; the card's RAM keeps its contents.
 */

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

#include "emu_build_config.h" // EMU_FAULT_HOOKS, by the variant (cmake/variants.cmake)
#include "bus.h"
#include "cpu6502.h"
#include "device.h"
#include "timebase.h"
#include "sid.h"

namespace ooe::emu
{
    class SoundCard : public Device
    {
    public:
        static constexpr unsigned SID_REGS = 29;       ///< $00-$1C
        static constexpr size_t RAM_BYTES = 0x10000;

        enum Reg : uint8_t
        {
            SID_A = 0x00,
            SID_B = 0x20,
            CTRL = 0x40,
            STATUS = 0x41,
            IEN = 0x42,
            RAMADDR = 0x43, ///< low byte; $44 high
            RAMDATA = 0x45,
            MBOUT = 0x46,
            MBIN = 0x47,
        };
        /// The SID's read-only registers.
        static constexpr uint8_t POTX = 0x19, POTY = 0x1A, OSC3 = 0x1B, ENV3 = 0x1C;
        static constexpr uint8_t SID_MODE_VOL = 0x18; ///< filter mode and volume
        static constexpr uint8_t CTRL_NTSC = 0x01, CTRL_RUN = 0x02, CTRL_RESET = 0x04, CTRL_SID_B_D500 = 0x08,
                                 CTRL_BOTH = 0x10;
        static constexpr uint8_t STATUS_BUSY = 0x01, STATUS_TO_CARD = 0x02, STATUS_TO_HOST = 0x04,
                                 STATUS_IRQ = 0x80;
        static constexpr uint8_t IEN_MAILBOX = 0x04;
        /// $DE01, the card's view of the mailbox.
        static constexpr uint8_t CARD_FROM_HOST = 0x01, CARD_UNTAKEN = 0x02;
        static constexpr uint32_t PAL_HZ = 985'248, NTSC_HZ = 1'022'727;
        /// CIA 1's registers the card imitates (offsets from $DC00).
        static constexpr uint8_t CIA_TA_LO = 0x04, CIA_TA_HI = 0x05, CIA_ICR = 0x0D, CIA_CRA = 0x0E;
        /// The frame interrupt's registers ($DE03 FRAME, $DE04 FRAMEEN) and the frame in SID clocks and lines.
        static constexpr uint16_t CARD_FRAME = 0xDE03, CARD_FRAME_EN = 0xDE04;
        static constexpr uint8_t FRAMEEN_IRQ = 0x01, FRAMEEN_RASTER = 0x02;
        static constexpr uint32_t FRAME_PAL = 19'656, FRAME_NTSC = 17'095, LINES_PAL = 312, LINES_NTSC = 263;
        static constexpr uint8_t CRA_START = 0x01, CRA_ONE_SHOT = 0x08, CRA_LOAD = 0x10;

        SoundCard();
        ~SoundCard() override;
        SoundCard(const SoundCard &) = delete;
        SoundCard &operator=(const SoundCard &) = delete;
        /// The master tick the card has been brought to.
        timebase::Tick time() const { return at_; }
        /// `n` of the card's own SID clocks on (a card on its own: a .sid player's, a test's).
        void advance_clocks(uint64_t n) { advance_to(from_ + sid_.time_of(counted_ - from_clocks_ + n)); }
        /// /RESET: the 6510 stopped, the SIDs silent, the mailbox empty. RAM stays.
        void reset();
        void bus_reset() override { reset(); }
        /// Make sound at `rate` samples a second (0: none, the default).
        void set_audio_rate(uint32_t rate);
        uint32_t audio_rate() const { return audio_rate_; }
        /// The SIDs' model, both chips (a jumper on the card). Kept through resets.
        void set_model(Sid::Model m);
        /// Up to `max_frames` stereo frames (left, right) made since the last call, oldest first,
        /// into `out`; the chips are brought up to now first. @return frames copied
        size_t take_audio(float *out, size_t max_frames);
        /// Leave voices of SID `chip` out of the sound (Sid::set_muted()).
        void set_muted(unsigned chip, uint8_t voices)
        {
            catch_up();
            chips_[chip & 1].set_muted(voices);
        }
        /// Frames waiting, the chips brought up to now.
        size_t audio_frames() const
        {
            catch_up();
            return audio_.size() / 2;
        }

        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override;
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        /// A byte waiting in MBIN with IEN bit 2.
        bool irq() const override;
        bool timed() const override { return true; }
        void advance_to(timebase::Tick t) override;

        // The card's side: what its 6510 reaches ($DE00, $DE01, $D400)
        /// $DE00 read: the host's byte, taking it; -1 if none is waiting.
        int card_receive();
        /// $DE00 write: a byte for the host, in MBIN (replacing one not yet taken).
        void card_send(uint8_t byte);
        /// $DE01.
        uint8_t card_status() const;
        /// A write to SID `chip` (0 = A, 1 = B) register `reg`, from the card's
        /// side; with CTRL BOTH, a write to A goes to B too.
        void sid_write(unsigned chip, unsigned reg, uint8_t data);
        /// A read of SID `chip` register `reg`, as the chip answers it: the
        /// read-only four live, the rest as last written.
        uint8_t sid_read(unsigned chip, unsigned reg) const;

        uint8_t ctrl() const { return ctrl_; }
        /// SID `chip`'s registers as written: kept up to date.
        const std::array<uint8_t, SID_REGS> &sid(unsigned chip) const { return written_[chip & 1]; }
        /// A SID register written by the card's own logic (revision 3's firmware, sound_card3.h, which uses this
        /// card as its chips), on its clock now, whether the 6510 runs or not; as a write of the 6510's lands.
        void chip_write(unsigned chip, unsigned reg, uint8_t data) { sid_write(chip & 1, reg & 0x1F, data); }
        /// The card's own logic's setting (revision 3's, for a one-SID tune): the 6510's reads of $D400-$D7FF all
        /// answered by SID A, as SID A's mirrors on a C64 (its writes keep the decode). Off by default; /RESET
        /// leaves it.
        void set_reads_from_a(bool on) { reads_from_a_ = on; }
        /// The card's own logic's reset for a tune's start (revision 3's): reset() but, with `keep_b`, SID B and
        /// its registers as they are (a one-SID tune takes SID A alone; SID B may be playing the firmware's voices).
        void reset_for_tune(bool keep_b);
        /// SID `n` as of now: its voices' oscillators and envelopes.
        const Sid &chip(unsigned n) const
        {
            catch_up();
            return chips_[n & 1];
        }
        /// SID clocks since power-up, whether the 6510 ran or not.
        uint64_t sid_clocks() const { return now(); }
        std::array<uint8_t, RAM_BYTES> &ram() { return ram_; }
        const std::array<uint8_t, RAM_BYTES> &ram() const { return ram_; }
#ifdef EMU_FAULT_HOOKS
        /// Test-only (hw/diag.md, answer 8; D2): a fault in the card's RAM. The byte at `addr` reads as
        /// (byte AND `and_mask`) OR `or_mask`, for every reader alike: the host's RAMDATA and the 6510's own;
        /// writes store as ever. clear_ram_fault() takes it off. Compiled only into the native test build
        /// (EMU_FAULT_HOOKS: the testhooks variant, cmake/variants.cmake), never the WebUI's.
        void set_ram_fault(uint16_t addr, uint8_t and_mask, uint8_t or_mask)
        {
            fault_on_ = true;
            fault_addr_ = addr;
            fault_and_ = and_mask;
            fault_or_ = or_mask;
        }
        void clear_ram_fault() { fault_on_ = false; }
#endif
        /// Tests: each SID chip's own output, before the output stage's high-pass and the mix: for every audio
        /// sample made from now on (true; false stops and drops them), chip A's then chip B's average over the
        /// sample's clocks. Only while an audio rate is set (no samples are made at rate 0). For the corpus's
        /// recorder (test_sid_corpus, SID_RECORD) and revision 3's mixer; off from the start, and /RESET leaves it.
        void set_chip_tap(bool on)
        {
            catch_up(); // what went before, untapped
            chip_tap_on_ = on;
            chip_tap_.clear();
        }
        /// The samples recorded since the last call, chip A then chip B; emptied.
        std::vector<float> take_chip_tap()
        {
            catch_up();
            std::vector<float> out;
            out.swap(chip_tap_);
            return out;
        }
        /// Times CTRL RESET was written.
        unsigned cpu_resets() const { return cpu_resets_; }
        /// The card's 6510, for the debugger.
        const Cpu6502 &cpu() const { return cpu_; }
        /// What the card's 6510 sees, for disassembly.
        const Bus &cpu_bus() const { return bus_; }
        /// Watch the card's 6510's bus cycles (not owned; nullptr to stop).
        void set_cpu_observer(CycleObserver *observer) { cpu_.set_observer(observer); }
        /// $D000-$DFFF is I/O to the card's 6510 now, by its port.
        bool io_visible() const { return io_in(); }
        /// The SID clock CTRL picks.
        uint32_t sid_hz() const { return ctrl_ & CTRL_NTSC ? NTSC_HZ : PAL_HZ; }
        /// The 6510's port: DDR ($00) and data ($01), as written.
        uint8_t port_ddr() const { return ddr_; }
        uint8_t port_data() const { return port_; }
        /// CIA 1's timer A: its counter and latch, and whether it is running.
        uint16_t timer() const { return cia_counter_; }
        uint16_t timer_latch() const { return cia_latch_; }
        bool timer_running() const { return cia_cra_ & CRA_START; }
        /// ICR's flags as they stand (bit 0: timer A underflowed), without acknowledging them.
        uint8_t timer_flags() const { return cia_flags_; }
        /// The frame interrupt: FRAME's latch (bit 0) and FRAMEEN's enable (bit 0).
        uint8_t frame_flags() const { return vic_flags_; }
        bool frame_enabled() const { return vic_mask_ & FRAMEEN_IRQ; }
        /// $D011/$D012 read the raster line (FRAMEEN bit 1).
        bool raster_shown() const { return vic_mask_ & FRAMEEN_RASTER; }
        /// The raster line the frame is on (what $D012/$D011 read with FRAMEEN bit 1).
        unsigned raster_line() const;

    private:
        /// What the card's 6510 sees.
        class CardBus : public Bus
        {
        public:
            explicit CardBus(SoundCard &card) : card_(card) {}
            uint8_t read(uint16_t addr) override { return card_.card_read(addr); }
            void write(uint16_t addr, uint8_t data) override { card_.card_write(addr, data); }
            uint8_t peek(uint16_t addr) const override { return card_.card_peek(addr); }

        private:
            SoundCard &card_;
        };

        uint8_t ram_byte() { return ram_at(ram_addr_++); }
        /// The card's RAM at `addr`, as a reader sees it (a test's fault applied: set_ram_fault()).
        uint8_t ram_at(uint16_t addr) const
        {
#ifdef EMU_FAULT_HOOKS
            if (fault_on_ && addr == fault_addr_)
                return static_cast<uint8_t>((ram_[addr] & fault_and_) | fault_or_);
#endif
            return ram_[addr];
        }
        bool io_in() const;
        uint8_t card_read(uint16_t addr);
        uint8_t card_peek(uint16_t addr) const;
        void card_write(uint16_t addr, uint8_t data);
        /// Which SID (0 or 1) answers $D400-$D7FF address `addr`.
        unsigned sid_at(uint16_t addr) const;
        void cia_reset();
        void cia_tick(unsigned cycles);
        uint8_t cia_read(unsigned reg);
        void cia_write(unsigned reg, uint8_t data);
        bool cia_irq() const { return cia_flags_ & cia_mask_ & 0x01; }
        bool vic_irq() const { return vic_flags_ & vic_mask_ & 0x01; }
        /// The frame's clock: a frame each FRAME_PAL or FRAME_NTSC SID clocks.
        void vic_tick(unsigned cycles);
        void reset_cpu();
        uint64_t now() const;
        /// Clock the SIDs up to now(). Const: the debugger looks through peek().
        void catch_up() const;
        /// `clocks` SID clocks through the output stage, into audio_.
        void render(uint64_t clocks) const;
        void tune_clocks();

        mutable std::array<Sid, 2> chips_{};
        bool reads_from_a_{false}; ///< set_reads_from_a()
        mutable uint64_t sids_at_{0}; ///< the SID clock the chips have been clocked to
        uint32_t audio_rate_{0};
        mutable std::deque<float> audio_;          ///< left, right, ...: trimmed at the front
        mutable double sum_l_{0}, sum_r_{0};       ///< this sample's output so far
        mutable uint64_t sample_clocks_{0};        ///< and its clocks so far
        mutable uint64_t sample_length_{0};        ///< the clocks this sample spans
        mutable uint64_t sample_phase_{0};         ///< SID Hz owed to the next sample's length
        mutable std::array<float, 2> hp_in_{}, hp_out_{};
        float hp_pole_{0};
        std::array<uint8_t, RAM_BYTES> ram_{};
#ifdef EMU_FAULT_HOOKS
        bool fault_on_{false}; ///< set_ram_fault()'s, test-only
        uint16_t fault_addr_{0};
        uint8_t fault_and_{0xFF}, fault_or_{0};
#endif
        uint8_t ctrl_{0};
        uint8_t ien_{0};
        uint16_t ram_addr_{0};
        uint8_t to_card_{0}, to_host_{0};
        bool to_card_full_{false}, to_host_full_{false};
        unsigned cpu_resets_{0};
        bool chip_tap_on_{false};
        mutable std::vector<float> chip_tap_; ///< set_chip_tap()'s: render() is const, as the SIDs' catch-up
        /// Each SID's registers as written ($00-$18; the read-only four 0).
        std::array<std::array<uint8_t, SID_REGS>, 2> written_{};

        CardBus bus_{*this};
        Cpu6502 cpu_;
        /// The crystal from now on (CTRL's NTSC, or reset): counted from here.
        void retime();
        timebase::Tick at_{0};       ///< the master tick the card has been brought to
        timebase::ClockDomain sid_{*timebase::ClockDomain::rational({PAL_HZ, 1})}; ///< the crystal
        timebase::Tick from_{0};     ///< where it was chosen
        uint64_t from_clocks_{0};    ///< SID clocks counted by then
        uint64_t counted_{0};        ///< SID clocks counted, to at_
        timebase::Tick next_clock_{0}; ///< the tick the next SID clock is whole at
        int64_t owed_{0};   ///< SID clocks the 6510 is behind (negative: ahead)
        uint64_t clock_{0}; ///< SID clocks passed, to the end of the 6510's last instruction
        uint64_t step_start_{0};
        bool in_step_{false};
        uint8_t ddr_{0}, port_{0};
        uint16_t cia_latch_{0xFFFF}, cia_counter_{0xFFFF};
        uint8_t cia_cra_{0}, cia_flags_{0}, cia_mask_{0};
        uint32_t vic_count_{0}; ///< SID clocks to the next frame (0: a frame from now)
        uint8_t vic_flags_{0}, vic_mask_{0};
    };
} // namespace ooe::emu
