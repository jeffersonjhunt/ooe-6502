/**
 * @file test_api.cpp
 * @brief The test API's Rig (ooe/test_api.h).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "ooe/test_api.h"

#include "ooe/fault_devices.h"

#include "dma_controller.h"
#include "dp_card.h"
#include "dp_sound.h"
#include "sd_card.h"
#include "sd_media.h"
#include "usb_card.h"
#include "video_card.h"

#include <algorithm>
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
        if (session_)
            session_->set_observer(nullptr); // one machine at a time: the new one's from its reset
        Session::Config config{machine, rom, labels};
        config.observer = observer_;
        config.ooap = ooap_;
        config.cpu1 = cpu1_;
        config.muldiv = muldiv_;
        auto s = Session::create(config, error);
        if (!s)
        {
            if (session_)
                session_->set_observer(observer_); // the old machine stays, watched again
            return fail(error);
        }
        session_ = std::move(s);
        forget_faults(); // the old machine went with the old session
        output_.clear();
        kept_.clear();
        error_.clear();
        return true;
    }

    bool Rig::power_cycle()
    {
        std::string error;
        if (!session_->power_cycle(error))
            return fail(error);
        forget_faults(); // the old machine is gone: its faults with it
        kept_.clear();
        return true;
    }

    void Rig::set_observer(ooe::emu::CycleObserver *observer)
    {
        observer_ = observer;
        if (session_)
            session_->set_observer(observer);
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

    bool Rig::run_until(const std::function<bool(const Rig &)> &pred, const Duration &limit, const Duration &step)
    {
        return until(pred, limit, step, "run_until");
    }

    bool Rig::until(const std::function<bool(const Rig &)> &pred, const Duration &limit, const Duration &step,
                    const std::string &what)
    {
        // As wait_for(): the limit in steps, so a halted machine's runs, which take no time but still offer the next
        // key, count against it too.
        const uint64_t each = std::max<uint64_t>(step.at(cpu_hz()), 1), steps = (limit.at(cpu_hz()) + each - 1) / each;
        for (uint64_t i = 0; i < steps && !pred(*this); ++i)
            session_->run(each);
        if (pred(*this))
            return true;
        return fail(what + ": not in its limit, " + std::to_string(steps * each) + " CPU cycles");
    }

    bool Rig::wait_for_screen(const std::string &text, const Duration &limit)
    {
        return until([&](const Rig &r) { return r.screen_text().find(text) != std::string::npos; }, limit, frames(1),
                     "wait_for_screen \"" + text + "\"");
    }

    bool Rig::wait_frame(const Duration &limit)
    {
        if (!session_->video() && !session_->dp_video())
            return fail("no video card");
        const uint64_t from = session_->video_frames();
        return until([&](const Rig &) { return session_->video_frames() >= from + 2; }, limit, us(100), "wait_frame");
    }

    bool Rig::dp_ready(uint8_t module, const Duration &limit)
    {
        if (!session_->dp_card(module))
            return fail("no protocol card in module " + std::to_string(module));
        return until([module](const Rig &r) { return r.dp_card(module)->ready(); }, limit, us(100),
                     "dp_ready of module " + std::to_string(module));
    }

    std::optional<ooe::emu::DpCard::Event> Rig::dp_reply(uint8_t module, uint8_t tag, const Duration &limit)
    {
        ooe::emu::DpCard *card = session_->dp_card(module);
        if (!card)
        {
            fail("no protocol card in module " + std::to_string(module));
            return std::nullopt;
        }
        std::optional<ooe::emu::DpCard::Event> reply;
        auto &kept = kept_[module];
        const auto look = [&] {
            for (auto &e : card->host_events())
            {
                if (!reply && e.kind == ooe::emu::dp::EV_REPLY && e.tag == tag)
                    reply = std::move(e);
                else
                    kept.push_back(std::move(e));
            }
            return reply.has_value();
        };
        // Kept events from before are another wait's: this REPLY may be among them.
        for (auto it = kept.begin(); it != kept.end(); ++it)
            if (it->kind == ooe::emu::dp::EV_REPLY && it->tag == tag)
            {
                reply = std::move(*it);
                kept.erase(it);
                return reply;
            }
        until([&](const Rig &) { return look(); }, limit, us(100),
              "dp_reply: no REPLY tagged " + std::to_string(tag) + " from module " + std::to_string(module));
        return reply;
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

    // ---- the OO-2's interrupts (0.11.0) ----------------------------------------------------------------------------

    namespace
    {
        /// The loaded machine's OO-2 north bridge, or nullptr.
        ooe::emu::Oo2Bridge *oo2_bridge_of(ooe::emu::Session *s)
        {
            return s ? s->machine().find<ooe::emu::Oo2Bridge>() : nullptr;
        }
    } // namespace

    bool Rig::spurious_irq()
    {
        ooe::emu::Oo2Bridge *b = oo2_bridge_of(session_.get());
        if (!b)
            return fail(session_ ? "spurious_irq: no OO-2 north bridge" : "no machine loaded");
        if (b->irq_raised())
            return fail("spurious_irq: one raised IRQ is still held");
        b->raise_irq(ooe::emu::Oo2Bridge::IV_SPURIOUS);
        error_.clear();
        return true;
    }

    bool Rig::module_irq(uint8_t module)
    {
        ooe::emu::Oo2Bridge *b = oo2_bridge_of(session_.get());
        if (!b)
            return fail(session_ ? "module_irq: no OO-2 north bridge" : "no machine loaded");
        if (module >= ooe::emu::Oo2Bridge::IV_SPURIOUS)
            return fail("module_irq: modules 0-$E (ID $F's entry is the spurious one: spurious_irq())");
        bool wired = false;
        for (const ooe::emu::Mapping &m : session_->machine().bus().mappings())
            wired = wired || (m.irq_wired && m.module == module);
        if (!wired)
            return fail("module_irq: no card in module $" + std::string(1, "0123456789ABCDEF"[module]) +
                        " with its IRQ wired");
        if (b->irq_raised())
            return fail("module_irq: one raised IRQ is still held");
        b->raise_irq(module);
        error_.clear();
        return true;
    }

    bool Rig::irq_held() const
    {
        const ooe::emu::Oo2Bridge *b = oo2_bridge_of(session_.get());
        return b && b->irq_raised();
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
            session_->usb()->queue_typed(k.usage, k.shift); // a letter in its own case, whatever Caps Lock is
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
                // 8 x 16 cells, as many as fit the screen mode's (80 or 40 by 30 at 640 x 480, 100 or 50 by 37
                // at 800 x 600); the scrolls, 16 bits, taken modulo the layer's extent.
                const unsigned cols = v.mode().width / (type == DpVideo::TEXT80 ? 8 : 16), rows = v.mode().height / 16;
                const std::vector<uint8_t> map =
                    v.handle_read(static_cast<uint16_t>(reg16(DpVideo::MAP)), 0, size_t{cols} * 2 * rows);
                if (map.empty())
                    return {}; // no such handle, or too small: nothing shows
                return text_rows(cols, rows, reg16(DpVideo::VSCROLL) % (rows * 16), reg16(DpVideo::HSCROLL) % (cols * 8),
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
        std::vector<ooe::emu::DpCard::Event> out;
        if (auto k = kept_.find(module); k != kept_.end())
        {
            out = std::move(k->second);
            kept_.erase(k);
        }
        if (card)
            for (auto &e : card->host_events())
                out.push_back(std::move(e));
        return out;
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

    bool Rig::break_at_long(unsigned cpu, uint32_t addr, const Duration &limit,
                            const std::function<bool(const Rig &)> &when)
    {
        if (cpu == 0)
            return break_at_long(addr, limit, when);
        const uint64_t end = session_->cycles() + limit.at(cpu_hz());
        auto there = [&] {
            const auto &r = session_->regs816(cpu);
            return session_->cpu1_started() && !session_->waiting(cpu) && session_->at_boundary(cpu) &&
                   (static_cast<uint32_t>(r.pbr) << 16 | r.pc) == (addr & 0xFFFFFF) && (!when || when(*this));
        };
        while (session_->cycles() < end && !there())
            if (session_->run_one().why != Session::Stop::Budget)
                break; // halted or stopped: no further
        return there();
    }

    bool Rig::break_at_long(unsigned cpu, const std::string &name, const Duration &limit,
                            const std::function<bool(const Rig &)> &when)
    {
        const std::optional<uint32_t> at = label_long(name);
        if (!at)
            return fail("no label " + name);
        return break_at_long(cpu, *at, limit, when);
    }
    // ---- faults for the diagnostics (0.8.0) ------------------------------------------------------------------

    namespace
    {
        using ooe::emu::bus_address;
        using ooe::emu::Space;

        /// The machine's DMA controller, revision 4's or any.
        ooe::emu::DmaController *dma_of(ooe::emu::Machine &m) { return m.find<ooe::emu::DmaController>(); }

        /// A protocol card brought up to now, `data` written to its CTRL as a host's driver would, and its next event
        /// asked again (a register write with no bus cycle).
        void dp_ctrl(ooe::emu::Machine &m, ooe::emu::DpCard &card, uint8_t data)
        {
            m.bus().bring_up(card);
            card.write(ooe::emu::dp::CTRL, data);
            m.bus().reschedule(card);
        }
    } // namespace

    Rig::FaultId Rig::no_fault(const std::string &why)
    {
        fail(why);
        return 0;
    }

    void Rig::forget_faults()
    {
        faults_.clear();
        cleared_.clear();
    }

    Rig::FaultId Rig::add_overlay(std::unique_ptr<ooe::test::Overlay> f, uint32_t first, const std::string &what)
    {
        if (!session_)
            return no_fault("no machine loaded");
        if (!f->bytes || uint64_t{ooe::emu::offset_of(first)} + f->bytes > ooe::emu::PHYSICAL_SPACE)
            return no_fault(what + ": the block is empty or runs past A0-A23");
        if (!ooe::test::overlay_over(session_->machine(), *f, first))
            return no_fault(what + ": it can't be mapped there");
        ooe::test::Overlay *raw = f.get();
        const FaultId id = next_fault_++;
        faults_.push_back(Fault{id, std::move(f), [raw] { raw->active = false; }});
        error_.clear();
        return id;
    }

    Rig::FaultId Rig::add_hook(std::function<void()> clear)
    {
        const FaultId id = next_fault_++;
        faults_.push_back(Fault{id, nullptr, std::move(clear)});
        error_.clear();
        return id;
    }

    bool Rig::clear_fault(FaultId id)
    {
        for (auto it = faults_.begin(); it != faults_.end(); ++it)
        {
            if (it->id != id)
                continue;
            it->clear();
            if (it->overlay)
                cleared_.push_back(std::move(it->overlay)); // still mapped: it passes everything through now
            faults_.erase(it);
            return true;
        }
        return fail("no fault " + std::to_string(id));
    }

    void Rig::clear_faults()
    {
        while (!faults_.empty())
            clear_fault(faults_.back().id);
    }

    Rig::FaultId Rig::fault_bits(uint32_t first, uint32_t size, uint8_t and_mask, uint8_t or_mask, Space space)
    {
        auto f = std::make_unique<ooe::test::BitFault>();
        f->bytes = size;
        f->read_and = and_mask;
        f->read_or = or_mask;
        return add_overlay(std::move(f), bus_address(space, first), "fault_bits");
    }

    Rig::FaultId Rig::fault_register(uint32_t io_offset, uint8_t read_and, uint8_t read_or, uint8_t write_and,
                                     uint8_t write_or)
    {
        auto f = std::make_unique<ooe::test::BitFault>();
        f->bytes = 1;
        f->read_and = read_and;
        f->read_or = read_or;
        f->write_and = write_and;
        f->write_or = write_or;
        return add_overlay(std::move(f), bus_address(Space::Io, io_offset), "fault_register");
    }

    Rig::FaultId Rig::fault_word_lane(uint32_t first, uint32_t size, uint8_t and_mask, uint8_t or_mask)
    {
        if ((first | size) & 1)
            return no_fault("fault_word_lane: the block's start and size are even");
        auto f = std::make_unique<ooe::test::WordLaneFault>();
        f->bytes = size;
        f->and_mask = and_mask;
        f->or_mask = or_mask;
        return add_overlay(std::move(f), bus_address(Space::Memory, first), "fault_word_lane");
    }

    Rig::FaultId Rig::fault_address(uint32_t first, uint32_t size, uint32_t and_mask, uint32_t or_mask)
    {
        auto f = std::make_unique<ooe::test::AddressFault>();
        f->bytes = size;
        f->and_mask = and_mask & (ooe::emu::PHYSICAL_SPACE - 1);
        f->or_mask = or_mask & (ooe::emu::PHYSICAL_SPACE - 1);
        return add_overlay(std::move(f), bus_address(Space::Memory, first), "fault_address");
    }

    Rig::FaultId Rig::fault_address_short(uint32_t first, uint32_t size, unsigned line_a, unsigned line_b)
    {
        if (line_a > 23 || line_b > 23 || line_a == line_b)
            return no_fault("fault_address_short: two lines of A0-A23");
        auto f = std::make_unique<ooe::test::AddressFault>();
        f->bytes = size;
        f->shorts.emplace_back(line_a, line_b);
        return add_overlay(std::move(f), bus_address(Space::Memory, first), "fault_address_short");
    }

    Rig::FaultId Rig::fault_floating(uint32_t first, uint32_t size, Space space)
    {
        if (!session_)
            return no_fault("no machine loaded");
        if (cpu() != "w65c816s")
            return no_fault("fault_floating: a 65816 machine's (the OO-1's is FloatingMemory)");
        auto f = std::make_unique<ooe::test::FloatingBus>();
        f->bytes = size;
        f->regs = &session_->regs816();
        return add_overlay(std::move(f), bus_address(space, first), "fault_floating");
    }

    Rig::FaultId Rig::fault_com2_loopback()
    {
        if (!session_)
            return no_fault("no machine loaded");
        auto f = std::make_unique<ooe::test::SerialFault>();
        if (!ooe::test::serial_fault_on(session_->machine(), *f))
            return no_fault("fault_com2_loopback: no serial card");
        ooe::test::SerialFault *raw = f.get();
        const FaultId id = next_fault_++;
        faults_.push_back(Fault{id, std::move(f), [raw] { raw->active = false; }});
        error_.clear();
        return id;
    }

    // The north bridge's hooks: one field of its Faults each, put back by the clear.
#define OOE_BRIDGE_FAULT(name, set, unset)                                                                            \
    do                                                                                                                \
    {                                                                                                                 \
        if (!session_)                                                                                                \
            return no_fault("no machine loaded");                                                                     \
        ooe::emu::Oo2Bridge *b = session_->machine().find<ooe::emu::Oo2Bridge>();                                     \
        if (!b)                                                                                                       \
            return no_fault(std::string(name) + ": no OO-2 north bridge");                                            \
        ooe::emu::Oo2Bridge::Faults now = b->faults();                                                                \
        [&](ooe::emu::Oo2Bridge::Faults &f) { set; }(now);                                                            \
        b->set_faults(now);                                                                                           \
        return add_hook([=] {                                                                                         \
            ooe::emu::Oo2Bridge::Faults was = b->faults();                                                            \
            [&](ooe::emu::Oo2Bridge::Faults &f) { unset; }(was);                                                       \
            b->set_faults(was);                                                                                       \
        });                                                                                                           \
    } while (false)

    Rig::FaultId Rig::fault_rompg(unsigned slot, uint8_t and_mask, uint8_t or_mask)
    {
        if (slot >= ooe::emu::Oo2Bridge::SLOTS)
            return no_fault("fault_rompg: slots 0-2");
        OOE_BRIDGE_FAULT("fault_rompg", (f.rompg_and[slot] = and_mask, f.rompg_or[slot] = or_mask),
                         (f.rompg_and[slot] = 0xFF, f.rompg_or[slot] = 0));
    }

    Rig::FaultId Rig::fault_shadow_stuck()
    {
        OOE_BRIDGE_FAULT("fault_shadow_stuck", f.shadow_stuck = true, f.shadow_stuck = false);
    }

    Rig::FaultId Rig::fault_bank_latch(uint8_t and_mask, uint8_t or_mask)
    {
        OOE_BRIDGE_FAULT("fault_bank_latch", (f.bank_and = and_mask, f.bank_or = or_mask),
                         (f.bank_and = 0xFF, f.bank_or = 0));
    }

    Rig::FaultId Rig::fault_poll_low(uint8_t id)
    {
        if (id >= ooe::emu::MODULE_IDS)
            return no_fault("fault_poll_low: IDs 0-$F");
        const uint16_t line = static_cast<uint16_t>(1u << id);
        OOE_BRIDGE_FAULT("fault_poll_low", f.poll_low = static_cast<uint16_t>(f.poll_low | line),
                         f.poll_low = static_cast<uint16_t>(f.poll_low & ~line));
    }

    Rig::FaultId Rig::fault_irqwho(uint8_t and_mask, uint8_t or_mask)
    {
        OOE_BRIDGE_FAULT("fault_irqwho", (f.irqwho_and = and_mask, f.irqwho_or = or_mask),
                         (f.irqwho_and = 0xFF, f.irqwho_or = 0));
    }

    Rig::FaultId Rig::fault_rtc_busy()
    {
        OOE_BRIDGE_FAULT("fault_rtc_busy", f.rtc_busy = true, f.rtc_busy = false);
    }

    Rig::FaultId Rig::fault_timebase(ooe::emu::Oo2Bridge::TimebaseFault kind)
    {
        OOE_BRIDGE_FAULT("fault_timebase", f.timebase = kind,
                         f.timebase = ooe::emu::Oo2Bridge::TimebaseFault::None);
    }
#undef OOE_BRIDGE_FAULT

    // DMA's hooks.
#define OOE_DMA_FAULT(name, set, unset)                                                                               \
    do                                                                                                                \
    {                                                                                                                 \
        if (!session_)                                                                                                \
            return no_fault("no machine loaded");                                                                     \
        ooe::emu::DmaController *d = dma_of(session_->machine());                                                     \
        if (!d)                                                                                                       \
            return no_fault(std::string(name) + ": no DMA controller");                                               \
        ooe::emu::DmaController::Faults now = d->faults();                                                            \
        [&](ooe::emu::DmaController::Faults &f) { set; }(now);                                                        \
        d->set_faults(now);                                                                                           \
        return add_hook([=] {                                                                                         \
            ooe::emu::DmaController::Faults was = d->faults();                                                        \
            [&](ooe::emu::DmaController::Faults &f) { unset; }(was);                                                   \
            d->set_faults(was);                                                                                       \
        });                                                                                                           \
    } while (false)

    Rig::FaultId Rig::fault_dma_register(unsigned channel, uint8_t reg, uint8_t and_mask, uint8_t or_mask)
    {
        if (channel >= ooe::emu::DmaController::CHANNELS || reg > ooe::emu::DmaController::CARD)
            return no_fault("fault_dma_register: channels 0-7, registers $0-$C");
        OOE_DMA_FAULT("fault_dma_register",
                      (f.channel = channel, f.reg = reg, f.reg_and = and_mask, f.reg_or = or_mask),
                      (f.reg_and = 0xFF, f.reg_or = 0));
    }

    Rig::FaultId Rig::fault_dma_topram_ignored()
    {
        OOE_DMA_FAULT("fault_dma_topram_ignored", f.topram_ignored = true, f.topram_ignored = false);
    }

    Rig::FaultId Rig::fault_dma_stall(unsigned channel, uint32_t left)
    {
        if (channel >= ooe::emu::DmaController::CHANNELS || !left)
            return no_fault("fault_dma_stall: channels 0-7, and a byte or more left");
        const uint8_t bit = static_cast<uint8_t>(1u << channel);
        OOE_DMA_FAULT("fault_dma_stall", (f.stall = static_cast<uint8_t>(f.stall | bit), f.stall_left = left),
                      f.stall = static_cast<uint8_t>(f.stall & ~bit));
    }
#undef OOE_DMA_FAULT

    // The protocol base's hooks, on the card in a module.
#define OOE_DP_CARD(name)                                                                                             \
    if (!session_)                                                                                                    \
        return no_fault("no machine loaded");                                                                         \
    ooe::emu::DpCard *card = session_->dp_card(module);                                                               \
    if (!card)                                                                                                        \
        return no_fault(std::string(name) + ": no protocol card in module " + std::to_string(module))

    Rig::FaultId Rig::fault_dp_never_ready(uint8_t module)
    {
        OOE_DP_CARD("fault_dp_never_ready");
        ooe::emu::Machine &m = session_->machine();
        card->set_never_ready(true);
        dp_ctrl(m, *card, ooe::emu::dp::CTRL_FWRESTART); // READY clear, and the image never comes up
        return add_hook([card, &m] {
            card->set_never_ready(false);
            dp_ctrl(m, *card, ooe::emu::dp::CTRL_FWRESTART);
        });
    }

    Rig::FaultId Rig::fault_dp_fellback(uint8_t module)
    {
        OOE_DP_CARD("fault_dp_fellback");
        ooe::emu::Machine &m = session_->machine();
        const ooe::emu::DpCard::Firmware was = card->firmware();
        ooe::emu::DpCard::Firmware f = was;
        const uint8_t run = static_cast<uint8_t>(card->running_slot() & 1), other = static_cast<uint8_t>(run ^ 1);
        f.slots[other] = f.slots[run];
        f.slots[other].state = ooe::emu::DpCard::SLOT_TRIAL;
        f.slots[other].comes_up = false; // the image marked to boot fails its own checks
        f.boot = other;
        card->set_firmware(f);
        dp_ctrl(m, *card, ooe::emu::dp::CTRL_FWRESTART);
        return add_hook([card, &m, was] {
            card->set_firmware(was);
            dp_ctrl(m, *card, ooe::emu::dp::CTRL_FWRESTART);
        });
    }

    Rig::FaultId Rig::fault_dp_register(uint8_t module, uint32_t offset, uint8_t and_mask, uint8_t or_mask)
    {
        OOE_DP_CARD("fault_dp_register");
        if (offset < ooe::emu::dp::OWN_SIZE || offset >= ooe::emu::dp::REGS_END)
            return no_fault("fault_dp_register: the protocol's registers, $080-$0BF");
        card->set_register_fault(offset, and_mask, or_mask);
        return add_hook([card] { card->set_register_fault(0, 0xFF, 0); });
    }

    Rig::FaultId Rig::fault_dp_identify(uint8_t module, unsigned index, uint8_t x)
    {
        OOE_DP_CARD("fault_dp_identify");
        if (index >= 64 || !x)
            return no_fault("fault_dp_identify: bytes 0-63, and a bit to flip");
        card->set_identify_fault(index, x);
        return add_hook([card] { card->set_identify_fault(0, 0); });
    }

    Rig::FaultId Rig::fault_dp_selftest(uint8_t module, uint32_t parts)
    {
        OOE_DP_CARD("fault_dp_selftest");
        card->set_faults(parts);
        return add_hook([card] { card->set_faults(0); });
    }

    Rig::FaultId Rig::fault_dp_memory(uint8_t module, uint32_t addr, uint8_t and_mask, uint8_t or_mask)
    {
        OOE_DP_CARD("fault_dp_memory");
        if (addr >= card->memory_size())
            return no_fault("fault_dp_memory: past the card's memory");
        card->set_memory_fault(addr, and_mask, or_mask);
        return add_hook([card] { card->set_memory_fault(UINT32_MAX, 0xFF, 0); });
    }

    Rig::FaultId Rig::fault_dp_irq_dead(uint8_t module)
    {
        OOE_DP_CARD("fault_dp_irq_dead");
        card->set_irq_dead(true);
        return add_hook([card] { card->set_irq_dead(false); });
    }
#undef OOE_DP_CARD

    Rig::FaultId Rig::fault_sd_read(uint64_t lba)
    {
        if (!session_ || !session_->sd())
            return no_fault("fault_sd_read: no SD card");
        ooe::emu::SdCard *sd = session_->sd();
        sd->set_read_fault(lba);
        return add_hook([sd] { sd->set_read_fault(ooe::emu::SdCard::NO_LBA); });
    }

    Rig::FaultId Rig::fault_sd_read(unsigned unit, uint64_t lba)
    {
        if (!session_ || !session_->sd())
            return no_fault("fault_sd_read: no SD card");
        if (unit >= ooe::emu::SdCard::UNITS)
            return no_fault("fault_sd_read: unit " + std::to_string(unit) + " (0-7)");
        ooe::emu::SdCard *sd = session_->sd();
        sd->set_read_fault(lba, unit);
        return add_hook([sd] { sd->set_read_fault(ooe::emu::SdCard::NO_LBA); });
    }

    Rig::FaultId Rig::fault_sd_dataw_swapped()
    {
        if (!session_ || !session_->sd() || session_->sd()->revision() < 2)
            return no_fault("fault_sd_dataw_swapped: no SD card with DATAW (revision 2)");
        ooe::emu::SdCard *sd = session_->sd();
        sd->set_dataw_swapped(true);
        return add_hook([sd] { sd->set_dataw_swapped(false); });
    }

    Rig::FaultId Rig::fault_sound_codec(int32_t ppm)
    {
        ooe::emu::DpSound *snd = session_ ? session_->machine().find<ooe::emu::DpSound>() : nullptr;
        if (!snd)
            return no_fault("fault_sound_codec: no OO-2 sound card");
        if (!ppm || ppm < -500'000 || ppm > 500'000)
            return no_fault("fault_sound_codec: -500,000 to 500,000 ppm, not 0");
        snd->set_codec_fault(ppm);
        return add_hook([snd] { snd->set_codec_fault(0); });
    }
} // namespace ooe::test_api
