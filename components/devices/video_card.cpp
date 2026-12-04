/**
 * @file video_card.cpp
 * @brief The backplane's video card.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "video_card.h"

#include "backplane_bridge.h"
#include "splash_rom.h"
#include "video_raster.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace ooe::emu
{
    namespace
    {
        constexpr uint32_t BLACK = raster::BLACK;
        constexpr uint16_t SCROLL_MASK = 0x3FF;
        constexpr unsigned BLINK_FRAMES = raster::BLINK_FRAMES; ///< Apple II mode's flashing characters

        uint8_t lo(uint16_t v) { return static_cast<uint8_t>(v); }
        uint8_t hi(uint16_t v) { return static_cast<uint8_t>(v >> 8); }
        void set_lo(uint16_t &v, uint8_t b) { v = static_cast<uint16_t>((v & 0xFF00) | b); }
        void set_hi(uint16_t &v, uint8_t b, uint16_t mask) { v = static_cast<uint16_t>(((b << 8) | (v & 0xFF)) & mask); }

        /// The card's own splash ROM (splashgen.py's image, splash_rom.h): the shared renderer draws it.
        const raster::Splash SPLASH_ROM{splash_rom::DATA, splash_rom::SIZE};
    } // namespace

    VideoCard::VideoCard() : memory_(MEMORY_SIZE, 0), front_(WIDTH * HEIGHT, BLACK), back_(WIDTH * HEIGHT, BLACK)
    {
        bus_reset(); // the registers' reset values: SLOTn = n
        plan();
    }

    uint32_t VideoCard::rgba(uint16_t rgb12) { return raster::rgba(rgb12); }

    void VideoCard::reset()
    {
        bus_reset();
        catch_up_self(); // on a bus: the beam starts again from now
        x_ = y_ = 0;
        frames_ = 0;
        from_ = now_;
        dots_ = 0;
        plan();
        reschedule();
        front_.assign(front_.size(), BLACK);
        back_.assign(back_.size(), BLACK);
    }

    void VideoCard::bus_reset()
    {
        ctrl_ = border_ = 0;
        palbase_ = live_palbase_ = sprbase_ = live_sprbase_ = 0;
        ien_ = isr_ = 0;
        sprctl_ = 0;
        coll_ = frame_coll_ = 0;
        match_line_ = 0;
        layers_ = {};
        for (unsigned n = 0; n < slot_.size(); ++n)
            slot_[n] = static_cast<uint16_t>(n); // the aperture shows card memory $000000-$00FFFF
        paddr_ = 0;
        pstep_ = 1;
        pctl_ = 0;
        splash_ = 0;
        splash_live_ = false;
        splash_frame_ = 0;
    }

    bool VideoCard::apple_mode() const { return bridge_ && bridge_->apple(); }

    uint8_t VideoCard::aperture_peek(uint32_t offset) const
    {
        if (apple_mode())
            return 0xFF; // the card ignores the cycle: a floating bus
        offset &= APERTURE_SIZE - 1;
        return card_peek(uint32_t{slot_[offset / SLOT_SIZE]} * SLOT_SIZE + offset % SLOT_SIZE);
    }

    void VideoCard::aperture_write(uint32_t offset, uint8_t data)
    {
        if (apple_mode())
            return;
        offset &= APERTURE_SIZE - 1;
        card_poke(uint32_t{slot_[offset / SLOT_SIZE]} * SLOT_SIZE + offset % SLOT_SIZE, data);
    }

    namespace
    {
        /// Hex, `$` optional, at most `digits` of them.
        bool parse_hex(std::string s, unsigned digits, uint32_t &value)
        {
            if (!s.empty() && s[0] == '$')
                s.erase(0, 1);
            if (s.empty() || s.size() > digits)
                return false;
            for (const char c : s)
                if (!std::isxdigit(static_cast<unsigned char>(c)))
                    return false;
            value = static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 16));
            return true;
        }
    } // namespace

    std::string VideoCard::command(const std::vector<std::string> &args)
    {
        const char *usage = "vram ADDR [N] | vram ADDR = BYTE...: card memory, ADDR 24-bit hex, N decimal (1-4096)\n";
        uint32_t addr = 0;
        if (args.empty() || !parse_hex(args[0], 6, addr))
            return usage;
        unsigned count = 16;
        if (args.size() >= 2 && args[1] == "=")
        {
            if (args.size() == 2)
                return usage;
            std::vector<uint8_t> bytes;
            for (size_t i = 2; i < args.size(); ++i)
            {
                uint32_t v = 0;
                if (!parse_hex(args[i], 2, v))
                    return "bad byte '" + args[i] + "'\n";
                bytes.push_back(static_cast<uint8_t>(v));
            }
            for (size_t i = 0; i < bytes.size(); ++i)
                card_poke((addr + static_cast<uint32_t>(i)) & 0xFFFFFF, bytes[i]);
            count = static_cast<unsigned>(bytes.size());
        }
        else if (args.size() == 2)
        {
            char *end = nullptr;
            const unsigned long n = std::strtoul(args[1].c_str(), &end, 10);
            if (args[1].empty() || *end != '\0' || n == 0 || n > 4096)
                return usage;
            count = static_cast<unsigned>(n);
        }
        else if (args.size() > 2)
            return usage;
        std::string out;
        for (unsigned row = 0; row < count; row += 16)
        {
            const uint32_t at = (addr + row) & 0xFFFFFF;
            std::string hex, text;
            for (unsigned i = 0; i < 16 && row + i < count; ++i)
            {
                const uint8_t v = card_peek((at + i) & 0xFFFFFF);
                char b[4];
                std::snprintf(b, sizeof b, "%02X ", v);
                hex += b;
                text += std::isprint(v) ? static_cast<char>(v) : '.';
            }
            char line[96];
            std::snprintf(line, sizeof line, "%06X  %-48s %s\n", static_cast<unsigned>(at), hex.c_str(), text.c_str());
            out += line;
        }
        return out;
    }

    void VideoCard::port_step()
    {
        const uint32_t size = static_cast<uint32_t>(memory_.size());
        if (paddr_ < size) // wrap at the fitted memory's end
        {
            const uint32_t step = pstep_ % size;
            paddr_ = pctl_ & Rev2::PCTL_DOWN ? (paddr_ + size - step) % size : (paddr_ + step) % size;
        }
        else // past it (software wrote it there): the 24-bit counter
            paddr_ = (pctl_ & Rev2::PCTL_DOWN ? paddr_ - pstep_ : paddr_ + pstep_) & 0xFFFFFF;
    }

    uint8_t VideoCard::port_read()
    {
        const uint8_t v = card_peek(paddr_);
        port_step();
        return v;
    }

    void VideoCard::port_write(uint8_t data)
    {
        card_poke(paddr_, data);
        port_step();
    }

    uint8_t VideoCard::dack_read(bool)
    {
        if (!(pctl_ & Rev2::PCTL_FROM_CARD))
            return 0xFF; // the port is taking bytes, not giving them: nothing drives the bus
        return port_read();
    }

    void VideoCard::dack_write(uint8_t data, bool)
    {
        if (!(pctl_ & Rev2::PCTL_FROM_CARD))
            port_write(data);
    }

    uint16_t VideoCard::dack_read_word(bool)
    {
        if (!(pctl_ & Rev2::PCTL_FROM_CARD))
            return 0xFFFF; // taking, not giving: D0-D15 float, and PADDR stays
        const uint8_t even = port_read(); // D0-D7 first, then a PSTEP step
        return static_cast<uint16_t>(port_read() << 8 | even);
    }

    void VideoCard::dack_write_word(uint16_t data, bool)
    {
        if (pctl_ & Rev2::PCTL_FROM_CARD)
            return; // giving, not taking: the word is dropped
        port_write(static_cast<uint8_t>(data));
        port_write(static_cast<uint8_t>(data >> 8));
    }

    uint8_t VideoCard::read(uint32_t offset)
    {
        if (offset == Rev2::PDATA)
            return port_read();
        return peek(offset);
    }

    uint8_t VideoCard::peek(uint32_t offset) const
    {
        if (offset >= LAYER0 && offset < LAYER1 + 0x10)
        {
            const Layer &l = layers_[(offset - LAYER0) >> 4];
            switch (offset & 0xF)
            {
            case CONFIG: return l.config;
            case Rev2::MAPBASE: return lo(l.mapbase);
            case Rev2::MAPBASE + 1: return hi(l.mapbase);
            case Rev2::TILEBASE: return lo(l.tilebase);
            case Rev2::TILEBASE + 1: return hi(l.tilebase);
            case Rev2::HSCROLL: return lo(l.hscroll);
            case Rev2::HSCROLL + 1: return hi(l.hscroll);
            case Rev2::VSCROLL: return lo(l.vscroll);
            case Rev2::VSCROLL + 1: return hi(l.vscroll);
            case Rev2::PALOFS: return l.palofs;
            default: return 0; // reserved
            }
        }
        if (offset >= Rev2::SLOT0 && offset < Rev2::SLOT0 + 8)
        {
            const uint16_t v = slot_[(offset - Rev2::SLOT0) / 2];
            return offset & 1 ? hi(v) : lo(v);
        }
        switch (offset)
        {
        case CTRL: return ctrl_;
        case BORDER: return border_;
        case IEN: return ien_;
        case ISR: return isr_;
        case LINE: return lo(static_cast<uint16_t>(beam_line()));
        case LINE + 1: return hi(static_cast<uint16_t>(beam_line()));
        case STATUS: return static_cast<uint8_t>((beam_line() >= HEIGHT ? IN_VBLANK : 0) | coll_);
        case SPLASH: return splash_;
        case Rev2::PALBASE: return lo(palbase_);
        case Rev2::PALBASE + 1: return hi(palbase_);
        case Rev2::SPRBASE: return lo(sprbase_);
        case Rev2::SPRBASE + 1: return hi(sprbase_);
        case Rev2::SPRCTL: return sprctl_;
        case Rev2::PADDR: return static_cast<uint8_t>(paddr_);
        case Rev2::PADDR + 1: return static_cast<uint8_t>(paddr_ >> 8);
        case Rev2::PADDR + 2: return static_cast<uint8_t>(paddr_ >> 16);
        case Rev2::PDATA: return card_peek(paddr_); // peek: the address stays
        case Rev2::PSTEP: return lo(pstep_);
        case Rev2::PSTEP + 1: return hi(pstep_);
        case Rev2::PCTL: return pctl_;
        case Rev2::MEMSIZE: return static_cast<uint8_t>(memory_.size() >> 16);
        case ID_REG: return ID;
        default: return 0; // reserved
        }
    }

    void VideoCard::write(uint32_t offset, uint8_t data)
    {
        if (offset >= LAYER0 && offset < LAYER1 + 0x10)
        {
            Layer &l = layers_[(offset - LAYER0) >> 4];
            switch (offset & 0xF)
            {
            case CONFIG: l.config = data; break;
            case Rev2::MAPBASE: set_lo(l.mapbase, data); break;
            case Rev2::MAPBASE + 1: set_hi(l.mapbase, data, 0xFFFF); break;
            case Rev2::TILEBASE: set_lo(l.tilebase, data); break;
            case Rev2::TILEBASE + 1: set_hi(l.tilebase, data, 0xFFFF); break;
            case Rev2::HSCROLL: set_lo(l.hscroll, data); break;
            case Rev2::HSCROLL + 1: set_hi(l.hscroll, data, SCROLL_MASK); break;
            case Rev2::VSCROLL: set_lo(l.vscroll, data); break;
            case Rev2::VSCROLL + 1: set_hi(l.vscroll, data, SCROLL_MASK); break;
            case Rev2::PALOFS: l.palofs = data & 0x0F; break;
            default: break;
            }
            return;
        }
        if (offset >= Rev2::SLOT0 && offset < Rev2::SLOT0 + 8)
        {
            uint16_t &v = slot_[(offset - Rev2::SLOT0) / 2];
            if (offset & 1)
                set_hi(v, data, 0xFFFF);
            else
                set_lo(v, data);
            return;
        }
        switch (offset)
        {
        case CTRL: ctrl_ = data & 0x0F; break;
        case BORDER: border_ = data; break;
        case IEN: ien_ = data & 0x07; break;
        case ISR: isr_ = static_cast<uint8_t>(isr_ & ~data); break;
        case LINE: set_lo(match_line_, data); break;
        case LINE + 1: set_hi(match_line_, data, SCROLL_MASK); break;
        case SPLASH: splash_ = data & SPLASH_ON; break;
        case Rev2::PALBASE: set_lo(palbase_, data); break;
        case Rev2::PALBASE + 1: set_hi(palbase_, data, 0xFFFF); break;
        case Rev2::SPRBASE: set_lo(sprbase_, data); break;
        case Rev2::SPRBASE + 1: set_hi(sprbase_, data, 0xFFFF); break;
        case Rev2::SPRCTL: sprctl_ = data & Rev2::SPR_FULL; break;
        case Rev2::PADDR: paddr_ = (paddr_ & 0xFFFF00) | data; break;
        case Rev2::PADDR + 1: paddr_ = (paddr_ & 0xFF00FF) | uint32_t{data} << 8; break;
        case Rev2::PADDR + 2: paddr_ = (paddr_ & 0x00FFFF) | uint32_t{data} << 16; break;
        case Rev2::PDATA: port_write(data); break;
        case Rev2::PSTEP: set_lo(pstep_, data); break;
        case Rev2::PSTEP + 1: set_hi(pstep_, data, 0xFFFF); break;
        case Rev2::PCTL: pctl_ = data & 0x07; break;
        default: break; // MEMSIZE and ID are read-only; the rest reserved
        }
    }

    void VideoCard::advance_to(timebase::Tick t)
    {
        if (t <= now_)
            return;
        now_ = t;
        if (t < event_)
            return; // the beam is between its events: nothing it does shows until the next
        const uint64_t dots = DOT.cycles_at(t - from_);
        advance(dots - dots_);
        dots_ = dots;
        plan();
    }

    void VideoCard::plan()
    {
        const unsigned to = (x_ < WIDTH ? WIDTH : LINE_CLOCKS) - x_; // the dot clocks to the next event
        event_ = from_ + DOT.time_of(dots_ + to);
    }

    void VideoCard::advance(uint64_t clocks)
    {
        while (clocks)
        {
            const unsigned to = (x_ < WIDTH ? WIDTH : LINE_CLOCKS) - x_; // the next event
            if (clocks < to)
            {
                x_ += static_cast<unsigned>(clocks);
                return;
            }
            clocks -= to;
            if (x_ < WIDTH)
            {
                x_ = WIDTH;
                if (y_ < HEIGHT)
                    draw_line(y_);
            }
            else
            {
                x_ = 0;
                y_ = y_ + 1 == LINES ? 0 : y_ + 1;
                start_line(y_);
            }
        }
    }

    void VideoCard::start_line(unsigned y)
    {
        if (y == match_line_)
            isr_ |= LINE_MATCH;
        if (y != HEIGHT)
            return;
        // vertical blank: latch, and the frame is done
        live_palbase_ = palbase_;
        live_sprbase_ = sprbase_;
        for (Layer &l : layers_)
        {
            l.live_mapbase = l.mapbase;
            l.live_tilebase = l.tilebase;
            l.live_hscroll = l.hscroll;
            l.live_vscroll = l.vscroll;
        }
        splash_vblank();
        front_.swap(back_);
        ++frames_;
        isr_ |= VBLANK;
        if (frame_coll_) // the frame just drawn had a collision
        {
            coll_ = frame_coll_;
            frame_coll_ = 0;
            isr_ |= COLLISION;
        }
    }

    void VideoCard::draw_line(unsigned y)
    {
        uint32_t *out = &back_[static_cast<size_t>(y) * WIDTH];
        if (apple_mode())
        {
            draw_apple(y, out); // the IIe's display; the native registers are out of reach
            return;
        }
        if (splash_live_)
        {
            draw_splash(y, out); // the whole screen, whatever CTRL says
            return;
        }
        if (!(ctrl_ & DISPLAY))
        {
            for (unsigned x = 0; x < WIDTH; ++x)
                out[x] = BLACK;
            return;
        }
        // The palette as it is now: a fade by DMA shows from the next line. The layers and sprites as
        // video_raster.h draws them, at revision 2's fixed rows.
        const raster::Memory mem{memory_.data(), memory_.size()};
        std::array<uint32_t, 256> pal;
        raster::read_palette(mem, base(live_palbase_), pal);
        const raster::LayerView v0 = view(layers_[0]), v1 = view(layers_[1]);
        raster::Scene scene;
        scene.palette = &pal;
        scene.ctrl = ctrl_;
        scene.border = border_;
        scene.full = sprctl_ & Rev2::SPR_FULL;
        scene.layer0 = &v0;
        scene.layer1 = &v1;
        scene.sprites = true;
        scene.sprtab = base(live_sprbase_);
        scene.sprimg = 0; // an entry's image is a card address in 256-byte units
        raster::compose_line(mem, scene, y, frames_, frame_coll_, out);
    }

    raster::LayerView VideoCard::view(const Layer &l) const
    {
        raster::LayerView v;
        v.config = l.config;
        v.map = base(l.live_mapbase);
        v.tile = base(l.live_tilebase);
        v.hscroll = l.live_hscroll;
        v.vscroll = l.live_vscroll;
        v.palofs = l.palofs;
        switch (l.config & 0x07) // revision 2's rows, and where its scrolls wrap
        {
        case MONO:
            v.stride = WIDTH / 8;
            v.wrap_w = WIDTH;
            v.wrap_h = HEIGHT;
            break;
        case BITMAP256:
            v.stride = 256;
            v.wrap_w = 256;
            v.wrap_h = 240;
            break;
        case BITMAP512:
            v.stride = 256;
            v.wrap_w = 512;
            v.wrap_h = HEIGHT;
            break;
        case BITMAP640:
            v.stride = BITMAP640_ROW;
            v.wrap_w = BITMAP640_ROW;
            v.wrap_h = HEIGHT;
            break;
        case DIRECT640:
            v.stride = DIRECT640_ROW;
            v.wrap_w = WIDTH;
            v.wrap_h = HEIGHT;
            break;
        default:
            break;
        }
        return v;
    }

    void VideoCard::draw_apple(unsigned y, uint32_t *out) const
    {
        // The IIe's display, drawn as the OO-2's card draws it (video_raster.h), from banks 0 and 1 and the
        // character set at APPLE_CHARS in card memory.
        raster::draw_apple(raster::Memory{memory_.data(), memory_.size()}, APPLE_CHARS, apple_ram_,
                           bridge_->apple_switches(), frames_, y, out);
    }

    bool write_ppm(const VideoCard &card, const std::string &path)
    {
        std::FILE *f = std::fopen(path.c_str(), "wb");
        if (!f)
            return false;
        std::fprintf(f, "P6\n%u %u\n255\n", VideoCard::WIDTH, VideoCard::HEIGHT);
        std::vector<uint8_t> rgb;
        rgb.reserve(size_t{VideoCard::WIDTH} * VideoCard::HEIGHT * 3);
        for (size_t i = 0; i < size_t{VideoCard::WIDTH} * VideoCard::HEIGHT; ++i)
        {
            const uint32_t px = card.frame()[i];
            rgb.push_back(static_cast<uint8_t>(px));
            rgb.push_back(static_cast<uint8_t>(px >> 8));
            rgb.push_back(static_cast<uint8_t>(px >> 16));
        }
        const bool ok = std::fwrite(rgb.data(), 1, rgb.size(), f) == rgb.size();
        return std::fclose(f) == 0 && ok;
    }
    // --- the boot splash ----------------------------------------------------------

    void VideoCard::splash_vblank()
    {
        if (!(splash_ & SPLASH_ON))
        {
            splash_live_ = false; // stopped: the layers from this frame
            return;
        }
        if (!splash_live_)
        {
            splash_live_ = true; // started: frame 0 is the frame about to be drawn
            splash_frame_ = 0;
        }
        else if (++splash_frame_ >= SPLASH_ROM.frames())
        {
            splash_live_ = false; // over: the layers again, and SPLASH reads 0
            splash_ = 0;
            splash_frame_ = 0;
        }
    }

    void VideoCard::draw_splash(unsigned y, uint32_t *out) const { SPLASH_ROM.draw_line(splash_frame_, y, out); }
} // namespace ooe::emu
