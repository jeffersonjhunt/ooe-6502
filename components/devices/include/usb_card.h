#pragma once

/**
 * @file usb_card.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The backplane's USB card (module ID B): keyboard, mouse, game port and speaker.
 * @version 0.6.0
 * @date 2026-12-10
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md ("USB card registers") is the spec. Registers at $C580:
 *
 *   $00 KEY  $01 KEYCLR  $02 MODS  $03 EVCOUNT  $04 EVENT  $05 LEDS  $06 REPEAT  $07 KBCFG
 *   $10 MCTRL  $11 MBTN  $12-$13 MX  $14-$15 MY  $16 MWHEEL  $17-$18 MAXX  $19-$1A MAXY
 *   $20 GAME  $21 PTRIG  $22-$25 PADDLE0-3  $26 SPKR
 *   $30 IEN  $31 ISR  $32 DEVICES  $7C FWMAJ  $7D FWMIN  $7E FWFEAT  $7F ID
 *
 * The host side is what the RP2350 hears over USB: key() takes HID usage
 * codes (modifiers $E0-$E7 included), the mouse takes movement, a position,
 * buttons and the wheel, and the game port takes paddle settings and buttons.
 * queue_key() is key() at the keyboard's pace: one change per 8 ms polling
 * interval of CPU time, as reports arrive over USB. A queued press that
 * makes a character also waits, up to TAKE_MS, until the machine has taken
 * the last one (KEYCLR): KEY holds one character, as the Apple's latch
 * does, and a burst (a paste, a page typing for a test) must not overwrite
 * it while the software is busy. A lone key is never held back.
 * queue_typed() queues one character of text the same way, its case exact:
 * a letter's Shift is decided as its turn comes, from the card's own Caps
 * Lock (caps_lock(), not its light, which on the unversioned card and
 * firmware 1.0 is software's), so the letter comes out as asked whatever
 * Caps Lock is then.
 *
 * Keyboard. Every press and release goes into the raw event FIFO (128 bytes:
 * usage, then flags, bit 7 = release; a full FIFO drops the event whole),
 * which requests DMA while not empty (reaching /DREQ only if its machine
 * line says `drq`; the backplane's doesn't). Presses that mean a character also go to
 * KEY, cooked in the US layout with the Apple's conventions: the strobe in
 * bit 7, arrows $08 $15 $0A $0B, Delete $7F, Ctrl with $40-$5F giving $00-$1F
 * and with $60-$7E the same (Ctrl-` NUL, Ctrl-{ ESC), as a terminal cooks them,
 * and Caps Lock on letters only (on at power-up, as a IIe is usually left).
 * KEY holds one character, as on the Apple: a new one replaces it. The last
 * key pressed repeats while held: after (REPEAT bits 4-5 + 1) x 250 ms, every
 * (bits 0-3 + 1) x 33 ms; REPEAT resets to $10. With KBCFG bit 7 set,
 * Pause/Break pulls /NMI (take_nmi()).
 *
 * Mouse. Relative mode adds movement up; absolute mode (MCTRL bit 0) keeps a
 * position clamped to MAXX, MAXY (a new limit clamps it at once, on its
 * high byte's write: low byte first). Reading MX's low byte latches MX, MY and
 * MWHEEL together, and in relative mode starts the next sums at 0. A host
 * that has only a pointer (a window's, a tablet's) gives points, mouse_to():
 * in absolute mode the point is the position; in relative mode the move from
 * the host's last point is the movement, not held to MAXX, MAXY, which are
 * absolute mode's limits. The first point after power-on, /RESET or a change
 * of mode only says where the host's pointer is: no jump from wherever the
 * card was. In either mode the position follows the point, clamped, so a
 * program that turns absolute mode on finds the pointer where the host has it.
 *
 * MBTN holds only the buttons' state now, and the interrupt says only that
 * something changed, so a program sees a change by reading MBTN after it. A
 * host can send a press and its release with no machine time between them (a
 * slow page runs the machine between frames, and both land in one gap): the
 * machine would see only the release, and the click would be lost. A real
 * mouse reports at most once a millisecond, so mouse_buttons() keeps the same
 * guarantee: a change is made at once only if the machine has read MBTN since
 * the last one and BUTTON_POLL_MS has passed since it; otherwise it waits in a
 * queue, and the queue's changes are made in order, each with its interrupt,
 * on the same terms. A change nobody reads holds the next back BUTTON_TAKE_MS
 * at most, so a program that never reads MBTN still has the host's buttons at
 * once at a person's pace. The queue holds BUTTONS_QUEUED states; past that,
 * the newest takes the last one's place, so the card always ends with the
 * host's buttons, and only clicks in between are lost. Movement and the wheel
 * are summed as ever, at once: the latch (MX) is what keeps them.
 *
 * Game port. PTRIG starts the 558: each paddle's GAME bit is 1 for about
 * 11 us per count of its setting, in real time (the master tick). PADDLE0-3 are
 * the settings themselves, as the RP2350 measures them. SPKR toggles the
 * speaker on any access (speaker_toggles() counts them).
 *
 * Speaker. A flip-flop driving a speaker, as on the Apple II: software makes
 * a tone by toggling it in a timed loop. With set_audio_rate(), the card
 * notes each toggle's master tick and turns them into samples at that rate
 * (a clock domain of its own, so no sample drifts): each sample is the
 * flip-flop's level (+-SPEAKER_LEVEL) averaged over the ticks it spans, then a high-pass at 20 Hz, as the speaker's coupling
 * capacitor lets a held level die away, so a speaker left on clicks once
 * and goes quiet. take_audio() collects them (mono), up to half a second
 * waiting, the oldest dropped first. A toggle lands on the tick the card
 * has been brought up to: the start of the access's cycle on the bus (in
 * Apple II mode, through apple_io.h, where the bus last caught it up: the
 * end of the instruction before).
 *
 * Time (phase B, B-3b): the card keeps the master tick (advance_to(), the
 * bus's timeline.h). Key repeat, the HID poll and the wait for a character
 * to be taken are milliseconds, the paddles' timer microseconds, each
 * rounded up to a tick, so they keep real time at any CPU clock; the bus
 * catches the card up at every IRQ check, as before.
 *
 * Interrupts: a key event (a press or release, whether the FIFO has room for
 * it or not, or a repeat), mouse change, game button change or device change
 * sets its ISR bit whether IEN enables it or not; irq() is ISR & IEN, which
 * pulls bit 3 of IRQH. Write 1s to ISR to clear. A keyboard and a mouse are
 * connected from power on (DEVICES).
 *
 * In Apple II mode the IIe's addresses reach the card through the north
 * bridge (apple_io.h): KEY, KEYCLR, SPKR, the game port, and Open and Closed
 * Apple (apple_keys()) on buttons 0 and 1. Ctrl-Delete is the IIe's
 * Ctrl-Reset: the card pulses /RESET (take_reset()), in either mode.
 *
 * Revision 2, the OO-2's (`usb ... rev=2`; oo-2's hw/design.md, "The USB card"), at the OO-2's block ($F8B000),
 * ID $B2, adds four gamepads, the rest carried:
 *
 *   $40-$47 PAD0-PAD3  16 bits each, low byte first, 1 pressed: bit 0 up, 1 down, 2 left, 3 right, 4 A, 5 B,
 *                      6 X, 7 Y, 8 L, 9 R, 10 Select, 11 Start; 12-15 0. Reading the low byte latches the high
 *   $48     PADS       bit n: pad n is connected
 *
 * IEN and ISR's bit 4 is a gamepad's change, DEVICES's bit 2 a gamepad connected, and a pad plugged in or out sets
 * ISR's bit 3, as any device does. The host side: plug_pad() takes the lowest free number, as a pad plugged in
 * does, and keeps it until unplug_pad(); connect_pad() a number of the host's choosing (a power cycle putting back
 * what was plugged in); set_pad() its state. The pads are the host's: /RESET leaves them. Revision 1 has none:
 * $40-$48 read $FF, the host's pads are ignored, DEVICES's bit 2 stays 0.
 *
 * (Revision 3, `usb ... rev=3`, ID $B3, Caps Lock in KBCFG's bit 6, was kit oo2/0.10's alone: withdrawn on
 * 2026-12-05, before any release, since a firmware feature shouldn't spend an ID revision (the owner), and retired
 * with that kit. Caps Lock is firmware 1.1's, below. leds() is the lights as they show.)
 *
 * The firmware, on revision 2 (`usb ... rev=2 fw=1.0` or `fw=1.1`; oo-2's hw/design.md, "A card's firmware version
 * and features" and "The USB card's firmware", the owner's of 2026-12-05). Without `fw=`
 * the card is the unversioned one of the kits oo2/0.1-oo2/0.9: $7C-$7E and $08 read $FF. With it, the ID stays $B2:
 *
 *   $7C FWMAJ  $7D FWMIN  the firmware's version: 1.0, 1.1 or 1.2
 *   $7E FWFEAT           its features: bit 0 FW_CAPS on 1.1, 0 on 1.0 and 1.2
 *   $08 LOCKS            (FW_CAPS) bit 0 Caps Lock: read, its state; written, sets it, and its light. Bits 1-7 read 0
 *
 * With FW_CAPS the card drives Caps Lock's light itself, from its own state, as a PC keyboard's controller does: lit
 * at power-up, toggled with the key, set by LOCKS. LEDS's bit 1 is ignored for it; KBCFG is revision 2's (masked
 * $8F), its bit 6 not Caps Lock, so a whole-byte write of KBCFG (BIOS 0.9, OODOS 2.0's input group) leaves Caps Lock
 * alone. /RESET leaves Caps Lock, and so LOCKS. Writes to $7C-$7E are dropped.
 *
 * Firmware 1.2 (`fw=1.2`, kit oo2/0.14; oo-2 issue 34, the owner's of 2026-12-20) keeps no Caps Lock: Caps Lock is
 * the keyboard's and the computer's, not the card's. Letters are cooked by Shift and Ctrl alone; the Caps Lock key
 * is a key like any other (its events, no character); LEDS's bit 1 is only a light, as written; FWFEAT's bit 0 is
 * clear and LOCKS reads $FF.
 */

#include <array>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

#include "device.h"
#include "timebase.h"

namespace ooe::emu
{
    class UsbCard : public Device
    {
    public:
        static constexpr uint8_t MODULE = 0xB;
        static constexpr uint8_t ID = MODULE << 4 | 1; ///< +$7F: type (module ID) and revision; the OO-1's
        static constexpr uint8_t ID_V2 = MODULE << 4 | 2; ///< the OO-2's: four gamepads
        /// The firmware (`fw=`), major << 8 | minor: none (the unversioned card), 1.0, 1.1 (Caps Lock, FW_CAPS), 1.2
        /// (no Caps Lock in the card).
        static constexpr unsigned FW_NONE = 0, FW_1_0 = 0x0100, FW_1_1 = 0x0101, FW_1_2 = 0x0102;

        enum Reg : uint8_t
        {
            KEY = 0x00,
            KEYCLR = 0x01,
            MODS = 0x02,
            EVCOUNT = 0x03,
            EVENT = 0x04,
            LEDS = 0x05,
            REPEAT = 0x06,
            KBCFG = 0x07,
            LOCKS = 0x08, ///< firmware 1.1 (FW_CAPS): Caps Lock
            MCTRL = 0x10,
            MBTN = 0x11,
            MX = 0x12,
            MY = 0x14,
            MWHEEL = 0x16,
            MAXX = 0x17,
            MAXY = 0x19,
            GAME = 0x20,
            PTRIG = 0x21,
            PADDLE0 = 0x22,
            SPKR = 0x26,
            IEN = 0x30,
            ISR = 0x31,
            DEVICES = 0x32,
            PAD0 = 0x40, ///< revision 2: PAD0-PAD3, two bytes each
            PADS = 0x48, ///< revision 2
            FWMAJ = 0x7C, ///< the firmware's version and features ($FF without fw=)
            FWMIN = 0x7D,
            FWFEAT = 0x7E,
            ID_REG = 0x7F,
        };
        static constexpr uint8_t STROBE = 0x80;
        static constexpr uint8_t IRQ_KEY = 0x01, IRQ_MOUSE = 0x02, IRQ_GAME = 0x04, IRQ_DEVICE = 0x08;
        static constexpr uint8_t IRQ_PAD = 0x10; ///< revision 2: a gamepad changed
        static constexpr uint8_t DEV_KEYBOARD = 0x01, DEV_MOUSE = 0x02, DEV_PAD = 0x04;
        // A pad's bits (PADn), in our own order: the d-pad, then a SNES-style pad's buttons.
        static constexpr uint16_t PAD_UP = 0x0001, PAD_DOWN = 0x0002, PAD_LEFT = 0x0004, PAD_RIGHT = 0x0008,
                                  PAD_A = 0x0010, PAD_B = 0x0020, PAD_X = 0x0040, PAD_Y = 0x0080, PAD_L = 0x0100,
                                  PAD_R = 0x0200, PAD_SELECT = 0x0400, PAD_START = 0x0800, PAD_ALL = 0x0FFF;
        static constexpr unsigned PADS_MAX = 4;
        static constexpr uint8_t RELEASE = 0x80; ///< EVENT flags
        static constexpr uint8_t NMI_ON_PAUSE = 0x80, ABSOLUTE = 0x01;
        static constexpr uint8_t FW_CAPS = 0x01;  ///< FWFEAT, firmware 1.1: Caps Lock in LOCKS, its light the card's
        static constexpr uint8_t LK_CAPS = 0x01;  ///< LOCKS: Caps Lock
        static constexpr uint8_t LED_NUM = 0x01, LED_CAPS = 0x02, LED_SCROLL = 0x04; ///< the lights (leds())
        static constexpr size_t FIFO_BYTES = 128;

        /// HID usages the card treats specially.
        static constexpr uint8_t CAPS_LOCK = 0x39, PAUSE = 0x48, DELETE = 0x4C, LEFT_CTRL = 0xE0, LEFT_SHIFT = 0xE1;

        /// `revision` 1 (the OO-1's) or 2 (the OO-2's, with the gamepads); `firmware` FW_NONE, FW_1_0, FW_1_1 or
        /// FW_1_2, revision 2's alone (any other is FW_NONE).
        explicit UsbCard(unsigned revision = 1, unsigned firmware = FW_NONE)
            : rev_(revision == 2 ? 2 : 1),
              fw_(rev_ == 2 && (firmware == FW_1_0 || firmware == FW_1_1 || firmware == FW_1_2) ? firmware : FW_NONE)
        {
            reset();
        }
        unsigned revision() const { return rev_; }
        unsigned firmware() const { return fw_; }
        /// Power-on: everything, the host side too.
        void reset();
        /// /RESET (START, Ctrl-Reset, entering Apple II mode): what the CPU programs back to
        /// its reset value, interrupts off and the event FIFO empty. Keys held, Caps Lock, the
        /// mouse's position, the game port and the speaker are the host's, and run on.
        void bus_reset() override;
        /// The card's time: the master tick it has been brought to.
        timebase::Tick now() const { return now_; }
        /// The card's times: n ms (us) in master ticks, rounded up to a tick.
        static timebase::Tick ms(unsigned n) { return MS.time_of(n); }
        static timebase::Tick us(uint64_t n) { return US.time_of(n); }
        static constexpr timebase::ClockDomain MS = *timebase::ClockDomain::rational({1'000, 1});
        static constexpr timebase::ClockDomain US = *timebase::ClockDomain::rational({1'000'000, 1});

        // The host side: what arrives over USB
        /// A key report, now.
        void key(uint8_t usage, bool down);
        /// A key change from the host, as the keyboard would report it: at most
        /// one every POLL_MS (the HID polling interval), queued until then, so
        /// a burst of keys does not overwrite KEY faster than USB could.
        void queue_key(uint8_t usage, bool down);
        /// One character of text typed at the keyboard's pace, as queue_key() would type it: `usage` pressed and let
        /// go, with Shift around it when `shift`. On a letter (a-z) `shift` means a capital, and Shift goes or not as
        /// the letter's turn comes, by the card's own Caps Lock (caps_lock()) then: the letter comes out as asked for,
        /// whatever Caps Lock is, and a Caps Lock key queued before it counts. Other keys take `shift` as given.
        void queue_typed(uint8_t usage, bool shift);
        static constexpr unsigned POLL_MS = 8;
        /// How long a queued character waits for the last one to be taken, at most.
        static constexpr unsigned TAKE_MS = 250;
        /// Key changes queue_key() holds, not yet reported (a paste still typing).
        size_t queued() const { return pending_.size(); }
        /// Stop a paste: drop what queue_key() holds, and let go of every key still down.
        void drop_queue();
        void mouse_move(int dx, int dy);
        /// Where the host's pointer is now: the position (clamped to MAXX, MAXY), in either mode. Relative mode's
        /// movement is the move from the host's last point, not clamped; the first point after power-on, /RESET
        /// or a change of mode gives none.
        void mouse_to(int x, int y);
        /// The buttons' state (bits 0-4), as the host has them now. A change is made at once, unless the machine
        /// hasn't read MBTN since the last one (or BUTTON_POLL_MS hasn't passed since it, or the queue holds some):
        /// then it waits its turn (see the file's header), so a press and its release sent together are both seen.
        void mouse_buttons(uint8_t buttons);
        /// The least time between two changes of MBTN: a USB mouse's polling interval at its fastest.
        static constexpr unsigned BUTTON_POLL_MS = 1;
        /// How long a change waits for the machine to read the last one, at most.
        static constexpr unsigned BUTTON_TAKE_MS = 10;
        /// Button states mouse_buttons() holds, at most.
        static constexpr size_t BUTTONS_QUEUED = 8;
        /// Button states mouse_buttons() holds, not yet in MBTN.
        size_t buttons_queued() const { return buttons_.size(); }
        void mouse_wheel(int steps);
        void set_paddle(unsigned n, uint8_t value);
        void set_game_buttons(uint8_t buttons); ///< bits 0-2
        /// Revision 2: a gamepad plugged in, given the lowest free number. @return it, or -1: four are in already
        int plug_pad();
        /// Revision 2: pad `n` plugged in by that number (the host's choice: what a power cycle puts back).
        void connect_pad(unsigned n);
        /// Revision 2: pad `n` unplugged: its number is free again.
        void unplug_pad(unsigned n);
        /// Revision 2: what pad `n` has pressed (PAD_*), if it is connected.
        void set_pad(unsigned n, uint16_t pressed);
        /// Pad `n`'s state, and the connected ones (PADS's bits); 0 on revision 1.
        uint16_t pad(unsigned n) const { return n < PADS_MAX ? pads_[n] : uint16_t{0}; }
        uint8_t pads_connected() const { return pads_in_; }
        /// Pause/Break with KBCFG bit 7: /NMI, taken once.
        bool take_nmi();
        /// Ctrl-Delete: the card pulses the bus's /RESET (Ctrl-Reset, which Apple II
        /// mode keeps). Taken once.
        bool take_reset();
        /// Open Apple (left GUI or Alt) and Closed Apple (right GUI or Alt), bits 0 and
        /// 1, as a IIe wires them to buttons 0 and 1.
        uint8_t apple_keys() const;
        uint64_t speaker_toggles() const { return speaker_toggles_; }
        /// The speaker's sound at `rate` samples a second (0: none, the default). Kept through resets.
        void set_audio_rate(uint32_t rate);
        uint32_t audio_rate() const { return audio_rate_; }
        /// Up to `max` mono samples made since the last call, up to now. @return samples
        size_t take_audio(float *out, size_t max);
        static constexpr float SPEAKER_LEVEL = 0.2f;
        /// The card's own Caps Lock: on from power-up and turned over by its key, up to firmware 1.1; always off on
        /// firmware 1.2, which keeps none (its key is a key like any other).
        bool caps_lock() const { return caps_; }
        /// The keyboard's lights as they show (LED_*): LEDS as written; with FW_CAPS, Caps Lock's from its state.
        uint8_t leds() const
        {
            return own_caps() ? static_cast<uint8_t>((leds_ & ~LED_CAPS) | (caps_ ? LED_CAPS : 0)) : leds_;
        }

        // Device: the registers at $C580
        size_t size() const override { return 0x80; }
        uint8_t read(uint32_t offset) override;
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        bool irq() const override { return (isr_ & ien_ & irq_mask_) != 0; }
        bool timed() const override { return true; }
        void advance_to(timebase::Tick t) override;
        /// (issue 126) Scheduled: the next report, button change or repeat advance_to() would make with no access;
        /// the host's calls (keys, the mouse, the pads) take its time as the run left it.
        bool scheduled() const override { return true; }
        timebase::Tick next_event() const override;
        bool fed_by_host() const override { return true; }
        bool drq() const override { return fifo_count_ != 0; }
        uint8_t dack_read(bool tc) override;

        /// The US layout with the Apple's conventions: the character a usage
        /// gives with these modifiers (Ctrl-@ and Ctrl-` are NUL), or NO_CHAR (function keys, modifiers).
        static constexpr int NO_CHAR = -1;
        static int cooked(uint8_t usage, uint8_t mods, bool caps);

    private:
        /// (issue 126) A host's call (a key, the mouse, a pad), from its start to its end: the card caught up to now
        /// first and its next event asked again after (Device::catch_up_self(), reschedule()), so any host sees its
        /// timing as before. Once however the calls nest, and not inside advance_to() (its own reports' keys).
        class HostCall
        {
        public:
            explicit HostCall(UsbCard &c) : c_(c)
            {
                if (c_.host_depth_++ == 0)
                    c_.catch_up_self();
            }
            ~HostCall()
            {
                if (--c_.host_depth_ == 0)
                    c_.reschedule();
            }
            HostCall(const HostCall &) = delete;
            HostCall &operator=(const HostCall &) = delete;

        private:
            UsbCard &c_;
        };
        unsigned host_depth_{0};

        void push_event(uint8_t usage, uint8_t flags);
        uint8_t pop_event();
        void strobe(uint8_t ascii);
        int clamp(int v, int max) const { return v < 0 ? 0 : v > max ? max : v; }

        timebase::Tick now_{0}; ///< the master tick the card has been brought to

        // keyboard
        uint8_t key_{0}, mods_{0}, leds_{0}, repeat_{0x10}, kbcfg_{0};
        bool caps_{true}, nmi_{false}, reset_{false};
        std::array<uint8_t, FIFO_BYTES> fifo_{};
        size_t fifo_head_{0}, fifo_count_{0};
        uint8_t held_{0};         ///< the usage that repeats, 0 for none
        timebase::Tick next_repeat_{0}; ///< tick of its next repeat
        std::array<bool, 256> down_{};
        /// A queued key change. A typed letter's Shift (queue_typed()) is decided at its turn: CAPITAL or SMALL
        /// presses Shift if Caps Lock's light would give the other case, SHIFT_UP lets go of it if it was pressed.
        struct Change
        {
            enum Typed : uint8_t
            {
                PLAIN,
                CAPITAL,
                SMALL,
                SHIFT_UP,
            };
            uint8_t usage{0};
            bool down{false};
            Typed typed{PLAIN};
        };
        /// Report `c` now, if it is reported at all. @return false: a typed letter's Shift that isn't needed
        bool report(const Change &c);
        /// queue_key()'s rule for one change: at once if nothing waits and the last report's interval is over.
        void enqueue(const Change &c);
        std::deque<Change> pending_; ///< queue_key()'s and queue_typed()'s, not yet reported
        bool typed_shift_{false};    ///< a typed letter's Shift is down, to let go after it
        timebase::Tick next_report_{0};
        timebase::Tick strobed_at_{0}; ///< tick KEY last got a character
        /// The queue's next change is a character while KEY still holds one, not long held.
        bool waiting_to_be_taken() const;

        // mouse
        uint8_t mctrl_{0}, mbtn_{0};
        int sum_x_{0}, sum_y_{0}, sum_wheel_{0}; ///< relative: since the last latch
        int pos_x_{0}, pos_y_{0};
        int host_x_{0}, host_y_{0}; ///< relative: mouse_to()'s last point
        bool host_seen_{false};     ///< relative: host_x_, host_y_ hold one
        uint16_t max_x_{639}, max_y_{479};
        uint16_t latch_x_{0}, latch_y_{0};
        uint8_t latch_wheel_{0};
        std::deque<uint8_t> buttons_;          ///< mouse_buttons()'s, not yet in MBTN
        bool buttons_seen_{true};              ///< MBTN read since its last change
        timebase::Tick next_buttons_{0};       ///< the last change + BUTTON_POLL_MS
        timebase::Tick buttons_deadline_{0};   ///< the last change + BUTTON_TAKE_MS
        void set_buttons(uint8_t buttons);     ///< MBTN changes now, with its interrupt
        bool buttons_free() const;             ///< the last change done with: the next may be made

        // game port and speaker
        std::array<uint8_t, 4> paddles_{};
        uint8_t game_buttons_{0};
        timebase::Tick trigger_{0};
        bool triggered_{false};
        uint64_t speaker_toggles_{0};
        void toggle_speaker();
        /// Samples up to now_: whole ones only.
        void render();
        uint32_t audio_rate_{0};
        timebase::ClockDomain sample_{*timebase::ClockDomain::locked(1)}; ///< the samples' clock: audio_rate_
        std::deque<timebase::Tick> toggles_; ///< not yet rendered, by tick
        timebase::Tick audio_from_{0};       ///< where set_audio_rate() started the samples
        uint64_t samples_{0};                ///< samples made since
        bool level_{false};              ///< the flip-flop
        float hp_in_{0}, hp_out_{0}, hp_pole_{0};
        std::vector<float> audio_;

        uint8_t ien_{0}, isr_{0};

        unsigned rev_{1};
        unsigned fw_{FW_NONE};
        bool gamepads() const { return rev_ >= 2; } ///< revision 2's gamepads
        bool fw_caps() const { return fw_ == FW_1_1; } ///< firmware 1.1's Caps Lock in LOCKS
        bool keeps_caps() const { return fw_ < FW_1_2; } ///< a Caps Lock of the card's own: all but firmware 1.2
        bool own_caps() const { return fw_caps(); } ///< the light the card's, from Caps Lock

        // revision 2's gamepads: the host's, kept through /RESET
        uint8_t irq_mask_{0x0F};   ///< IEN's and ISR's bits: 0-3, or 0-4 on revision 2
        std::array<uint16_t, PADS_MAX> pads_{};
        std::array<uint8_t, PADS_MAX> pad_latch_{}; ///< each pad's high byte, latched by reading its low byte
        uint8_t pads_in_{0};       ///< PADS
    };
} // namespace ooe::emu
