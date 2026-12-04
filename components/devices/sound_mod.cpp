/**
 * @file sound_mod.cpp
 * @brief The OO-2 sound card's MOD player (sound_mod.h): our own code, from ProTracker 2's documented behaviour.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "sound_mod.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ooe::emu
{
    namespace
    {
        uint32_t be16(const uint8_t *p) { return static_cast<uint32_t>(p[0] << 8 | p[1]); }

        /// The four-channel tags, and those that name more channels.
        bool four_channels(const uint8_t *t)
        {
            return !std::memcmp(t, "M.K.", 4) || !std::memcmp(t, "M!K!", 4) || !std::memcmp(t, "FLT4", 4) ||
                   !std::memcmp(t, "4CHN", 4);
        }
        bool digit(uint8_t c) { return c >= '0' && c <= '9'; }
        bool more_channels(const uint8_t *t)
        {
            return !std::memcmp(t, "FLT8", 4) || !std::memcmp(t, "OKTA", 4) || !std::memcmp(t, "CD81", 4) ||
                   (digit(t[0]) && !std::memcmp(t + 1, "CHN", 3)) ||
                   (digit(t[0]) && digit(t[1]) && t[2] == 'C' && (t[3] == 'H' || t[3] == 'N')) ||
                   (!std::memcmp(t, "TDZ", 3) && digit(t[3]));
        }

        /// The periods, our own arithmetic: [finetune + 8][note].
        struct Periods
        {
            std::array<std::array<uint16_t, 36>, 16> p{};
            Periods()
            {
                for (int f = -8; f < 8; ++f)
                    for (int n = 0; n < 36; ++n)
                        p[static_cast<size_t>(f + 8)][static_cast<size_t>(n)] =
                            static_cast<uint16_t>(std::lround(856.0 * std::pow(2.0, -(n + f / 8.0) / 12.0)));
            }
        };
        const Periods &periods()
        {
            static const Periods table;
            return table;
        }
        /// A half sine, 0-255 over 32 steps.
        struct Sine
        {
            std::array<uint8_t, 32> v{};
            Sine()
            {
                for (size_t i = 0; i < v.size(); ++i)
                    v[i] = static_cast<uint8_t>(std::lround(255.0 * std::sin(3.14159265358979323846 * static_cast<double>(i) / 32.0)));
            }
        };
        const Sine &sine()
        {
            static const Sine table;
            return table;
        }
    } // namespace

    std::optional<ModSong> parse_mod(const uint8_t *file, size_t n)
    {
        ModSong s;
        size_t head = 0;
        if (n >= 1084 && four_channels(file + 1080))
        {
            s.samples = 31;
            head = 1084;
            std::copy(file + 1080, file + 1084, s.tag.begin());
        }
        else if (n >= 1084 && more_channels(file + 1080))
            return std::nullopt; // more channels: a later firmware's
        else if (n >= 600)
        {
            s.samples = 15;
            head = 600;
        }
        else
            return std::nullopt;
        std::copy(file, file + 20, s.title.begin());
        const uint8_t *table = file + 20 + 30 * s.samples; // the song's length, its restart, the order
        if (table[0] < 1 || table[0] > 128)
            return std::nullopt;
        s.length = table[0];
        s.restart = table[1] < s.length ? table[1] : 0;
        unsigned most = 0;
        for (size_t i = 0; i < 128; ++i)
        {
            s.order[i] = table[2 + i];
            if (s.order[i] > 127)
                return std::nullopt;
            most = std::max<unsigned>(most, s.order[i]);
        }
        s.patterns = static_cast<uint8_t>(most + 1);
        s.pattern_at = static_cast<uint32_t>(head);
        size_t at = head + size_t{s.patterns} * 1024;
        if (at > n)
            return std::nullopt;
        for (unsigned k = 0; k < s.samples; ++k)
        {
            const uint8_t *h = file + 20 + 30 * k;
            ModSong::Sample &x = s.sample[k];
            const uint32_t len = 2 * be16(h + 22);
            const int f = h[24] & 0x0F;
            if (h[25] > 64 && s.samples == 15)
                return std::nullopt; // not a Soundtracker file: its volumes are at most 64
            x.finetune = static_cast<int8_t>(f >= 8 ? f - 16 : f);
            x.volume = std::min<uint8_t>(h[25], 64);
            x.at = static_cast<uint32_t>(at);
            x.len = static_cast<uint32_t>(std::min<size_t>(len, n - std::min(at, n))); // a short file's last sample clipped
            uint32_t loop_at = s.samples == 15 ? be16(h + 26) : 2 * be16(h + 26);
            uint32_t loop_len = 2 * be16(h + 28);
            if (loop_len > 2 && loop_at < x.len)
            {
                x.loop_at = loop_at;
                x.loop_len = std::min(loop_len, x.len - loop_at);
                if (x.loop_len <= 2)
                    x.loop_at = x.loop_len = 0;
            }
            at += len;
        }
        return s;
    }

    uint16_t ModPlayer::period_of(int n, int f)
    {
        n = std::clamp(n, 0, 35);
        f = std::clamp(f, -8, 7);
        return periods().p[static_cast<size_t>(f + 8)][static_cast<size_t>(n)];
    }

    int ModPlayer::note_of(uint16_t period, int8_t finetune) const
    {
        const auto &row = periods().p[static_cast<size_t>(finetune + 8)];
        int best = 0;
        for (int n = 1; n < 36; ++n)
            if (std::abs(row[static_cast<size_t>(n)] - period) < std::abs(row[static_cast<size_t>(best)] - period))
                best = n;
        return best;
    }

    uint16_t ModPlayer::finetuned(uint16_t period, int8_t finetune) const
    {
        const int n = note_of(period, 0);
        if (std::abs(period_of(n, 0) - period) > 2)
            return period; // not a note of the table: as written
        return period_of(n, finetune);
    }

    void ModPlayer::start(const ModSong &song, const uint8_t *file, uint8_t first, uint8_t flags, uint8_t blend)
    {
        song_ = song;
        file_ = file;
        flags_ = flags;
        cross_ = static_cast<float>(blend) / 510.0f;
        ch_ = {};
        pos_ = first < song.length ? first : 0;
        row_ = tick_ = 0;
        speed_ = 6;
        tempo_ = 125;
        tick_acc_ = 0;
        delay_left_ = 0;
        delaying_ = jump_ = brk_ = loop_jump_ = ending_ = new_position_ = row_done_ = false;
        played_ = {};
        noise_ = 0x1234567u;
        state_ = PLAYING;
        report_position_ = true;
        report_end_ = false;
        tick(); // the first row's tick 0, heard in the first frame
    }

    void ModPlayer::stop(bool ended)
    {
        state_ = ended ? ENDED : STOPPED;
        for (Channel &c : ch_)
            c.active = false;
    }

    uint8_t ModPlayer::cell(unsigned channel, unsigned byte) const
    {
        const size_t at = song_.pattern_at + size_t{pattern()} * 1024 + size_t{row_} * 16 + channel * 4 + byte;
        return file_[at];
    }

    int ModPlayer::wave(uint8_t kind, uint8_t pos)
    {
        pos &= 63;
        switch (kind & 3)
        {
        case 0:
        {
            const int v = sine().v[pos & 31];
            return pos & 32 ? -v : v;
        }
        case 1:
            return 255 - pos * 8; // a ramp down, 255 to -249
        case 2:
            return pos & 32 ? -255 : 255;
        default:
            noise_ = noise_ * 1103515245u + 12345u; // our own pseudo-random wave
            return static_cast<int>((noise_ >> 16) % 511u) - 255;
        }
    }

    void ModPlayer::set_out(Channel &c, uint16_t period)
    {
        c.out_period = period;
        c.step = period ? (uint64_t{clock()} << 32) / (uint64_t{period} * RATE) : 0;
    }

    void ModPlayer::trigger(Channel &c, uint32_t offset)
    {
        if (!c.sample)
            return;
        const ModSong::Sample &s = song_.sample[c.sample - 1u];
        const bool looped = s.loop_len > 2;
        const uint32_t end = looped ? s.loop_at + s.loop_len : s.len;
        if (!end)
        {
            c.active = false;
            return;
        }
        if (offset >= end)
        {
            if (!looped)
            {
                c.active = false;
                return;
            }
            offset = s.loop_at;
        }
        c.pos = uint64_t{offset} << 32;
        c.active = true;
        if (!(c.vib_wave & 4))
            c.vib_pos = 0;
        if (!(c.trem_wave & 4))
            c.trem_pos = 0;
        set_out(c, c.period);
    }

    void ModPlayer::row_start()
    {
        played_[pos_] |= uint64_t{1} << row_;
        for (unsigned k = 0; k < 4; ++k)
        {
            Channel &c = ch_[k];
            const uint8_t b0 = cell(k, 0), b1 = cell(k, 1), b2 = cell(k, 2), b3 = cell(k, 3);
            const unsigned smp = (b0 & 0xF0u) | (b2 >> 4);
            const uint16_t period = static_cast<uint16_t>((b0 & 0x0F) << 8 | b1);
            const uint8_t eff = b2 & 0x0F, par = b3, x = par >> 4, y = par & 0x0F;
            c.effect = eff;
            c.param = par;
            c.delay_tick = 0;
            if (smp >= 1 && smp <= song_.samples)
            {
                c.sample = static_cast<uint8_t>(smp);
                c.volume = song_.sample[smp - 1].volume;
                c.finetune = song_.sample[smp - 1].finetune;
            }
            if (eff == 0xE && x == 5)
                c.finetune = static_cast<int8_t>(y >= 8 ? y - 16 : y);
            if (period)
            {
                const uint16_t p = finetuned(period, c.finetune);
                if (eff == 3 || eff == 5)
                    c.target = p; // slid to, not struck
                else if (eff == 0xE && x == 0xD && y)
                {
                    c.delay_tick = y;
                    c.delay_period = p;
                }
                else
                {
                    c.period = p;
                    uint32_t offset = 0;
                    if (eff == 9)
                    {
                        if (par)
                            c.offset = par;
                        offset = uint32_t{c.offset} * 256;
                    }
                    trigger(c, offset);
                }
            }
            switch (eff)
            {
            case 3:
                if (par)
                    c.porta_speed = par;
                break;
            case 4:
                if (x)
                    c.vib_speed = x;
                if (y)
                    c.vib_depth = y;
                break;
            case 7:
                if (x)
                    c.trem_speed = x;
                if (y)
                    c.trem_depth = y;
                break;
            case 0xB:
                jump_ = true;
                jump_pos_ = par;
                break;
            case 0xC:
                c.volume = std::min<uint8_t>(par, 64);
                break;
            case 0xD:
                brk_ = true;
                brk_row_ = static_cast<uint8_t>(x * 10 + y);
                if (brk_row_ > 63)
                    brk_row_ = 0;
                break;
            case 0xE:
                switch (x)
                {
                case 1:
                    c.period = static_cast<uint16_t>(std::max<int>(c.period - y, PERIOD_MIN));
                    break;
                case 2:
                    c.period = static_cast<uint16_t>(std::min<int>(c.period + y, PERIOD_MAX));
                    break;
                case 3:
                    c.gliss = y != 0;
                    break;
                case 4:
                    c.vib_wave = y;
                    break;
                case 6:
                    if (!y)
                        c.loop_row = row_;
                    else if (!c.loop_count)
                    {
                        c.loop_count = y;
                        loop_jump_ = true;
                        loop_to_ = c.loop_row;
                    }
                    else if (--c.loop_count)
                    {
                        loop_jump_ = true;
                        loop_to_ = c.loop_row;
                    }
                    break;
                case 7:
                    c.trem_wave = y;
                    break;
                case 0xA:
                    c.volume = static_cast<uint8_t>(std::min(c.volume + y, 64));
                    break;
                case 0xB:
                    c.volume = static_cast<uint8_t>(std::max(c.volume - y, 0));
                    break;
                case 0xC:
                    if (!y)
                        c.volume = 0;
                    break;
                case 0xE:
                    if (!delaying_ && !delay_left_)
                        delay_left_ = y;
                    break;
                default: // 0 the filter, 5 above, 8, 9 (on its ticks), D (above), F the invert loop: none
                    break;
                }
                break;
            case 0xF:
                if (!par)
                {
                    stop(true); // F00: the song's end
                    report_end_ = true;
                    return;
                }
                if (par < 0x20)
                    speed_ = par;
                else
                    tempo_ = par;
                break;
            default:
                break;
            }
            c.out_volume = c.volume;
            if (c.active)
                set_out(c, c.period);
        }
    }

    void ModPlayer::tick_effects()
    {
        for (Channel &c : ch_)
        {
            const uint8_t par = c.param, x = par >> 4, y = par & 0x0F;
            uint16_t out = c.period;
            int vol = c.volume;
            const auto slide_volume = [&] {
                if (x)
                    c.volume = static_cast<uint8_t>(std::min(c.volume + x, 64));
                else
                    c.volume = static_cast<uint8_t>(std::max(c.volume - y, 0));
                vol = c.volume;
            };
            const auto porta = [&] {
                if (!c.target)
                    return;
                if (c.period < c.target)
                    c.period = static_cast<uint16_t>(std::min<int>(c.period + c.porta_speed, c.target));
                else if (c.period > c.target)
                    c.period = static_cast<uint16_t>(std::max<int>(c.period - c.porta_speed, c.target));
                out = c.gliss ? period_of(note_of(c.period, c.finetune), c.finetune) : c.period;
            };
            const auto vibrato = [&] {
                out = static_cast<uint16_t>(std::max(1, c.period + wave(c.vib_wave, c.vib_pos) * c.vib_depth / 128));
                c.vib_pos = static_cast<uint8_t>((c.vib_pos + c.vib_speed) & 63);
            };
            switch (c.effect)
            {
            case 0:
                if (par)
                {
                    const unsigned t = tick_ % 3u;
                    const int add = t == 1 ? x : t == 2 ? y : 0;
                    out = period_of(note_of(c.period, c.finetune) + add, c.finetune);
                }
                break;
            case 1:
                c.period = static_cast<uint16_t>(std::max<int>(c.period - par, PERIOD_MIN));
                out = c.period;
                break;
            case 2:
                c.period = static_cast<uint16_t>(std::min<int>(c.period + par, PERIOD_MAX));
                out = c.period;
                break;
            case 3:
                porta();
                break;
            case 4:
                vibrato();
                break;
            case 5:
                porta();
                slide_volume();
                break;
            case 6:
                vibrato();
                slide_volume();
                break;
            case 7:
                vol = std::clamp(c.volume + wave(c.trem_wave, c.trem_pos) * c.trem_depth / 64, 0, 64);
                c.trem_pos = static_cast<uint8_t>((c.trem_pos + c.trem_speed) & 63);
                break;
            case 0xA:
                slide_volume();
                break;
            case 0xE:
                if (x == 9 && y && tick_ % y == 0)
                    trigger(c, 0);
                else if (x == 0xC && tick_ == y)
                    c.volume = 0, vol = 0;
                else if (x == 0xD && c.delay_tick && tick_ == c.delay_tick)
                {
                    c.period = c.delay_period;
                    out = c.period;
                    trigger(c, 0);
                }
                break;
            default:
                break;
            }
            c.out_volume = vol;
            if (c.active && out != c.out_period)
                set_out(c, out);
        }
    }

    void ModPlayer::next_row()
    {
        const bool looped = flags_ & LOOP;
        uint8_t npos = pos_, nrow = 0;
        bool fresh = false;
        if (jump_ || brk_)
        {
            npos = jump_ ? jump_pos_ : static_cast<uint8_t>(pos_ + 1);
            nrow = brk_ ? brk_row_ : 0;
            fresh = true;
        }
        else if (loop_jump_)
            nrow = loop_to_;
        else
        {
            nrow = static_cast<uint8_t>(row_ + 1);
            if (nrow >= 64)
            {
                nrow = 0;
                npos = static_cast<uint8_t>(pos_ + 1);
                fresh = true;
            }
        }
        jump_ = brk_ = loop_jump_ = false;
        if (fresh)
        {
            if (npos >= song_.length)
            {
                if (!looped)
                {
                    ending_ = true;
                    return;
                }
                npos = song_.restart;
            }
            if (!looped && (played_[npos] >> nrow & 1))
            {
                ending_ = true; // back to a row already played: once round
                return;
            }
            new_position_ = true; // reported when its first row begins
        }
        pos_ = npos;
        row_ = nrow;
    }

    void ModPlayer::tick()
    {
        if (tick_ == 0 && row_done_) // the row's ticks are over: the next row, or the row again for a pattern delay
        {
            row_done_ = false;
            if (delay_left_)
            {
                --delay_left_;
                delaying_ = true;
            }
            else
            {
                delaying_ = false;
                next_row();
                if (ending_)
                {
                    stop(true);
                    report_end_ = true;
                    return;
                }
            }
        }
        if (tick_ == 0 && !delaying_)
        {
            if (new_position_)
                report_position_ = true, new_position_ = false;
            row_start();
        }
        else
            tick_effects();
        if (state_ != PLAYING)
            return;
        if (++tick_ >= speed_)
        {
            tick_ = 0;
            row_done_ = true;
        }
    }

    ModPlayer::Report ModPlayer::frame(float out[2])
    {
        Report r;
        if (state_ != PLAYING)
        {
            r.ended = report_end_;
            report_end_ = false;
            return r;
        }
        float side[2] = {0, 0};
        for (unsigned k = 0; k < 4; ++k)
        {
            Channel &c = ch_[k];
            if (!c.active || !c.step)
                continue;
            const ModSong::Sample &s = song_.sample[c.sample - 1u];
            const bool looped = s.loop_len > 2;
            const uint64_t end = looped ? uint64_t{s.loop_at} + s.loop_len : s.len;
            while ((c.pos >> 32) >= end)
            {
                if (!looped)
                {
                    c.active = false;
                    break;
                }
                c.pos -= uint64_t{s.loop_len} << 32;
            }
            if (!c.active)
                continue;
            const uint64_t i = c.pos >> 32;
            float v = static_cast<int8_t>(file_[s.at + i]);
            if (flags_ & SMOOTH)
            {
                const int8_t b = i + 1 < end ? static_cast<int8_t>(file_[s.at + i + 1])
                                 : looped    ? static_cast<int8_t>(file_[s.at + s.loop_at])
                                             : int8_t{0};
                const float frac = static_cast<float>(c.pos & 0xFFFFFFFFu) / 4294967296.0f;
                v += (static_cast<float>(b) - v) * frac;
            }
            side[k == 0 || k == 3 ? 0 : 1] += v / 128.0f * static_cast<float>(c.out_volume) / 64.0f;
            c.pos += c.step;
        }
        out[0] += side[0] * (1.0f - cross_) + side[1] * cross_;
        out[1] += side[1] * (1.0f - cross_) + side[0] * cross_;
        tick_acc_ += tempo_;
        if (tick_acc_ >= TICK_UNITS)
        {
            tick_acc_ -= TICK_UNITS;
            tick();
        }
        r.position = report_position_;
        r.ended = report_end_;
        report_position_ = report_end_ = false;
        return r;
    }
} // namespace ooe::emu
