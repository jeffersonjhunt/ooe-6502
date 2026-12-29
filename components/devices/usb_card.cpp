/**
 * @file usb_card.cpp
 * @brief The backplane's USB card.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "usb_card.h"

#include <algorithm>
#include <cmath>

namespace ooe::emu
{
    namespace
    {
        constexpr uint8_t L_CTRL = 0x01, L_SHIFT = 0x02, R_CTRL = 0x10, R_SHIFT = 0x20; ///< MODS bits
        constexpr unsigned PADDLE_US = 11;                                                  ///< per count

        /// US layout for usages $1E-$38, unshifted then shifted.
        constexpr char ROW[] = "1234567890\r\x1b\b\t -=[]\\#;'`,./";
        constexpr char ROW_SHIFT[] = "!@#$%^&*()\r\x1b\b\t _+{}|~:\"~<>?";
    } // namespace

    void UsbCard::reset()
    {
        key_ = mods_ = leds_ = kbcfg_ = 0;
        repeat_ = 0x10;
        caps_ = keeps_caps(); // on at power-up up to firmware 1.1; firmware 1.2 keeps none
        nmi_ = reset_ = false;
        fifo_head_ = fifo_count_ = 0;
        held_ = 0;
        down_ = {};
        pending_.clear();
        typed_shift_ = false;
        next_report_ = 0;
        mctrl_ = mbtn_ = 0;
        buttons_.clear();
        buttons_seen_ = true;
        next_buttons_ = buttons_deadline_ = 0;
        sum_x_ = sum_y_ = sum_wheel_ = pos_x_ = pos_y_ = 0;
        host_x_ = host_y_ = 0;
        host_seen_ = false;
        max_x_ = 639;
        max_y_ = 479;
        latch_x_ = latch_y_ = 0;
        latch_wheel_ = 0;
        paddles_ = {};
        game_buttons_ = 0;
        triggered_ = false;
        ien_ = isr_ = 0;
        irq_mask_ = gamepads() ? 0x1F : 0x0F;
        pads_ = {};
        pad_latch_ = {};
        pads_in_ = 0;
    }

    void UsbCard::bus_reset()
    {
        // What the CPU programs; the host side (keys held, Caps Lock, the queue, the mouse's
        // position, paddles and buttons) is the RP2350's and the keyboard's, and runs on.
        leds_ = kbcfg_ = 0;
        repeat_ = 0x10;
        fifo_head_ = fifo_count_ = 0;
        mctrl_ = 0;
        max_x_ = 639;
        max_y_ = 479;
        pos_x_ = clamp(pos_x_, max_x_);
        pos_y_ = clamp(pos_y_, max_y_);
        sum_x_ = sum_y_ = sum_wheel_ = 0;
        host_seen_ = false; // relative again: the host's next point gives no jump
        latch_x_ = latch_y_ = 0;
        latch_wheel_ = 0;
        triggered_ = false;
        ien_ = isr_ = 0;
    }

    int UsbCard::cooked(uint8_t usage, uint8_t mods, bool caps)
    {
        const bool shift = mods & (L_SHIFT | R_SHIFT), ctrl = mods & (L_CTRL | R_CTRL);
        uint8_t c = 0;
        if (usage >= 0x04 && usage <= 0x1D) // a-z
        {
            c = static_cast<uint8_t>('a' + usage - 0x04);
            if (shift != caps) // Caps Lock on letters only; Shift undoes it, as on a PC
                c = static_cast<uint8_t>(c - 0x20);
            if (ctrl)
                return static_cast<uint8_t>(c & 0x1F);
            return c;
        }
        if (usage >= 0x1E && usage <= 0x38)
            c = static_cast<uint8_t>((shift ? ROW_SHIFT : ROW)[usage - 0x1E]);
        else if (usage >= 0x59 && usage <= 0x62) // keypad 1-9, 0
            c = static_cast<uint8_t>(usage == 0x62 ? '0' : '1' + usage - 0x59);
        else
        {
            switch (usage)
            {
            case 0x4C: return 0x7F; // Delete
            case 0x4F: return 0x15; // right arrow, as the Apple's
            case 0x50: return 0x08; // left
            case 0x51: return 0x0A; // down
            case 0x52: return 0x0B; // up
            case 0x54: return '/';  // keypad
            case 0x55: return '*';
            case 0x56: return '-';
            case 0x57: return '+';
            case 0x58: return '\r';
            case 0x63: return '.';
            default: return NO_CHAR;
            }
        }
        if (ctrl && c >= 0x40 && c < 0x60)
            return static_cast<uint8_t>(c & 0x1F);
        if (ctrl && c >= 0x60 && c < 0x80)
            return static_cast<uint8_t>(c & 0x1F);
        return c;
    }

    void UsbCard::push_event(uint8_t usage, uint8_t flags)
    {
        isr_ |= IRQ_KEY; // an event, whether the FIFO has room for it or not
        if (fifo_count_ + 2 > FIFO_BYTES)
            return; // full: the event is dropped whole
        fifo_[(fifo_head_ + fifo_count_++) % FIFO_BYTES] = usage;
        fifo_[(fifo_head_ + fifo_count_++) % FIFO_BYTES] = flags;
    }

    uint8_t UsbCard::pop_event()
    {
        if (!fifo_count_)
            return 0;
        const uint8_t b = fifo_[fifo_head_];
        fifo_head_ = (fifo_head_ + 1) % FIFO_BYTES;
        --fifo_count_;
        return b;
    }

    void UsbCard::strobe(uint8_t ascii)
    {
        key_ = static_cast<uint8_t>(ascii | STROBE);
        strobed_at_ = now_;
        isr_ |= IRQ_KEY; // a repeat too: KEY has a new character
    }

    bool UsbCard::waiting_to_be_taken() const
    {
        const uint8_t usage = pending_.front().usage;
        if (!pending_.front().down || !(key_ & STROBE) || now_ >= strobed_at_ + ms(TAKE_MS))
            return false;
        if (usage == DELETE && (mods_ & (L_CTRL | R_CTRL)))
            return false; // Ctrl-Reset makes no character: never held back
        return cooked(usage, mods_, caps_) != NO_CHAR;
    }

    void UsbCard::key(uint8_t usage, bool down)
    {
        const HostCall call(*this);
        if (down == down_[usage])
            return; // USB reports state; the card sends changes
        down_[usage] = down;
        push_event(usage, down ? 0 : RELEASE);
        if (usage >= LEFT_CTRL && usage <= LEFT_CTRL + 7)
        {
            const uint8_t bit = static_cast<uint8_t>(1u << (usage - LEFT_CTRL));
            mods_ = static_cast<uint8_t>(down ? mods_ | bit : mods_ & ~bit);
            return;
        }
        if (!down)
        {
            if (usage == held_)
                held_ = 0;
            return;
        }
        if (usage == CAPS_LOCK)
        {
            if (keeps_caps()) // firmware 1.2: a key like any other, its events alone
                caps_ = !caps_;
            return;
        }
        if (usage == PAUSE && (kbcfg_ & NMI_ON_PAUSE))
            nmi_ = true;
        if (usage == DELETE && (mods_ & (L_CTRL | R_CTRL)))
        {
            reset_ = true; // Ctrl-Reset: no character
            return;
        }
        if (const int c = cooked(usage, mods_, caps_); c != NO_CHAR) // Ctrl-@ is NUL, a character
        {
            strobe(static_cast<uint8_t>(c));
            held_ = usage;
            next_repeat_ = now_ + ms(250 * (((repeat_ >> 4) & 3) + 1));
        }
    }

    bool UsbCard::report(const Change &c)
    {
        switch (c.typed)
        {
        case Change::PLAIN: break;
        case Change::CAPITAL:
        case Change::SMALL:
            // Caps Lock gives capitals; Shift turns a letter over: Shift when the card's own Caps Lock would give the
            // other case. Its state, not its light: on the unversioned card and firmware 1.0 the light is software's.
            typed_shift_ = (c.typed == Change::CAPITAL) != caps_;
            if (!typed_shift_)
                return false;
            break;
        case Change::SHIFT_UP:
            if (!typed_shift_)
                return false;
            typed_shift_ = false;
            break;
        }
        key(c.usage, c.down);
        return true;
    }

    void UsbCard::enqueue(const Change &c)
    {
        if (pending_.empty() && now_ >= next_report_)
        {
            if (report(c))
                next_report_ = now_ + ms(POLL_MS);
            return;
        }
        pending_.push_back(c);
    }

    void UsbCard::queue_key(uint8_t usage, bool down)
    {
        const HostCall call(*this);
        enqueue({usage, down, Change::PLAIN});
    }

    void UsbCard::queue_typed(uint8_t usage, bool shift)
    {
        const HostCall call(*this);
        const bool letter = usage >= 0x04 && usage <= 0x1D;
        if (letter)
            enqueue({LEFT_SHIFT, true, shift ? Change::CAPITAL : Change::SMALL});
        else if (shift)
            enqueue({LEFT_SHIFT, true, Change::PLAIN});
        enqueue({usage, true, Change::PLAIN});
        enqueue({usage, false, Change::PLAIN});
        if (letter)
            enqueue({LEFT_SHIFT, false, Change::SHIFT_UP});
        else if (shift)
            enqueue({LEFT_SHIFT, false, Change::PLAIN});
    }

    void UsbCard::drop_queue()
    {
        const HostCall call(*this);
        pending_.clear();
        typed_shift_ = false;
        for (unsigned u = 0; u < down_.size(); ++u)
            if (down_[u])
                key(static_cast<uint8_t>(u), false); // a release queued behind the rest would be lost with it
    }

    bool UsbCard::take_reset()
    {
        const bool r = reset_;
        reset_ = false;
        return r;
    }

    uint8_t UsbCard::apple_keys() const
    {
        constexpr uint8_t L_ALT = 0x04, L_GUI = 0x08, R_ALT = 0x40, R_GUI = 0x80;
        return static_cast<uint8_t>((mods_ & (L_ALT | L_GUI) ? 1 : 0) | (mods_ & (R_ALT | R_GUI) ? 2 : 0));
    }

    bool UsbCard::take_nmi()
    {
        const bool n = nmi_;
        nmi_ = false;
        return n;
    }

    void UsbCard::mouse_move(int dx, int dy)
    {
        const HostCall call(*this);
        if (!dx && !dy)
            return;
        sum_x_ += dx;
        sum_y_ += dy;
        pos_x_ = clamp(pos_x_ + dx, max_x_);
        pos_y_ = clamp(pos_y_ + dy, max_y_);
        isr_ |= IRQ_MOUSE;
    }

    void UsbCard::mouse_to(int x, int y)
    {
        const HostCall call(*this);
        if (!(mctrl_ & ABSOLUTE))
        {
            // Relative: the movement is the host's pointer's move from its last point. MAXX and MAXY are
            // absolute mode's limits (a program in relative mode may leave them 0), so it is not held to them;
            // the first point only says where the host's pointer starts. The position follows the point, as
            // before, for a program that turns absolute mode on after it came.
            const bool seen = host_seen_;
            const int dx = x - host_x_, dy = y - host_y_;
            host_x_ = x;
            host_y_ = y;
            host_seen_ = true;
            pos_x_ = clamp(x, max_x_);
            pos_y_ = clamp(y, max_y_);
            if (!seen || (!dx && !dy))
                return;
            sum_x_ += dx;
            sum_y_ += dy;
            isr_ |= IRQ_MOUSE;
            return;
        }
        const int nx = clamp(x, max_x_), ny = clamp(y, max_y_);
        if (nx == pos_x_ && ny == pos_y_)
            return;
        sum_x_ += nx - pos_x_;
        sum_y_ += ny - pos_y_;
        pos_x_ = nx;
        pos_y_ = ny;
        isr_ |= IRQ_MOUSE;
    }

    void UsbCard::set_buttons(uint8_t buttons)
    {
        if (buttons == mbtn_)
            return;
        mbtn_ = buttons;
        isr_ |= IRQ_MOUSE;
        buttons_seen_ = false;
        next_buttons_ = now_ + ms(BUTTON_POLL_MS);
        buttons_deadline_ = now_ + ms(BUTTON_TAKE_MS);
    }

    bool UsbCard::buttons_free() const
    {
        return (buttons_seen_ && now_ >= next_buttons_) || now_ >= buttons_deadline_;
    }

    void UsbCard::mouse_buttons(uint8_t buttons)
    {
        const HostCall call(*this);
        buttons &= 0x1F;
        if (buttons_.empty())
        {
            if (buttons == mbtn_)
                return; // no change: nothing
            if (buttons_free())
            {
                set_buttons(buttons);
                return;
            }
            buttons_.push_back(buttons);
            return;
        }
        if (buttons == buttons_.back())
            return;
        if (buttons_.size() < BUTTONS_QUEUED)
        {
            buttons_.push_back(buttons);
            return;
        }
        // Full: the newest state takes the last one's place, so the card still ends where the host's buttons
        // are; the change that was last is lost (and, if the newest undoes it, the newest goes with it).
        buttons_.pop_back();
        const uint8_t before = buttons_.empty() ? mbtn_ : buttons_.back();
        if (buttons != before)
            buttons_.push_back(buttons);
    }

    void UsbCard::mouse_wheel(int steps)
    {
        const HostCall call(*this);
        if (!steps)
            return;
        sum_wheel_ += steps;
        isr_ |= IRQ_MOUSE;
    }

    void UsbCard::set_paddle(unsigned n, uint8_t value)
    {
        const HostCall call(*this);
        if (n < paddles_.size())
            paddles_[n] = value;
    }

    void UsbCard::set_game_buttons(uint8_t buttons)
    {
        const HostCall call(*this);
        buttons &= 0x07;
        if (buttons != game_buttons_)
            isr_ |= IRQ_GAME;
        game_buttons_ = buttons;
    }

    int UsbCard::plug_pad()
    {
        if (!gamepads())
            return -1;
        for (unsigned n = 0; n < PADS_MAX; ++n)
            if (!(pads_in_ & (1u << n)))
            {
                connect_pad(n);
                return static_cast<int>(n);
            }
        return -1;
    }

    void UsbCard::connect_pad(unsigned n)
    {
        const HostCall call(*this);
        if (!gamepads() || n >= PADS_MAX || (pads_in_ & (1u << n)))
            return;
        pads_in_ = static_cast<uint8_t>(pads_in_ | 1u << n);
        pads_[n] = 0;
        isr_ |= IRQ_DEVICE;
    }

    void UsbCard::unplug_pad(unsigned n)
    {
        const HostCall call(*this);
        if (!gamepads() || n >= PADS_MAX || !(pads_in_ & (1u << n)))
            return;
        pads_in_ = static_cast<uint8_t>(pads_in_ & ~(1u << n));
        if (pads_[n])
            isr_ |= IRQ_PAD; // its buttons let go
        pads_[n] = 0;
        isr_ |= IRQ_DEVICE;
    }

    void UsbCard::set_pad(unsigned n, uint16_t pressed)
    {
        const HostCall call(*this);
        if (!gamepads() || n >= PADS_MAX || !(pads_in_ & (1u << n)))
            return;
        pressed &= PAD_ALL;
        if (pressed != pads_[n])
            isr_ |= IRQ_PAD;
        pads_[n] = pressed;
    }

    timebase::Tick UsbCard::next_event() const
    {
        // advance_to()'s three, each at its time (or at the next tick, if due already): a change queued, when it
        // may be reported and the machine has taken the last character (or TAKE_MS has passed); a button change, when
        // the last is done with; the held key's next repeat.
        const auto at = [this](timebase::Tick t) { return std::max(t, now_ + 1); };
        timebase::Tick e = NO_EVENT;
        if (!pending_.empty())
        {
            timebase::Tick t = next_report_;
            if (waiting_to_be_taken())
                t = std::max(t, strobed_at_ + ms(TAKE_MS));
            e = std::min(e, at(t));
        }
        if (!buttons_.empty())
            e = std::min(e, buttons_free() ? now_ + 1
                                           : at(std::min(buttons_seen_ ? next_buttons_ : NO_EVENT, buttons_deadline_)));
        if (held_ && down_[held_])
            e = std::min(e, at(next_repeat_));
        return e;
    }

    void UsbCard::advance_to(timebase::Tick t)
    {
        ++host_depth_; // its own reports reach key(): not a host's call
        struct Out { unsigned &d; ~Out() { --d; } } out{host_depth_};
        if (t > now_)
            now_ = t;
        // A typed letter's Shift that isn't needed takes no report: the next change goes in its place.
        while (!pending_.empty() && now_ >= next_report_ && !waiting_to_be_taken())
        {
            const Change c = pending_.front();
            pending_.pop_front();
            if (report(c))
            {
                next_report_ = now_ + ms(POLL_MS);
                break;
            }
        }
        if (!buttons_.empty() && buttons_free())
        {
            const uint8_t b = buttons_.front();
            buttons_.pop_front();
            set_buttons(b);
        }
        if (held_ && down_[held_] && now_ >= next_repeat_)
        {
            if (const int c = cooked(held_, mods_, caps_); c != NO_CHAR)
                strobe(static_cast<uint8_t>(c));
            const uint64_t period = ms(33 * ((repeat_ & 0x0F) + 1));
            next_repeat_ += period;
            if (next_repeat_ <= now_) // a long tick: no burst of repeats, just the next one
                next_repeat_ = now_ + period;
        }
    }

    uint8_t UsbCard::dack_read(bool) { return pop_event(); }

    // --- the speaker -------------------------------------------------------------

    void UsbCard::toggle_speaker()
    {
        ++speaker_toggles_;
        if (audio_rate_)
        {
            toggles_.push_back(now_);
            if (toggles_.size() > 65'536) // nobody collecting: keep the backlog down
                render();
        }
        else
            level_ = !level_;
    }

    void UsbCard::set_audio_rate(uint32_t rate)
    {
        audio_rate_ = rate;
        toggles_.clear();
        audio_.clear();
        if (rate)
            sample_ = *timebase::ClockDomain::rational({rate, 1});
        audio_from_ = now_;
        samples_ = 0;
        hp_in_ = SPEAKER_LEVEL * (level_ ? 1.0f : -1.0f); // at rest where it is: no click for turning it on
        hp_out_ = 0;
        hp_pole_ = rate ? std::exp(-2.0f * 3.14159265f * 20.0f / static_cast<float>(rate)) : 0.0f;
    }

    void UsbCard::render()
    {
        const uint64_t whole = sample_.cycles_at(now_ - audio_from_);
        for (; samples_ < whole; ++samples_)
        {
            // Sample n spans its clock's ticks from n to n + 1 (5,965 or 5,966 at 48 kHz), exactly.
            const timebase::Tick start = audio_from_ + sample_.time_of(samples_);
            const timebase::Tick end = audio_from_ + sample_.time_of(samples_ + 1);
            const uint64_t length = end - start;
            double high = 0; // ticks the flip-flop was high
            timebase::Tick t = start;
            while (!toggles_.empty() && toggles_.front() < end)
            {
                const uint64_t at = std::max(toggles_.front(), t);
                if (level_)
                    high += static_cast<double>(at - t);
                t = at;
                level_ = !level_;
                toggles_.pop_front();
            }
            if (level_)
                high += static_cast<double>(end - t);
            const float in = SPEAKER_LEVEL * static_cast<float>(2 * high / static_cast<double>(length) - 1);
            hp_out_ = in - hp_in_ + hp_pole_ * hp_out_; // the coupling capacitor
            hp_in_ = in;
            audio_.push_back(hp_out_);
        }
        const size_t most = audio_rate_ / 2;
        if (audio_.size() > most)
            audio_.erase(audio_.begin(), audio_.begin() + static_cast<std::ptrdiff_t>(audio_.size() - most));
    }

    size_t UsbCard::take_audio(float *out, size_t max)
    {
        if (!audio_rate_)
            return 0;
        render();
        const size_t n = std::min(max, audio_.size());
        std::copy(audio_.begin(), audio_.begin() + static_cast<std::ptrdiff_t>(n), out);
        audio_.erase(audio_.begin(), audio_.begin() + static_cast<std::ptrdiff_t>(n));
        return n;
    }

    namespace
    {
        uint8_t sat8(int v) { return static_cast<uint8_t>(static_cast<int8_t>(v < -128 ? -128 : v > 127 ? 127 : v)); }
        uint16_t sat16(int v)
        {
            return static_cast<uint16_t>(static_cast<int16_t>(v < -32768 ? -32768 : v > 32767 ? 32767 : v));
        }
    } // namespace

    uint8_t UsbCard::read(uint32_t offset)
    {
        switch (offset)
        {
        case KEYCLR:
        {
            const uint8_t v = peek(offset);
            key_ &= static_cast<uint8_t>(~STROBE);
            return v;
        }
        case EVENT:
            return pop_event();
        case MBTN:
            buttons_seen_ = true; // the machine has this change: the next may come
            return mbtn_;
        case MX: // latch all three
            if (mctrl_ & ABSOLUTE)
            {
                latch_x_ = static_cast<uint16_t>(pos_x_);
                latch_y_ = static_cast<uint16_t>(pos_y_);
            }
            else
            {
                latch_x_ = sat16(sum_x_);
                latch_y_ = sat16(sum_y_);
            }
            latch_wheel_ = sat8(sum_wheel_);
            sum_x_ = sum_y_ = sum_wheel_ = 0;
            return static_cast<uint8_t>(latch_x_);
        case PTRIG:
            trigger_ = now_;
            triggered_ = true;
            return peek(offset);
        case SPKR:
            toggle_speaker();
            return peek(offset);
        case PAD0:
        case PAD0 + 2:
        case PAD0 + 4:
        case PAD0 + 6:
            if (gamepads()) // the low byte latches the high, so a pad's 16 bits are read at one moment
                pad_latch_[(offset - PAD0) / 2] = static_cast<uint8_t>(pads_[(offset - PAD0) / 2] >> 8);
            return peek(offset);
        default:
            return peek(offset);
        }
    }

    uint8_t UsbCard::peek(uint32_t offset) const
    {
        switch (offset)
        {
        case KEY:
            return key_;
        case KEYCLR:
        {
            bool any = false;
            for (unsigned u = 0x04; u < 0xE0; ++u)
                any = any || down_[u];
            return static_cast<uint8_t>((key_ & 0x7F) | (any ? 0x80 : 0));
        }
        case MODS:
            return mods_;
        case EVCOUNT:
            return static_cast<uint8_t>(fifo_count_ > 255 ? 255 : fifo_count_);
        case EVENT:
            return fifo_count_ ? fifo_[fifo_head_] : 0;
        case LEDS:
            return leds_;
        case REPEAT:
            return repeat_;
        case KBCFG:
            return kbcfg_;
        case LOCKS: // firmware 1.1: Caps Lock; else no register
            return fw_caps() ? static_cast<uint8_t>(caps_ ? LK_CAPS : 0) : uint8_t{0xFF};
        case FWMAJ:
            return fw_ ? static_cast<uint8_t>(fw_ >> 8) : uint8_t{0xFF};
        case FWMIN:
            return fw_ ? static_cast<uint8_t>(fw_ & 0xFF) : uint8_t{0xFF};
        case FWFEAT:
            return fw_ ? static_cast<uint8_t>(fw_caps() ? FW_CAPS : 0) : uint8_t{0xFF};
        case MCTRL:
            return mctrl_;
        case MBTN:
            return mbtn_;
        case MX:
            return static_cast<uint8_t>(latch_x_);
        case MX + 1:
            return static_cast<uint8_t>(latch_x_ >> 8);
        case MY:
            return static_cast<uint8_t>(latch_y_);
        case MY + 1:
            return static_cast<uint8_t>(latch_y_ >> 8);
        case MWHEEL:
            return latch_wheel_;
        case MAXX:
            return static_cast<uint8_t>(max_x_);
        case MAXX + 1:
            return static_cast<uint8_t>(max_x_ >> 8);
        case MAXY:
            return static_cast<uint8_t>(max_y_);
        case MAXY + 1:
            return static_cast<uint8_t>(max_y_ >> 8);
        case GAME:
        {
            uint8_t g = static_cast<uint8_t>(game_buttons_ << 4);
            if (triggered_)
                for (unsigned i = 0; i < 4; ++i)
                    if (now_ - trigger_ < us(uint64_t{PADDLE_US} * paddles_[i]))
                        g |= static_cast<uint8_t>(1u << i);
            return g;
        }
        case PADDLE0:
        case PADDLE0 + 1:
        case PADDLE0 + 2:
        case PADDLE0 + 3:
            return paddles_[offset - PADDLE0];
        case IEN:
            return ien_;
        case ISR:
            return isr_;
        case DEVICES: // a keyboard and a mouse; revision 2's gamepads
            return static_cast<uint8_t>(DEV_KEYBOARD | DEV_MOUSE | (pads_in_ ? DEV_PAD : 0));
        case ID_REG:
            return rev_ == 2 ? ID_V2 : ID;
        default:
            break;
        }
        if (gamepads() && offset >= PAD0 && offset < PADS)
        {
            const unsigned n = (offset - PAD0) / 2;
            return (offset & 1) ? pad_latch_[n] : static_cast<uint8_t>(pads_[n]);
        }
        if (gamepads() && offset == PADS)
            return pads_in_;
        return 0xFF;
    }

    void UsbCard::write(uint32_t offset, uint8_t data)
    {
        switch (offset)
        {
        case KEYCLR:
            key_ &= static_cast<uint8_t>(~STROBE);
            break;
        case LEDS: // kept as written; FW_CAPS ignores bit 1 for the light, which is Caps Lock's (leds())
            leds_ = data & 0x07;
            break;
        case REPEAT:
            repeat_ = data & 0x3F;
            break;
        case KBCFG:
            kbcfg_ = data & 0x8F;
            break;
        case LOCKS: // firmware 1.1: bit 0 sets Caps Lock, and so its light; else dropped
            if (fw_caps())
                caps_ = (data & LK_CAPS) != 0;
            break;
        case MCTRL:
            if ((data ^ mctrl_) & ABSOLUTE)
                host_seen_ = false; // a change of mode: the host's next point gives no jump
            mctrl_ = data & ABSOLUTE;
            break;
        case MAXX:
            max_x_ = static_cast<uint16_t>((max_x_ & 0xFF00) | data); // half a limit: wait for the high byte
            break;
        case MAXX + 1:
            max_x_ = static_cast<uint16_t>((max_x_ & 0xFF) | data << 8);
            pos_x_ = clamp(pos_x_, max_x_); // the new limit holds the pointer at once
            break;
        case MAXY:
            max_y_ = static_cast<uint16_t>((max_y_ & 0xFF00) | data);
            break;
        case MAXY + 1:
            max_y_ = static_cast<uint16_t>((max_y_ & 0xFF) | data << 8);
            pos_y_ = clamp(pos_y_, max_y_);
            break;
        case PTRIG:
            trigger_ = now_;
            triggered_ = true;
            break;
        case SPKR:
            toggle_speaker();
            break;
        case IEN:
            ien_ = data & irq_mask_;
            break;
        case ISR:
            isr_ = static_cast<uint8_t>(isr_ & ~data);
            break;
        default:
            break;
        }
    }
} // namespace ooe::emu
