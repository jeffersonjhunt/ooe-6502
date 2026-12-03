/**
 * @file test_api.cpp
 * @brief The test API's Rig (ooe/test_api.h).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "ooe/test_api.h"

#include "sd_media.h"
#include "usb_card.h"
#include "video_card.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace ooe::test_api
{
    namespace
    {
        constexpr Version VERSION{OOE_TEST_API_MAJOR, OOE_TEST_API_MINOR, OOE_TEST_API_PATCH}; // CMakeLists.txt's

        constexpr uint8_t LEFT_SHIFT = 0xE1;

        /// The HID usage of a key on a US keyboard, and whether it wants Shift; usage 0: no key.
        struct Key
        {
            uint8_t usage{0};
            bool shift{false};
        };
        Key key_of(char c)
        {
            if (c >= 'a' && c <= 'z')
                return {static_cast<uint8_t>(0x04 + (c - 'a')), false};
            if (c >= 'A' && c <= 'Z')
                return {static_cast<uint8_t>(0x04 + (c - 'A')), true};
            if (c >= '1' && c <= '9')
                return {static_cast<uint8_t>(0x1E + (c - '1')), false};
            switch (c)
            {
            case '0': return {0x27, false};
            case '\r':
            case '\n': return {0x28, false};
            case '\x1B': return {0x29, false};
            case '\b': return {0x2A, false};
            case '\t': return {0x2B, false};
            case ' ': return {0x2C, false};
            case '-': return {0x2D, false};
            case '=': return {0x2E, false};
            case '[': return {0x2F, false};
            case ']': return {0x30, false};
            case '\\': return {0x31, false};
            case ';': return {0x33, false};
            case '\'': return {0x34, false};
            case '`': return {0x35, false};
            case ',': return {0x36, false};
            case '.': return {0x37, false};
            case '/': return {0x38, false};
            case '!': return {0x1E, true};
            case '@': return {0x1F, true};
            case '#': return {0x20, true};
            case '$': return {0x21, true};
            case '%': return {0x22, true};
            case '^': return {0x23, true};
            case '&': return {0x24, true};
            case '*': return {0x25, true};
            case '(': return {0x26, true};
            case ')': return {0x27, true};
            case '_': return {0x2D, true};
            case '+': return {0x2E, true};
            case '{': return {0x2F, true};
            case '}': return {0x30, true};
            case '|': return {0x31, true};
            case ':': return {0x33, true};
            case '"': return {0x34, true};
            case '~': return {0x35, true};
            case '<': return {0x36, true};
            case '>': return {0x37, true};
            case '?': return {0x38, true};
            default: return {};
            }
        }
    } // namespace

    Version version() { return VERSION; }

    std::string version_string()
    {
        return std::to_string(VERSION.major) + "." + std::to_string(VERSION.minor) + "." + std::to_string(VERSION.patch);
    }

    std::optional<uint16_t> Labels::find(const std::string &name) const
    {
        uint16_t addr = 0;
        if (!symbols_.find(name, addr))
            return std::nullopt;
        return addr;
    }

    std::optional<uint32_t> Labels::find_long(const std::string &name) const
    {
        uint32_t addr = 0;
        if (!symbols_.find_long(name, addr))
            return std::nullopt;
        return addr;
    }

    bool Rig::fail(const std::string &why)
    {
        error_ = why;
        return false;
    }

    bool Rig::load_kit(const std::string &dir)
    {
        namespace fs = std::filesystem;
        const auto is_machine = [](const fs::path &p) { return p.extension() == ".machine"; };
        // The MANIFEST's lines (`<sha256>  <path>`, # comments): the .machine files it names.
        std::vector<std::string> named;
        if (std::ifstream manifest{fs::path(dir) / "MANIFEST"})
        {
            for (std::string line; std::getline(manifest, line);)
            {
                std::istringstream fields(line);
                std::string sum, path;
                if (line.empty() || line[0] == '#' || !(fields >> sum >> path))
                    continue;
                if (is_machine(path))
                    named.push_back(fs::path(path).filename().string());
            }
        }
        if (named.size() > 1)
            return fail(dir + ": its MANIFEST names " + std::to_string(named.size()) + " .machine files, not one");
        std::string machine;
        if (named.size() == 1)
            machine = named[0];
        else
        {
            // Else the one .machine file in the folder.
            std::vector<std::string> found;
            std::error_code ec;
            for (const auto &e : fs::directory_iterator(dir, ec))
                if (e.is_regular_file() && is_machine(e.path()))
                    found.push_back(e.path().filename().string());
            if (ec)
                return fail(dir + ": " + ec.message());
            if (found.size() != 1)
                return fail(dir + ": " + std::to_string(found.size()) +
                            " .machine files and no MANIFEST naming one; a kit has one");
            machine = found[0];
        }
        const std::string labels = dir + "/bios.rom.lbl";
        std::string error;
        Labels probe;
        return load(dir + "/" + machine, "", probe.load(labels, error) ? labels : "");
    }

    bool Rig::load(const std::string &machine, const std::string &rom, const std::string &labels)
    {
        std::string error;
        auto s = Session::create({machine, rom, labels}, error);
        if (!s)
            return fail(error);
        session_ = std::move(s);
        output_.clear();
        error_.clear();
        return true;
    }

    Rig::RunResult Rig::run(uint64_t n) { return session_->run(n); }

    bool Rig::wait_for(const std::string &text, const Duration &limit, const Duration &step)
    {
        const uint64_t each = step.at(cpu_hz()), steps = each ? (limit.at(cpu_hz()) + each - 1) / each : 0;
        output_ += session_->take_output();
        for (uint64_t i = 0; i < steps && output_.find(text) == std::string::npos; ++i)
        {
            session_->run(each);
            output_ += session_->take_output();
        }
        return output_.find(text) != std::string::npos;
    }

    std::string Rig::take_output()
    {
        std::string out = std::move(output_);
        output_.clear();
        return out + session_->take_output();
    }

    bool Rig::usb_key(uint8_t usage, bool down)
    {
        ooe::emu::UsbCard *usb = session_->usb();
        if (!usb)
            return fail("no USB card");
        usb->queue_key(usage, down);
        return true;
    }

    bool Rig::pad(unsigned n, uint16_t buttons)
    {
        if (!session_->has_pads())
            return fail("no USB card with gamepads (usb ... rev=2)");
        if (n >= ooe::emu::UsbCard::PADS_MAX)
            return fail("gamepad " + std::to_string(n) + ": the card has 0-3");
        session_->set_pad(n, buttons);
        return true;
    }

    bool Rig::unplug_pad(unsigned n)
    {
        if (!session_->has_pads())
            return fail("no USB card with gamepads (usb ... rev=2)");
        session_->unplug_pad(n);
        return true;
    }

    std::optional<uint8_t> Rig::exam(uint32_t addr, bool topram)
    {
        if (!session_->has_card() || session_->card_read(ooe::emu::ConsoleCard::ID_REG) != ooe::emu::ConsoleCard::ID_V2)
        {
            fail("no Console card revision 2 (console ... rev=2)");
            return std::nullopt;
        }
        const std::optional<uint8_t> v = session_->exam(addr, topram);
        if (!v)
            fail("EXAM never granted: the CPU is stopped");
        return v;
    }

    bool Rig::dep(uint32_t addr, uint8_t data, bool topram)
    {
        if (!session_->has_card() || session_->card_read(ooe::emu::ConsoleCard::ID_REG) != ooe::emu::ConsoleCard::ID_V2)
            return fail("no Console card revision 2 (console ... rev=2)");
        if (!session_->deposit(addr, data, topram))
            return fail("DEP never granted: the CPU is stopped");
        return true;
    }

    bool Rig::type_usb(const std::string &text)
    {
        if (!session_->usb())
            return fail("no USB card");
        for (char c : text)
            if (key_of(c).usage == 0)
                return fail(std::string("no key for character ") + std::to_string(static_cast<unsigned char>(c)));
        for (char c : text)
        {
            const Key k = key_of(c);
            if (k.shift)
                usb_key(LEFT_SHIFT, true);
            usb_key(k.usage, true);
            usb_key(k.usage, false);
            if (k.shift)
                usb_key(LEFT_SHIFT, false);
        }
        return true;
    }

    namespace
    {
        /// A text layer's rows: `cell(offset)` its map's byte, the scrolls in pixels.
        template <typename Cell>
        std::string text_rows(unsigned cols, unsigned rows, unsigned vscroll, unsigned hscroll, Cell cell)
        {
            const unsigned first = (vscroll & 0x3FF) / 16, left = (hscroll & 0x3FF) / 8;
            std::string out;
            for (unsigned r = 0; r < rows; ++r)
            {
                std::string line;
                for (unsigned c = 0; c < cols; ++c)
                {
                    const uint8_t ch = cell(((first + r) % rows) * cols * 2 + ((left + c) % cols) * 2);
                    line += ch >= 0x20 && ch < 0x7F ? static_cast<char>(ch) : '.';
                }
                line.erase(line.find_last_not_of(' ') + 1);
                out += line + '\n';
            }
            return out;
        }

        /// The OO-2's video card's text: its first text layer that is on, read through its MAP handle.
        std::string dp_screen_text(const ooe::emu::DpVideo &v)
        {
            using ooe::emu::DpVideo;
            if (!(v.peek(DpVideo::CTRL) & DpVideo::DISPLAY))
                return {};
            for (unsigned n = 0; n < 2; ++n)
            {
                const uint8_t layer = n ? DpVideo::LAYER1 : DpVideo::LAYER0;
                const uint8_t type = v.peek(layer + DpVideo::CONFIG) & 0x07;
                if (!(v.peek(DpVideo::CTRL) & (n ? DpVideo::LAYER1_ON : DpVideo::LAYER0_ON)) ||
                    (type != DpVideo::TEXT80 && type != DpVideo::TEXT40))
                    continue;
                auto reg16 = [&](uint8_t at) {
                    return static_cast<unsigned>(v.peek(uint32_t{layer} + at) | v.peek(uint32_t{layer} + at + 1u) << 8);
                };
                const unsigned cols = type == DpVideo::TEXT80 ? 80 : 40;
                const std::vector<uint8_t> map =
                    v.handle_read(static_cast<uint16_t>(reg16(DpVideo::MAP)), 0, size_t{cols} * 2 * (DpVideo::HEIGHT / 16));
                if (map.empty())
                    return {}; // no such handle, or too small: nothing shows
                return text_rows(cols, DpVideo::HEIGHT / 16, reg16(DpVideo::VSCROLL), reg16(DpVideo::HSCROLL),
                                 [&](unsigned at) { return map[at]; });
            }
            return {};
        }
    } // namespace

    std::string Rig::screen_text() const
    {
        using ooe::emu::VideoCard;
        const VideoCard *v = session_->video();
        if (!v && session_->dp_video())
            return dp_screen_text(*session_->dp_video());
        if (!v || !(v->peek(VideoCard::CTRL) & VideoCard::DISPLAY))
            return {};
        for (unsigned n = 0; n < 2; ++n)
        {
            const uint8_t layer = n ? VideoCard::LAYER1 : VideoCard::LAYER0;
            const uint8_t type = v->peek(layer + VideoCard::CONFIG) & 0x07;
            if (!(v->peek(VideoCard::CTRL) & (n ? VideoCard::LAYER1_ON : VideoCard::LAYER0_ON)) ||
                (type != VideoCard::TEXT80 && type != VideoCard::TEXT40))
                continue;
            auto reg16 = [&](uint8_t at) {
                return static_cast<unsigned>(v->peek(layer + at) | v->peek(static_cast<uint32_t>(layer + at + 1)) << 8);
            };
            const unsigned cols = type == VideoCard::TEXT80 ? 80 : 40, rows = VideoCard::HEIGHT / 16;
            const uint32_t map = uint32_t{reg16(VideoCard::Rev2::MAPBASE)} << 8;
            const unsigned first = (reg16(VideoCard::Rev2::VSCROLL) & 0x3FF) / 16;
            const unsigned left = (reg16(VideoCard::Rev2::HSCROLL) & 0x3FF) / 8;
            std::string out;
            for (unsigned r = 0; r < rows; ++r)
            {
                std::string line;
                for (unsigned c = 0; c < cols; ++c)
                {
                    const uint32_t cell = map + ((first + r) % rows) * cols * 2 + ((left + c) % cols) * 2;
                    const uint8_t ch = v->card_peek(cell);
                    line += ch >= 0x20 && ch < 0x7F ? static_cast<char>(ch) : '.';
                }
                line.erase(line.find_last_not_of(' ') + 1);
                out += line + '\n';
            }
            return out;
        }
        return {};
    }

    bool Rig::dp_send(uint8_t module, const std::vector<uint8_t> &record)
    {
        ooe::emu::DpCard *card = session_->dp_card(module);
        if (!card)
            return fail("no protocol card in module " + std::to_string(module));
        return card->host_send(record) || fail("the card's ring has no room, or the record is malformed");
    }

    bool Rig::dp_command(uint8_t module, uint8_t op, uint8_t tag, const std::vector<uint8_t> &args, uint8_t flags)
    {
        ooe::emu::DpCard *card = session_->dp_card(module);
        if (!card)
            return fail("no protocol card in module " + std::to_string(module));
        return card->host_command(op, tag, args, flags) || fail("the card's ring has no room, or the record is malformed");
    }

    std::vector<ooe::emu::DpCard::Event> Rig::dp_events(uint8_t module)
    {
        ooe::emu::DpCard *card = session_->dp_card(module);
        return card ? card->host_events() : std::vector<ooe::emu::DpCard::Event>{};
    }

    std::vector<uint8_t> Rig::dp_read(uint8_t module, uint16_t h, uint32_t offset, size_t n) const
    {
        const ooe::emu::DpCard *card = session_->dp_card(module);
        return card ? card->handle_read(h, offset, n) : std::vector<uint8_t>{};
    }

    bool Rig::dp_write(uint8_t module, uint16_t h, uint32_t offset, const std::vector<uint8_t> &bytes)
    {
        ooe::emu::DpCard *card = session_->dp_card(module);
        if (!card)
            return fail("no protocol card in module " + std::to_string(module));
        return card->handle_write(h, offset, bytes) || fail("no such handle, or the bytes run past it");
    }

    std::vector<uint8_t> Rig::read_physical(uint32_t addr, size_t n) const
    {
        std::vector<uint8_t> out(n);
        for (size_t i = 0; i < n; ++i)
            out[i] = session_->peek_physical(static_cast<uint32_t>(addr + i));
        return out;
    }

    void Rig::write_physical(uint32_t addr, const std::vector<uint8_t> &bytes)
    {
        for (size_t i = 0; i < bytes.size(); ++i)
            session_->write_physical(static_cast<uint32_t>(addr + i), bytes[i]);
    }

    std::vector<uint8_t> Rig::read_physical(uint32_t addr, size_t n, bool topram) const
    {
        std::vector<uint8_t> out(n);
        for (size_t i = 0; i < n; ++i)
            out[i] = session_->peek_physical(static_cast<uint32_t>(addr + i), topram);
        return out;
    }

    void Rig::write_physical(uint32_t addr, const std::vector<uint8_t> &bytes, bool topram)
    {
        for (size_t i = 0; i < bytes.size(); ++i)
            session_->write_physical(static_cast<uint32_t>(addr + i), bytes[i], topram);
    }

    bool Rig::insert_sd(std::vector<uint8_t> bytes, const std::string &name)
    {
        std::string error;
        return session_->insert_sd(std::move(bytes), name, error) || fail(error);
    }

    bool Rig::insert_sd(std::shared_ptr<ooe::emu::SdMedia> media)
    {
        std::string error;
        return session_->insert_sd(std::move(media), error) || fail(error);
    }

    bool Rig::add_labels(const std::string &path)
    {
        std::string error;
        return labels_.load(path, error) || fail(error);
    }

    std::optional<uint16_t> Rig::label(const std::string &name) const
    {
        if (auto at = labels_.find(name))
            return at;
        uint16_t addr = 0;
        if (session_ && session_->symbols().find(name, addr))
            return addr;
        return std::nullopt;
    }

    bool Rig::break_at(uint16_t addr, const Duration &limit, const std::function<bool(const Rig &)> &when)
    {
        const uint64_t end = session_->cycles() + limit.at(cpu_hz());
        auto there = [&] { return session_->regs().pc == addr && (!when || when(*this)); };
        while (session_->cycles() < end && !there())
            session_->run(1);
        return there();
    }

    bool Rig::break_at(const std::string &name, const Duration &limit, const std::function<bool(const Rig &)> &when)
    {
        const std::optional<uint16_t> at = label(name);
        if (!at)
            return fail("no label " + name);
        return break_at(*at, limit, when);
    }

    std::optional<uint32_t> Rig::label_long(const std::string &name) const
    {
        if (auto at = labels_.find_long(name))
            return at;
        uint32_t addr = 0;
        if (session_ && session_->symbols().find_long(name, addr))
            return addr;
        return std::nullopt;
    }

    bool Rig::break_at_long(uint32_t addr, const Duration &limit, const std::function<bool(const Rig &)> &when)
    {
        const uint64_t end = session_->cycles() + limit.at(cpu_hz());
        auto there = [&] {
            const auto &r = session_->regs816();
            return (static_cast<uint32_t>(r.pbr) << 16 | r.pc) == (addr & 0xFFFFFF) && (!when || when(*this));
        };
        while (session_->cycles() < end && !there())
            session_->run(1);
        return there();
    }

    bool Rig::break_at_long(const std::string &name, const Duration &limit,
                            const std::function<bool(const Rig &)> &when)
    {
        const std::optional<uint32_t> at = label_long(name);
        if (!at)
            return fail("no label " + name);
        return break_at_long(*at, limit, when);
    }
} // namespace ooe::test_api
