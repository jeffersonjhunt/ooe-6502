/**
 * @file headless.cpp
 * @brief The headless options and the debugger's input and screen commands.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "headless.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace ooe::emu
{
    namespace
    {
        constexpr unsigned INPUT_MS = UsbCard::POLL_MS; ///< between mouse changes: a report each poll

        int hex_digit(char c)
        {
            if (c >= '0' && c <= '9')
                return c - '0';
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        }

        bool parse_int(const std::string &s, long lo, long hi, long &v)
        {
            char *end = nullptr;
            v = std::strtol(s.c_str(), &end, 10);
            return !s.empty() && *end == '\0' && v >= lo && v <= hi;
        }

        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        struct Name
        {
            const char *name;
            uint8_t usage;
        };
        const Name KEY_NAMES[] = {
            {"enter", 0x28},     {"return", 0x28},    {"esc", 0x29},        {"escape", 0x29},  {"backspace", 0x2A},
            {"tab", 0x2B},       {"space", 0x2C},     {"capslock", 0x39},   {"f1", 0x3A},      {"f2", 0x3B},
            {"f3", 0x3C},        {"f4", 0x3D},        {"f5", 0x3E},         {"f6", 0x3F},      {"f7", 0x40},
            {"f8", 0x41},        {"f9", 0x42},        {"f10", 0x43},        {"f11", 0x44},     {"f12", 0x45},
            {"printscreen", 0x46}, {"scrolllock", 0x47}, {"pause", 0x48},   {"insert", 0x49},  {"home", 0x4A},
            {"pgup", 0x4B},      {"delete", 0x4C},    {"end", 0x4D},        {"pgdn", 0x4E},    {"right", 0x4F},
            {"left", 0x50},      {"down", 0x51},      {"up", 0x52},         {"numlock", 0x53}, {"ctrl", 0xE0},
            {"shift", 0xE1},     {"alt", 0xE2},       {"gui", 0xE3},        {"rctrl", 0xE4},   {"rshift", 0xE5},
            {"ralt", 0xE6},      {"rgui", 0xE7},
        };
        constexpr uint8_t LEFT_SHIFT = 0xE1;
    } // namespace

    bool unescape(const std::string &in, std::string &out, std::string &error)
    {
        out.clear();
        for (size_t i = 0; i < in.size(); ++i)
        {
            if (in[i] != '\\')
            {
                out += in[i];
                continue;
            }
            const char n = i + 1 < in.size() ? in[i + 1] : '\0';
            switch (n)
            {
            case 'r': out += '\r'; break;
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'e': out += '\x1B'; break;
            case '\\': out += '\\'; break;
            case 'x':
            {
                const int hi = i + 2 < in.size() ? hex_digit(in[i + 2]) : -1;
                const int lo = i + 3 < in.size() ? hex_digit(in[i + 3]) : -1;
                if (hi < 0 || lo < 0)
                {
                    error = "\\x needs two hex digits";
                    return false;
                }
                out += static_cast<char>(hi << 4 | lo);
                i += 2;
                break;
            }
            default:
                error = n ? std::string("unknown escape \\") + n + " (\\r \\n \\t \\e \\\\ \\xHH)"
                          : "a lone \\ at the end (\\\\ for a backslash)";
                return false;
            }
            ++i;
        }
        return true;
    }

    std::string screen_text(const DpVideo &v, std::string &error)
    {
        if (v.apple_mode())
        {
            error = "the card is showing Apple II mode, not its layers";
            return {};
        }
        if (!(v.peek(DpVideo::CTRL) & DpVideo::DISPLAY))
        {
            error = "the display is off";
            return {};
        }
        for (unsigned n = 0; n < 2; ++n)
        {
            const uint32_t layer = n ? DpVideo::LAYER1 : DpVideo::LAYER0;
            const uint8_t type = v.peek(layer + DpVideo::CONFIG) & 0x07;
            if (!(v.peek(DpVideo::CTRL) & (n ? DpVideo::LAYER1_ON : DpVideo::LAYER0_ON)) ||
                (type != DpVideo::TEXT80 && type != DpVideo::TEXT40))
                continue;
            auto reg16 = [&](uint32_t at) { return static_cast<unsigned>(v.peek(layer + at) | v.peek(layer + at + 1) << 8); };
            // 8 x 16 cells, as many as fit the screen mode's (80 or 40 by 30 at 640 x 480, 100 or 50 by 37 at
            // 800 x 600).
            const unsigned cols = v.mode().width / (type == DpVideo::TEXT80 ? 8 : 16), rows = v.mode().height / 16;
            const std::vector<uint8_t> map =
                v.handle_read(static_cast<uint16_t>(reg16(DpVideo::MAP)), 0, size_t{cols} * 2 * rows);
            if (map.empty())
            {
                error = "layer " + std::to_string(n) + "'s map names no surface big enough: nothing shows";
                return {};
            }
            // As the drawing scrolls it (video_raster.cpp's draw_text()), to the cell at each cell's top left.
            const unsigned first = reg16(DpVideo::VSCROLL) / 16, left = reg16(DpVideo::HSCROLL) / 8; // modulo, below
            auto at = [&](unsigned r, unsigned c) { return ((first + r) % rows) * cols * 2 + ((left + c) % cols) * 2; };
            std::string chars, cells;
            for (unsigned r = 0; r < rows; ++r)
            {
                for (unsigned c = 0; c < cols; ++c)
                {
                    const uint8_t ch = map[at(r, c)], attr = map[at(r, c) + 1];
                    chars += ch >= 0x20 && ch < 0x7F ? static_cast<char>(ch) : '.';
                    char hex[8];
                    std::snprintf(hex, sizeof hex, c ? " %02X%02X" : "%02X%02X", ch, attr);
                    cells += hex;
                }
                chars += '\n';
                cells += '\n';
            }
            return "text layer " + std::to_string(n) + ", " + std::to_string(cols) + " x " + std::to_string(rows) +
                   "\n" + chars + "cells, code and attribute (CCAA, hex)\n" + cells;
        }
        error = "no text layer is on";
        return {};
    }

    bool write_frame_ppm(const uint32_t *frame, unsigned width, unsigned height, const std::string &path)
    {
        std::FILE *f = std::fopen(path.c_str(), "wb");
        if (!f)
            return false;
        std::fprintf(f, "P6\n%u %u\n255\n", width, height);
        std::vector<uint8_t> rgb;
        rgb.reserve(size_t{width} * height * 3);
        for (size_t i = 0; i < size_t{width} * height; ++i)
        {
            rgb.push_back(static_cast<uint8_t>(frame[i]));
            rgb.push_back(static_cast<uint8_t>(frame[i] >> 8));
            rgb.push_back(static_cast<uint8_t>(frame[i] >> 16));
        }
        const bool ok = std::fwrite(rgb.data(), 1, rgb.size(), f) == rgb.size();
        return std::fclose(f) == 0 && ok;
    }

    // ---- watching COM1 ---------------------------------------------------------------------------------------

    void Headless::Watch::set(std::vector<std::string> needles)
    {
        needles_ = std::move(needles);
        tail_.clear();
        keep_ = 0;
        for (const std::string &n : needles_)
            keep_ = std::max(keep_, n.size());
    }

    int Headless::Watch::feed(uint8_t byte)
    {
        if (needles_.empty())
            return -1;
        tail_ += static_cast<char>(byte);
        if (tail_.size() > keep_)
            tail_.erase(0, tail_.size() - keep_);
        for (size_t i = 0; i < needles_.size(); ++i)
        {
            const std::string &n = needles_[i];
            if (tail_.size() >= n.size() && tail_.compare(tail_.size() - n.size(), n.size(), n) == 0)
                return static_cast<int>(i);
        }
        return -1;
    }

    // ---- the run ---------------------------------------------------------------------------------------------

    Headless::Headless(Options options, Decoder &bus, UsbCard *usb)
        : options_(std::move(options)), bus_(bus), usb_(usb), started_(std::chrono::steady_clock::now())
    {
        std::vector<std::string> all = options_.until;
        all.insert(all.end(), options_.exit_on.begin(), options_.exit_on.end());
        ends_.set(std::move(all));
    }

    void Headless::output(uint8_t byte)
    {
        if (ended_ < 0)
            ended_ = ends_.feed(byte);
        if (!stop_.empty() && stop_.feed(byte) >= 0)
        {
            stop_hit_ = true;
            stop_.set({});
        }
    }

    Headless::Next Headless::poll(uint64_t cycles, bool input_done)
    {
        if (ended_ >= 0)
            return Next::End;
        send_input();
        if ((options_.cycles && cycles >= options_.cycles) ||
            (options_.timeout > 0 &&
             std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count() >= options_.timeout) ||
            (options_.end_on_eof && input_done && inputs_.empty() && !(usb_ && usb_->queued())))
        {
            limit_ = true;
            return Next::End;
        }
        if (stop_hit_)
        {
            stop_hit_ = false;
            halt_reason_ = "until";
            return Next::Halt;
        }
        if (wait_until_ && bus_.now_tick() >= *wait_until_)
        {
            wait_until_.reset();
            halt_reason_ = "wait";
            return Next::Halt;
        }
        return Next::Run;
    }

    int Headless::status() const
    {
        if (ended_ >= 0)
            return static_cast<size_t>(ended_) < options_.until.size() ? 0 : STATUS_EXIT_ON;
        return options_.until.empty() ? 0 : STATUS_NOT_MET;
    }

    // ---- input -----------------------------------------------------------------------------------------------

    void Headless::send_input()
    {
        if (!usb_ || usb_->queued())
            return; // the card's own queue first
        const timebase::Tick now = bus_.now_tick();
        if (keys_out_)
        {
            keys_out_ = false; // the last of them has just been sent
            next_input_ = now + UsbCard::ms(INPUT_MS);
        }
        if (inputs_.empty() || now < next_input_)
            return;
        if (inputs_.front().kind == Input::KEY || inputs_.front().kind == Input::TYPED)
        {
            // A run of keys goes to the card at once: it paces them itself, and holds a character back until the
            // last is taken (UsbCard::queue_key()); a typed character's Shift is decided at its turn there
            // (UsbCard::queue_typed()), so a Caps Lock key before it counts.
            while (!inputs_.empty() && (inputs_.front().kind == Input::KEY || inputs_.front().kind == Input::TYPED))
            {
                const auto usage = static_cast<uint8_t>(inputs_.front().a);
                if (inputs_.front().kind == Input::TYPED)
                    usb_->queue_typed(usage, inputs_.front().b != 0);
                else
                    usb_->queue_key(usage, inputs_.front().b != 0);
                inputs_.pop_front();
            }
            keys_out_ = true;
            return;
        }
        const Input in = inputs_.front();
        inputs_.pop_front();
        switch (in.kind)
        {
        case Input::BUTTONS: usb_->mouse_buttons(static_cast<uint8_t>(in.a)); break;
        case Input::MOVE: usb_->mouse_move(in.a, in.b); break;
        case Input::TO: usb_->mouse_to(in.a, in.b); break;
        case Input::WHEEL: usb_->mouse_wheel(in.a); break;
        case Input::KEY:
        case Input::TYPED: break;
        }
        next_input_ = now + UsbCard::ms(INPUT_MS);
    }

    Headless::Key Headless::key_of(char c)
    {
        if (c >= 'a' && c <= 'z')
            return {static_cast<uint8_t>(0x04 + (c - 'a')), false};
        if (c >= 'A' && c <= 'Z')
            return {static_cast<uint8_t>(0x04 + (c - 'A')), true};
        if (c >= '1' && c <= '9')
            return {static_cast<uint8_t>(0x1E + (c - '1')), false};
        static const char PLAIN[] = "0\r\x1B\b\t -=[]\\;'`,./";
        static const uint8_t PLAIN_USAGE[] = {0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E,
                                              0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38};
        static const char SHIFTED[] = "!@#$%^&*()_+{}|:\"~<>?";
        static const uint8_t SHIFTED_USAGE[] = {0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D,
                                                0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38};
        if (c == '\n')
            return {0x28, false}; // Return, as \r
        if (c == '\0')
            return {};
        for (size_t i = 0; PLAIN[i]; ++i)
            if (PLAIN[i] == c)
                return {PLAIN_USAGE[i], false};
        for (size_t i = 0; SHIFTED[i]; ++i)
            if (SHIFTED[i] == c)
                return {SHIFTED_USAGE[i], true};
        return {};
    }

    std::string Headless::key_names()
    {
        std::string s = "a-z 0-9";
        for (const Name &n : KEY_NAMES)
            s += std::string(" ") + n.name;
        return s + ", a printable character, or $HH";
    }

    bool Headless::parse_key(const std::string &spec, std::vector<uint8_t> &mods, uint8_t &usage,
                             std::string &error) const
    {
        // MOD+...+KEY; a KEY of '+' is the last '+', as in ctrl++.
        std::vector<std::string> parts;
        size_t at = 0;
        while (at <= spec.size())
        {
            size_t plus = spec.find('+', at);
            if (plus == at && plus + 1 == spec.size())
                plus = std::string::npos; // the key is '+'
            if (plus == std::string::npos)
                plus = spec.size();
            parts.push_back(spec.substr(at, plus - at));
            at = plus + 1;
        }
        auto lookup = [&](const std::string &word, Key &k) {
            const std::string w = lower(word);
            if (word.size() == 1)
            {
                k = key_of(word[0]);
                return k.usage != 0;
            }
            if (word.size() == 3 && word[0] == '$' && hex_digit(word[1]) >= 0 && hex_digit(word[2]) >= 0)
            {
                k = {static_cast<uint8_t>(hex_digit(word[1]) << 4 | hex_digit(word[2])), false};
                return true;
            }
            for (const Name &n : KEY_NAMES)
                if (w == n.name)
                {
                    k = {n.usage, false};
                    return true;
                }
            return false;
        };
        mods.clear();
        for (size_t i = 0; i < parts.size(); ++i)
        {
            Key k;
            if (parts[i].empty() || !lookup(parts[i], k))
            {
                error = "no key '" + parts[i] + "' in " + spec + " (keys: " + key_names() + ")";
                return false;
            }
            if (i + 1 < parts.size())
            {
                if (k.usage < 0xE0 || k.shift)
                {
                    error = "'" + parts[i] + "' in " + spec + " is not a modifier (ctrl shift alt gui, r...)";
                    return false;
                }
                mods.push_back(k.usage);
                continue;
            }
            if (k.shift)
                mods.push_back(LEFT_SHIFT);
            usage = k.usage;
        }
        return true;
    }

    std::string Headless::key(const std::vector<std::string> &args)
    {
        if (!usb_)
            return "the machine has no USB card\n";
        size_t first = 0;
        bool press = true, release = true;
        if (!args.empty() && (args[0] == "down" || args[0] == "up"))
        {
            press = args[0] == "down";
            release = !press;
            first = 1;
        }
        if (first >= args.size())
            return "key [down|up] MOD+...+KEY...: keys " + key_names() + "\n";
        std::vector<Input> queued;
        for (size_t i = first; i < args.size(); ++i)
        {
            std::vector<uint8_t> mods;
            uint8_t usage = 0;
            std::string error;
            if (!parse_key(args[i], mods, usage, error))
                return error + "\n";
            if (press)
            {
                for (const uint8_t m : mods)
                    queued.push_back({Input::KEY, m, 1});
                queued.push_back({Input::KEY, usage, 1});
            }
            if (release)
            {
                queued.push_back({Input::KEY, usage, 0});
                for (auto m = mods.rbegin(); m != mods.rend(); ++m)
                    queued.push_back({Input::KEY, *m, 0});
            }
        }
        inputs_.insert(inputs_.end(), queued.begin(), queued.end());
        return std::to_string(queued.size()) + " key change(s) queued: sent as the machine runs\n";
    }

    std::string Headless::type(const std::string &text)
    {
        if (!usb_)
            return "the machine has no USB card\n";
        std::string s, error;
        if (!unescape(text, s, error))
            return error + "\n";
        if (s.empty())
            return "type TEXT: TEXT to type on the USB keyboard\n";
        for (const char c : s)
            if (key_of(c).usage == 0)
            {
                char code[8];
                std::snprintf(code, sizeof code, "$%02X", static_cast<unsigned char>(c));
                return std::string("no key on the US layout types ") + code + "\n";
            }
        for (const char c : s)
        {
            const Key k = key_of(c);
            inputs_.push_back({Input::TYPED, k.usage, k.shift}); // its case exact: UsbCard::queue_typed()
        }
        return std::to_string(s.size()) + " character(s) queued: typed as the machine runs\n";
    }

    std::string Headless::mouse(const std::vector<std::string> &args)
    {
        if (!usb_)
            return "the machine has no USB card\n";
        const std::string usage = "mouse move DX DY | to X Y | down [B] | up [B] | click [B] | wheel N (B 1-5)\n";
        if (args.empty())
            return usage;
        const std::string &what = args[0];
        long a = 0, b = 0;
        if ((what == "move" || what == "to") && args.size() == 3 && parse_int(args[1], -65535, 65535, a) &&
            parse_int(args[2], -65535, 65535, b))
        {
            inputs_.push_back({what == "move" ? Input::MOVE : Input::TO, static_cast<int>(a), static_cast<int>(b)});
            return "queued: sent as the machine runs\n";
        }
        if (what == "wheel" && args.size() == 2 && parse_int(args[1], -127, 127, a))
        {
            inputs_.push_back({Input::WHEEL, static_cast<int>(a), 0});
            return "queued: sent as the machine runs\n";
        }
        if ((what == "down" || what == "up" || what == "click") && args.size() <= 2)
        {
            a = 1;
            if (args.size() == 2 && !parse_int(args[1], 1, 5, a))
                return usage;
            const auto bit = static_cast<uint8_t>(1u << (a - 1));
            if (what != "up")
            {
                buttons_ = static_cast<uint8_t>(buttons_ | bit);
                inputs_.push_back({Input::BUTTONS, buttons_, 0});
            }
            if (what != "down")
            {
                buttons_ = static_cast<uint8_t>(buttons_ & ~bit);
                inputs_.push_back({Input::BUTTONS, buttons_, 0});
            }
            return "queued: sent as the machine runs\n";
        }
        return usage;
    }

    bool Headless::wait(const std::vector<std::string> &args, std::string &reply)
    {
        long ms = 0;
        if (args.size() != 1 || !parse_int(args[0], 1, 86'400'000, ms))
        {
            reply = "wait MS: run MS milliseconds of machine time (1-86400000), then stop\n";
            return false;
        }
        wait_until_ = bus_.now_tick() + UsbCard::ms(static_cast<unsigned>(ms));
        return true;
    }

    bool Headless::until(const std::string &text, std::string &reply)
    {
        std::string s, error;
        if (!unescape(text, s, error))
        {
            reply = error + "\n";
            return false;
        }
        if (s.empty())
        {
            reply = "until TEXT: run until COM1 prints TEXT, then stop\n";
            return false;
        }
        stop_.set({s});
        stop_hit_ = false;
        return true;
    }
} // namespace ooe::emu
