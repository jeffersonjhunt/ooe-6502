/**
 * @file dp_video.cpp
 * @brief The OO-2's video card on the device protocol's base (dp_video.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "dp_video.h"

#include "oo2_bridge.h"

#include <algorithm>
#include <cstdlib>

namespace ooe::emu
{
    namespace
    {
        uint8_t lo(uint32_t v) { return static_cast<uint8_t>(v); }
        uint8_t hi(uint32_t v) { return static_cast<uint8_t>(v >> 8); }

        DpCard::Identity video_identity(DpVideo::Firmware fw, unsigned mem_mb)
        {
            DpCard::Identity i;
            i.id = DpVideo::ID;
            i.cls = dp::CLASS_VIDEO;
            i.device = DpVideo::DEVICE;
            i.hwrev = 1;
            i.memsize = static_cast<uint16_t>(mem_mb * 16); // 64 KB units: 128 for 8 MB, 512 for 32 MB
            i.features[0] = dp::F_FWUPDATE | dp::F_READ | dp::F_WIDE | dp::F_APERTURE | dp::F_SELFTEST; // $1F
            i.features[2] = DpVideo::F_DRAW | DpVideo::F_APPLE | DpVideo::F_MODES | DpVideo::F_CURSOR |
                            DpVideo::F_POINTER; // SNES reserved
            if (fw >= DpVideo::FW_1_1) // bitmap 256's WIDE (oo-2 issue 36)
            {
                i.fw_minor = 1;
                i.features[2] |= DpVideo::F_WIDE256 | DpVideo::F_BANK; // and BANK surfaces
                i.bank = true;
            }
            if (fw >= DpVideo::FW_1_2) // SCOLS (oo-2 issue 42)
            {
                i.fw_minor = 2;
                i.features[3] = DpVideo::F3_SCOLS;
            }
            i.name = "OO-2 video";
            i.run_base = 0;
            i.run_size = DpVideo::APERTURE_SIZE;
            i.aperture_at = DpVideo::APERTURE;
            return i;
        }

        unsigned bits_of(uint8_t format)
        {
            switch (format)
            {
            case DpVideo::FMT_I1:
                return 1;
            case DpVideo::FMT_I4:
                return 4;
            case DpVideo::FMT_I8:
                return 8;
            case DpVideo::FMT_RGB444:
                return 16;
            default:
                return 0;
            }
        }

        /// A pixel value's bits in a format: its low bits, or RGB444's word with bits 14-12 written 0.
        uint32_t format_mask(uint8_t format)
        {
            switch (format)
            {
            case DpVideo::FMT_I1:
                return 0x1;
            case DpVideo::FMT_I4:
                return 0xF;
            case DpVideo::FMT_I8:
                return 0xFF;
            default:
                return 0x8FFF;
            }
        }
    } // namespace

    // ---- the screen modes ------------------------------------------------------------------------------------

    const std::array<DpVideo::Mode, DpVideo::MODE_COUNT> &DpVideo::modes()
    {
        // hw/design.md, "A mode's entry": 640 x 480 (the OO-1's timing, /RESET's) and VESA's 800 x 600 at 60 Hz
        // (40 pixels of front porch, 128 of sync, 88 of back; 1 line, 4, 23), the syncs positive. DIRECT,
        // SPRITES, SPRDIRECT and FETCHES are "The bandwidth budget by mode"'s.
        static const std::array<Mode, MODE_COUNT> list = {{
            {640, 480, 5994, 800, 525, 25'175, 0, 10, 2, 32, 32, 290, DOT},
            {800, 600, 6032, 1056, 628, 40'000, MF_HPOS | MF_VPOS, 10, 1, 32, 16, 240,
             *timebase::ClockDomain::rational({40'000'000, 1})},
        }};
        return list;
    }

    std::array<uint8_t, 32> DpVideo::Mode::info() const
    {
        std::array<uint8_t, 32> b{}; // the reserved bytes 0
        auto put16 = [&](unsigned at, uint32_t v) {
            b[at] = static_cast<uint8_t>(v);
            b[at + 1] = static_cast<uint8_t>(v >> 8);
        };
        put16(0x00, width);
        put16(0x02, height);
        put16(0x04, refresh);
        put16(0x06, htotal);
        put16(0x08, vtotal);
        put16(0x0A, pclk_khz);
        put16(0x0C, pclk_khz >> 16);
        b[0x0E] = flags;
        b[0x0F] = sprwrap;
        b[0x10] = direct;
        b[0x11] = sprites;
        b[0x12] = sprdirect;
        put16(0x14, fetches);
        return b;
    }

    DpVideo::DpVideo(Firmware fw, unsigned mem_mb)
        : DpCard(video_identity(fw, mem_mb)), wide_fw_(fw >= FW_1_1), scols_fw_(fw >= FW_1_2), front_(size_t{WIDTH} * HEIGHT, raster::BLACK), back_(size_t{WIDTH} * HEIGHT, raster::BLACK)
    {
        plan();
    }

    uint32_t DpVideo::pitch_of(unsigned width, uint8_t format)
    {
        const uint32_t bits = uint32_t{width} * bits_of(format);
        return (bits + 15) / 16 * 2;
    }

    // ---- the aperture ------------------------------------------------------------------------------------

    uint8_t DpVideo::aperture_peek(uint32_t offset) const
    {
        const uint32_t at = identity().run_base + (offset & (APERTURE_SIZE - 1));
        return at < memory_size() ? memory()[at] : 0xFF;
    }

    void DpVideo::aperture_write(uint32_t offset, uint8_t data)
    {
        const uint32_t at = identity().run_base + (offset & (APERTURE_SIZE - 1));
        if (at < memory_size())
            memory()[at] = data;
    }

    // ---- its own registers -------------------------------------------------------------------------------

    uint8_t DpVideo::own_peek(uint32_t o) const
    {
        if (o >= LAYER0 && o < LAYER1 + 0x10)
        {
            const Layer &l = layers_[(o - LAYER0) >> 4];
            switch (o & 0xF)
            {
            case CONFIG: return l.config;
            case MAP: return lo(l.map);
            case MAP + 1: return hi(l.map);
            case TILE: return lo(l.tile);
            case TILE + 1: return hi(l.tile);
            case HSCROLL: return lo(l.hscroll);
            case HSCROLL + 1: return hi(l.hscroll);
            case VSCROLL: return lo(l.vscroll);
            case VSCROLL + 1: return hi(l.vscroll);
            case PALOFS: return l.palofs;
            case CELLW:
            case CELLH:
            case COLS:
            case ROWS:
            case COLSHI:
            case ROWSHI: return l.cells[(o & 0xF) - CELLW];
            default: return 0; // reserved
            }
        }
        if (o >= MODEINFO && o < MODEINFO + 32)
            return modesel_ < MODE_COUNT ? modes()[modesel_].info()[o - MODEINFO] : 0; // 0 past the end
        const uint32_t apbase = identity().run_base >> 16;
        switch (o)
        {
        case CTRL: return ctrl_;
        case BORDER: return border_;
        case IEN: return ien_;
        case ISR: return isr_;
        case LINE: return lo(y_);
        case LINE + 1: return hi(y_);
        case STATUS:
            return static_cast<uint8_t>((y_ >= mode().height ? ST_VBLANK : 0) | (surfbad_ ? ST_SURFBAD : 0) | coll_);
        case SPLASH: return splash_;
        case PAL: return lo(pal_reg_);
        case PAL + 1: return hi(pal_reg_);
        case SPRTAB: return lo(sprtab_reg_);
        case SPRTAB + 1: return hi(sprtab_reg_);
        case SPRCTL: return sprctl_;
        case VMODE: return 0; // native: the SNES mode is reserved
        case SPRIMG: return lo(sprimg_reg_);
        case SPRIMG + 1: return hi(sprimg_reg_);
        case SPLASHSRC: return lo(splashsrc_reg_);
        case SPLASHSRC + 1: return hi(splashsrc_reg_);
        case APBASE: return lo(apbase);
        case APBASE + 1: return hi(apbase);
        case SCREEN: return lo(screen_reg_);
        case SCREEN + 1: return hi(screen_reg_);
        case MODES: return lo(static_cast<uint32_t>(MODE_COUNT));
        case MODES + 1: return hi(static_cast<uint32_t>(MODE_COUNT));
        case MODESEL: return lo(modesel_);
        case MODESEL + 1: return hi(modesel_);
        case PTRCTL: return pointer_.ctl;
        case PTRPAL: return pointer_.pal;
        case PTRX: return lo(pointer_.x);
        case PTRX + 1: return hi(pointer_.x);
        case PTRY: return lo(pointer_.y);
        case PTRY + 1: return hi(pointer_.y);
        case PTRHOTX: return pointer_.hot_x;
        case PTRHOTY: return pointer_.hot_y;
        case PTRIMG: return lo(pointer_.img);
        case PTRIMG + 1: return hi(pointer_.img);
        case CURCTL: return cursor_.ctl;
        case CURBLINK: return cursor_.blink;
        case CURTOP: return cursor_.top;
        case CURBOT: return cursor_.bottom;
        case CURX: return lo(cursor_.x);
        case CURX + 1: return hi(cursor_.x);
        case CURY: return lo(cursor_.y);
        case CURY + 1: return hi(cursor_.y);
        case CURCOL: return cursor_.colour;
        case ID_REG: return ID;
        default: return 0; // reserved
        }
    }

    void DpVideo::own_write(uint32_t o, uint8_t data)
    {
        // A 16-bit register: the low byte waits for the high one, then both take effect.
        auto high = [&](uint16_t &reg, uint32_t low_at, uint16_t mask) {
            reg = static_cast<uint16_t>((low_[low_at] | uint32_t{data} << 8) & mask);
        };
        if (o >= LAYER0 && o < LAYER1 + 0x10)
        {
            Layer &l = layers_[(o - LAYER0) >> 4];
            switch (o & 0xF)
            {
            case CONFIG: l.config = data; break;
            case MAP + 1: high(l.map, o - 1, 0xFFFF); break;
            case TILE + 1: high(l.tile, o - 1, 0xFFFF); break;
            case HSCROLL + 1: high(l.hscroll, o - 1, 0xFFFF); break; // 16 bits, taken modulo the extent
            case VSCROLL + 1: high(l.vscroll, o - 1, 0xFFFF); break;
            case PALOFS: l.palofs = data & 0x0F; break;
            case CELLW:
            case CELLH:
            case COLS:
            case ROWS:
            case COLSHI:
            case ROWSHI: l.cells[(o & 0xF) - CELLW] = data; break; // as written: a value out of range shows nothing
            case MAP:
            case TILE:
            case HSCROLL:
            case VSCROLL: low_[o] = data; break;
            default: break; // reserved
            }
            return;
        }
        switch (o)
        {
        case CTRL: ctrl_ = data & 0x0F; break;
        case BORDER: border_ = data; break;
        case IEN: ien_ = data & 0x07; break;
        case ISR: isr_ = static_cast<uint8_t>(isr_ & ~data); break;
        case LINE + 1: high(match_line_, LINE, 0xFFFF); break; // one of VTOTAL or more never matches
        case SPLASH:
            if (!(data & SPLASH_ON))
                splash_ = 0; // it stops at the next vertical blank
            else
            {
                const Latched src = latch(splashsrc_reg_);
                const raster::Splash image(src.exists ? memory() + src.addr : nullptr, src.size);
                if (image.valid())
                    splash_ = SPLASH_ON;
                else
                {
                    splash_ = 0; // not an image: SPLASH reads 0 at once, and SURFBAD says why
                    surfbad_ = true;
                }
            }
            break;
        case PAL + 1: high(pal_reg_, PAL, 0xFFFF); break;
        case SPRTAB + 1: high(sprtab_reg_, SPRTAB, 0xFFFF); break;
        case SPRCTL: sprctl_ = data & SPR_FULL; break;
        case SPRIMG + 1: high(sprimg_reg_, SPRIMG, 0xFFFF); break;
        case SPLASHSRC + 1: high(splashsrc_reg_, SPLASHSRC, 0xFFFF); break;
        case SCREEN + 1:
        {
            const uint16_t n = static_cast<uint16_t>(low_[SCREEN] | data << 8);
            if (n < MODE_COUNT)
                screen_reg_ = n; // taken at the next vertical blank; an index past the list is ignored
            break;
        }
        case MODESEL + 1: high(modesel_, MODESEL, 0xFFFF); break; // at once; past the list MODEINFO reads 0
        // The pointer and the cursor: as written, taken at the next vertical blank (latch_all()). A write to
        // CURCTL, CURX or CURY restarts the cursor's blink, shown, from the frame that takes it.
        case PTRCTL: pointer_.ctl = data & PTR_SHOW; break;
        case PTRPAL: pointer_.pal = data & 0x0F; break;
        case PTRX + 1: high(pointer_.x, PTRX, 0xFFFF); break;
        case PTRY + 1: high(pointer_.y, PTRY, 0xFFFF); break;
        case PTRHOTX: pointer_.hot_x = data; break;
        case PTRHOTY: pointer_.hot_y = data; break;
        case PTRIMG + 1: high(pointer_.img, PTRIMG, 0xFFFF); break;
        case CURCTL:
            cursor_.ctl = data & (CUR_SHOW | CUR_L1 | CUR_OWNCOL);
            cursor_moved_ = true;
            break;
        case CURBLINK: cursor_.blink = data; break;
        case CURTOP: cursor_.top = data; break;
        case CURBOT: cursor_.bottom = data; break;
        case CURX + 1:
            high(cursor_.x, CURX, 0xFFFF);
            cursor_moved_ = true;
            break;
        case CURY + 1:
            high(cursor_.y, CURY, 0xFFFF);
            cursor_moved_ = true;
            break;
        case CURCOL: cursor_.colour = data; break;
        case PTRX:
        case PTRY:
        case PTRIMG:
        case CURX:
        case CURY:
        case LINE:
        case PAL:
        case SPRTAB:
        case SPRIMG:
        case SPLASHSRC:
        case SCREEN:
        case MODESEL: low_[o] = data; break;
        default: break; // VMODE (only native), STATUS, APBASE, MODES, MODEINFO and ID read-only; the rest reserved
        }
    }

    void DpVideo::class_reset()
    {
        ctrl_ = border_ = ien_ = isr_ = splash_ = sprctl_ = 0;
        match_line_ = 0;
        screen_reg_ = modesel_ = 0;
        if (screen_ != 0) // the screen at entry 0 at once: the beam starts its frame at line 0
        {
            from_ = now();
            dots_ = 0;
            screen_ = 0;
            x_ = y_ = 0;
            back_.assign(size_t{WIDTH} * HEIGHT, raster::BLACK);
            plan();
        }
        pal_reg_ = sprtab_reg_ = sprimg_reg_ = splashsrc_reg_ = 0;
        layers_ = {};
        low_ = {};
        pal_ = sprtab_ = sprimg_ = Latched{};
        map_ = {};
        tile_ = {};
        live_hscroll_ = {};
        live_vscroll_ = {};
        live_cells_ = {};
        cursor_ = live_cursor_ = Cursor{};
        cursor_moved_ = false;
        cursor_frames_ = 0;
        pointer_ = live_pointer_ = Pointer{};
        latch_pointer(); // the default arrow, hidden
        surfbad_ = false;
        coll_ = frame_coll_ = 0;
        stop_splash();
        vsync_wait_ = vsync_go_ = false;
        release_held(); // nothing latched reads card memory now
    }

    void DpVideo::class_stop()
    {
        stop_splash();
        vsync_wait_ = vsync_go_ = false;
    }

    bool DpVideo::apple_mode() const { return bridge_ && bridge_->apple(); }

    void DpVideo::class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more)
    {
        (void)h;
        (void)more;
        if (op == APPLE_CHARS && status == 0)
            chars_ = chars_in_; // every byte came: the set the card draws from now
        if (op == APPLE_CHARS)
            chars_in_.clear();
    }

    void DpVideo::class_empty()
    {
        chars_.clear(); // FWRESTART, power-on: the character set goes with card memory
        chars_in_.clear();
        pal_ = sprtab_ = sprimg_ = Latched{};
        map_ = {};
        tile_ = {};
        stop_splash();
    }

    void DpVideo::stop_splash()
    {
        splash_ = 0;
        splash_live_ = false;
        splash_frame_ = 0;
        splash_src_ = Latched{};
    }

    bool DpVideo::class_holds(uint32_t addr, uint32_t size) const
    {
        auto hit = [&](const Latched &l) { return l.exists && addr < l.addr + l.size && l.addr < addr + size; };
        return hit(pal_) || hit(sprtab_) || hit(sprimg_) || hit(map_[0]) || hit(map_[1]) || hit(tile_[0]) ||
               hit(tile_[1]) || (splash_live_ && hit(splash_src_));
    }

    // ---- latching and the display ------------------------------------------------------------------------

    DpVideo::Latched DpVideo::latch(uint16_t name) const
    {
        Latched l;
        l.name = name;
        const Handle *h = name ? handle(name) : nullptr;
        if (!h)
            return l;
        l.exists = true;
        l.addr = h->addr;
        l.size = h->size;
        l.width = h->width;
        l.height = h->height;
        l.format = h->format;
        l.pitch = h->pitch;
        return l;
    }

    namespace
    {
        /// The worse of two: a handle not fit (BAD) over one named none (NONE) over fit (OK).
        uint8_t worst(uint8_t a, uint8_t b) { return std::max(a, b); }
    } // namespace

    uint8_t DpVideo::layer_view(unsigned n, raster::LayerView &v) const
    {
        const Layer &l = layers_[n];
        const Latched &m = map_[n], &t = tile_[n];
        v.config = l.config;
        v.hscroll = live_hscroll_[n];
        v.vscroll = live_vscroll_[n];
        v.palofs = l.palofs;
        v.cell_w = live_cells_[n][0];
        v.cell_h = live_cells_[n][1];
        v.cols = static_cast<uint16_t>(live_cells_[n][2] | live_cells_[n][4] << 8);
        v.rows = static_cast<uint16_t>(live_cells_[n][3] | live_cells_[n][5] << 8);
        const Mode &md = mode();
        v.screen_w = md.width;
        v.screen_h = md.height;
        v.cursor = cursor_for(n);
        auto bytes = [](const Latched &h, uint32_t need) {
            if (!h.name)
                return SHOW_NONE;
            return h.exists && h.size >= need ? SHOW_OK : SHOW_BAD;
        };
        auto surface = [](const Latched &h, uint8_t format, unsigned w, unsigned hgt) {
            if (!h.name)
                return SHOW_NONE;
            return h.exists && h.format == format && h.width >= w && h.height >= hgt ? SHOW_OK : SHOW_BAD;
        };
        uint8_t s = SHOW_BAD;
        switch (l.config & 0x07)
        {
        case TEXT80:
        case TEXT40:
        {
            // The cells and font its shape reads (by default 4,800 or 2,400 and 4,096); a shape out of range
            // shows nothing, as a bad handle does.
            const raster::TextShape shape = raster::text_shape(v, (l.config & 0x07) == TEXT40);
            s = shape.ok ? worst(bytes(m, shape.map_bytes()), bytes(t, shape.font_bytes())) : SHOW_BAD;
            v.map = m.addr;
            v.tile = t.addr;
            break;
        }
        case TILE_T:
        {
            const uint32_t mw = l.config & raster::MAP_W64 ? 64 : 32, mh = l.config & raster::MAP_H64 ? 64 : 32;
            s = worst(bytes(m, mw * mh * 2), bytes(t, 1));
            v.map = m.addr;
            v.tile = t.addr;
            break;
        }
        default:
        {
            const uint8_t type = l.config & 0x07;
            if (type == BITMAP256)
            {
                v.wide = wide_fw_ && (l.config & raster::WIDE); // firmware 1.1's WIDE: 320 across
                s = surface(m, FMT_I8, v.wide ? 320 : 256, 240);
            }
            else if (type == BITMAP512)
                s = surface(m, FMT_I4, 512, HEIGHT);
            else if (type == MONO) // these three cover the screen: a surface at least its size
                s = surface(m, FMT_I1, md.width, md.height);
            else if (type == BITMAP640)
                s = surface(m, FMT_I8, md.width, md.height);
            else
            {
                s = surface(m, FMT_RGB444, md.width, md.height);
                // The mode's DIRECT: a direct 640 layer past the most shown at once shows nothing. Layer 0 is
                // counted first, if it is shown.
                raster::LayerView v0;
                const unsigned before = n == 1 && (ctrl_ & LAYER0_ON) && (layers_[0].config & 0x07) == DIRECT640 &&
                                                layer_view(0, v0) == SHOW_OK
                                            ? 1
                                            : 0;
                if (s == SHOW_OK && before >= md.direct)
                    s = SHOW_BAD;
            }
            v.map = m.addr;
            v.stride = m.pitch;
            v.wrap_w = std::max<unsigned>(1, m.width); // the whole surface: 16-bit scrolls reach it all
            v.wrap_h = std::max<unsigned>(1, m.height);
            break;
        }
        }
        return s;
    }

    void DpVideo::latch_all()
    {
        pal_ = latch(pal_reg_);
        sprtab_ = latch(sprtab_reg_);
        sprimg_ = latch(sprimg_reg_);
        for (unsigned n = 0; n < 2; ++n)
        {
            map_[n] = latch(layers_[n].map);
            tile_[n] = latch(layers_[n].tile);
            live_hscroll_[n] = layers_[n].hscroll;
            live_vscroll_[n] = layers_[n].vscroll;
            live_cells_[n] = layers_[n].cells; // with MAP and TILE: a font, its cell and its cells in one frame
        }
        // The cursor's registers with the layer's, so a scroll and the cursor's new row show in one frame. Its
        // blink counts this frame, or starts again, shown, if it was written since the last.
        live_cursor_ = cursor_;
        cursor_frames_ = cursor_moved_ ? 0 : cursor_frames_ + 1;
        cursor_moved_ = false;
        const bool pointer_bad = latch_pointer();
        // SURFBAD: a handle in use that is named and shows nothing. A register naming none (0) isn't one.
        bool bad = false;
        if (ctrl_ & DISPLAY)
        {
            if (pal_.name && !palette_ok())
                bad = true;
            for (unsigned n = 0; n < 2; ++n)
            {
                raster::LayerView v;
                if ((ctrl_ & (n ? LAYER1_ON : LAYER0_ON)) && layer_view(n, v) == SHOW_BAD)
                    bad = true;
            }
            if ((ctrl_ & SPRITES_ON) && sprtab_.name && sprimg_.name && !sprites_ok())
                bad = true;
            if ((live_pointer_.ctl & PTR_SHOW) && pointer_bad) // in use: shown, as the default arrow
                bad = true;
        }
        surfbad_ = bad;
    }

    raster::TextCursor DpVideo::cursor_for(unsigned n) const
    {
        const Cursor &k = live_cursor_;
        raster::TextCursor t;
        // Shown: SHOW set, on this layer, and steady or in the first half of its blink's period.
        t.on = (k.ctl & CUR_SHOW) && ((k.ctl & CUR_L1) ? 1u : 0u) == n &&
               (k.blink == 0 || (cursor_frames_ / k.blink) % 2 == 0);
        t.x = k.x;
        t.y = k.y;
        t.top = k.top;
        t.bottom = k.bottom;
        t.own = k.ctl & CUR_OWNCOL;
        t.colour = k.colour;
        return t;
    }

    namespace
    {
        /// The card's default arrow (hw/design.md, "The mouse pointer"): 8 x 16, its hotspot (0, 0). K black,
        /// W white, . clear.
        constexpr const char *ARROW[DpVideo::ARROW_H] = {
            "K.......", "KK......", "KWK.....", "KWWK....", "KWWWK...", "KWWWWK..", "KWWWWWK.", "KWWWWWWK",
            "KWWWWKKK", "KWKWWK..", "KK.KWWK.", "K..KWWK.", "....KWWK", "....KWWK", ".....KK.", "........",
        };
    } // namespace

    bool DpVideo::latch_pointer()
    {
        live_pointer_ = pointer_;
        const Pointer &p = live_pointer_;
        // A loaded shape: an I4, I8 or RGB444 surface of 1-64 each way, read whole now, as the card reads it
        // into its own buffer in the vertical blank.
        const Latched h = latch(p.img);
        const bool fits = h.exists && (h.format == FMT_I4 || h.format == FMT_I8 || h.format == FMT_RGB444) &&
                          h.width >= 1 && h.width <= PTR_MAX && h.height >= 1 && h.height <= PTR_MAX &&
                          h.size >= h.pitch * h.height;
        if (p.img && fits)
        {
            const raster::Memory mem{memory(), memory_size()};
            shape_w_ = h.width;
            shape_h_ = h.height;
            shape_hot_x_ = p.hot_x;
            shape_hot_y_ = p.hot_y;
            for (unsigned y = 0; y < shape_h_; ++y)
            {
                const uint32_t row = h.addr + y * h.pitch;
                for (unsigned x = 0; x < shape_w_; ++x)
                {
                    uint16_t v = 0; // clear
                    if (h.format == FMT_I8)
                        v = mem(row + x);
                    else if (h.format == FMT_I4)
                    {
                        const uint8_t b = mem(row + x / 2), px = x & 1 ? b & 0x0F : b >> 4;
                        v = px ? static_cast<uint16_t>(unsigned{p.pal} << 4 | px) : uint16_t{0}; // clear before PTRPAL is added
                    }
                    else
                    {
                        const unsigned w = mem(row + 2 * x) | unsigned{mem(row + 2 * x + 1)} << 8;
                        v = w & 0x8000 ? 0 : static_cast<uint16_t>(raster::DIRECT | (w & 0x0FFF));
                    }
                    shape_[y * shape_w_ + x] = v;
                }
            }
            return false;
        }
        // PTRIMG 0, or a shape it can't show: the default arrow, at its own hotspot.
        shape_w_ = ARROW_W;
        shape_h_ = ARROW_H;
        shape_hot_x_ = shape_hot_y_ = 0;
        for (unsigned y = 0; y < ARROW_H; ++y)
            for (unsigned x = 0; x < ARROW_W; ++x)
            {
                const char c = ARROW[y][x];
                shape_[y * ARROW_W + x] = c == 'K'   ? uint16_t{raster::DIRECT | 0x000}
                                          : c == 'W' ? uint16_t{raster::DIRECT | 0xFFF}
                                                     : uint16_t{0};
            }
        return p.img != 0;
    }

    void DpVideo::draw_pointer(unsigned y, uint32_t *out, unsigned width) const
    {
        if (!(live_pointer_.ctl & PTR_SHOW))
            return;
        // The shape's top left at the place less the hotspot, one pixel to one; clipped at every edge, never
        // moved. Drawn last, over everything: the border, the layers, every sprite, the cursor.
        const int row = static_cast<int>(y) - (static_cast<int>(live_pointer_.y) - static_cast<int>(shape_hot_y_));
        if (row < 0 || row >= static_cast<int>(shape_h_))
            return;
        const int left = static_cast<int>(live_pointer_.x) - static_cast<int>(shape_hot_x_);
        const uint16_t *px = &shape_[static_cast<size_t>(row) * shape_w_];
        for (int i = std::max(0, -left), end = std::min(static_cast<int>(shape_w_), static_cast<int>(width) - left);
             i < end; ++i)
        {
            const uint16_t v = px[i];
            if (!v)
                continue; // clear
            uint32_t c;
            if (v & raster::DIRECT)
                c = raster::DIRECT_RGBA[v & 0x0FFF];
            else if (palette_ok()) // the palette as it shows now
            {
                const uint32_t at = pal_.addr + 2u * v;
                c = raster::rgba(static_cast<uint16_t>((memory()[at + 1] & 0x0F) << 8 | memory()[at]));
            }
            else
                c = raster::BLACK; // no palette: as the layers show it
            out[left + i] = c;
        }
    }

    void DpVideo::splash_vblank()
    {
        if (!(splash_ & SPLASH_ON))
        {
            splash_live_ = false; // stopped: the layers from this frame
            splash_src_ = Latched{};
            return;
        }
        if (!splash_live_)
        {
            splash_src_ = latch(splashsrc_reg_); // latched with SPLASH
            const raster::Splash image(splash_src_.exists ? memory() + splash_src_.addr : nullptr, splash_src_.size);
            if (!image.valid())
            {
                stop_splash();
                surfbad_ = true;
                return;
            }
            splash_live_ = true; // started: frame 0 is the frame about to be drawn
            splash_frame_ = 0;
        }
        else
        {
            const raster::Splash image(memory() + splash_src_.addr, splash_src_.size);
            if (++splash_frame_ >= image.frames())
                stop_splash(); // over: the layers again, and SPLASH reads 0
        }
    }

    void DpVideo::draw_line(unsigned y)
    {
        const Mode &md = mode();
        const unsigned width = md.width;
        uint32_t *out = &back_[static_cast<size_t>(y) * width];
        const bool vga = width == WIDTH && md.height == HEIGHT; // entry 0's 640 x 480
        if (apple_mode()) // the IIe's display; the native one isn't drawn
        {
            if (vga) // always, but for a mode a program set before the /RESET that entered it had its effect
                raster::draw_apple(raster::Memory{chars_.data(), chars_.size()}, 0, apple_ram_,
                                   bridge_->apple_switches(), frames_, y, out);
            else
                std::fill_n(out, width, raster::BLACK);
            return;
        }
        if (splash_live_)
        {
            // The whole screen, whatever CTRL says; at 640 x 480 in any mode, centred, black round it.
            const raster::Splash image(memory() + splash_src_.addr, splash_src_.size);
            if (vga)
                image.draw_line(splash_frame_, y, out);
            else
            {
                std::fill_n(out, width, raster::BLACK);
                const int left = (static_cast<int>(width) - static_cast<int>(WIDTH)) / 2,
                          top = (static_cast<int>(md.height) - static_cast<int>(HEIGHT)) / 2;
                const int sy = static_cast<int>(y) - top;
                if (sy >= 0 && sy < static_cast<int>(HEIGHT))
                {
                    std::array<uint32_t, WIDTH> line;
                    image.draw_line(splash_frame_, static_cast<unsigned>(sy), line.data());
                    for (int x = std::max(0, left); x < std::min(static_cast<int>(width), left + static_cast<int>(WIDTH));
                         ++x)
                        out[x] = line[static_cast<size_t>(x - left)];
                }
            }
            if (ctrl_ & DISPLAY) // the pointer over a splash too, but not with the display off
                draw_pointer(y, out, width);
            return;
        }
        if (!(ctrl_ & DISPLAY))
        {
            std::fill_n(out, width, raster::BLACK);
            return;
        }
        const raster::Memory mem{memory(), memory_size()};
        std::array<uint32_t, 256> pal;
        if (palette_ok())
            raster::read_palette(mem, pal_.addr, pal); // as it is now: a write shows from the next line
        else
            pal.fill(raster::BLACK); // no palette: as if every entry were transparent
        raster::LayerView v0, v1;
        raster::Scene scene;
        scene.palette = &pal;
        scene.ctrl = ctrl_;
        scene.border = border_;
        scene.full = sprctl_ & SPR_FULL;
        scene.layer0 = layer_view(0, v0) == SHOW_OK ? &v0 : nullptr;
        scene.layer1 = layer_view(1, v1) == SHOW_OK ? &v1 : nullptr;
        scene.sprites = sprites_ok();
        scene.sprtab = sprtab_.addr;
        scene.sprimg = sprimg_.addr;
        // The mode's sprites a line: SPRDIRECT while a direct 640 layer is shown, else SPRITES.
        auto direct = [&](const raster::LayerView *v, uint8_t on) {
            return v && (ctrl_ & on) && (v->config & 0x07) == DIRECT640;
        };
        scene.space.width = width;
        scene.space.per_line = direct(scene.layer0, LAYER0_ON) || direct(scene.layer1, LAYER1_ON) ? md.sprdirect : md.sprites;
        scene.space.wrap = 1u << md.sprwrap;
        raster::compose_line(mem, scene, y, frames_, frame_coll_, out);
        draw_pointer(y, out, width); // in front of everything, and not a sprite: no count, no collisions
    }

    // ---- time --------------------------------------------------------------------------------------------

    void DpVideo::plan()
    {
        const Mode &md = mode();
        const unsigned to = (x_ < md.width ? md.width : md.htotal) - x_; // the dot clocks to the next event
        event_ = from_ + md.dot.time_of(dots_ + to);
    }

    void DpVideo::class_advance(Tick t)
    {
        if (t < event_)
            return; // the beam is between its events: nothing it does shows until the next
        while (advance(mode().dot.cycles_at(t - from_)))
        {
        } // a new screen mode: on in its dot clock, from where the old one stopped
        plan();
    }

    bool DpVideo::advance(uint64_t to_dots)
    {
        while (dots_ < to_dots)
        {
            const Mode &md = mode();
            const unsigned to = (x_ < md.width ? md.width : md.htotal) - x_;
            const uint64_t clocks = to_dots - dots_;
            if (clocks < to)
            {
                x_ += static_cast<unsigned>(clocks);
                dots_ = to_dots;
                return false;
            }
            dots_ += to;
            if (x_ < md.width)
            {
                x_ = md.width;
                if (y_ < md.height)
                    draw_line(y_);
            }
            else
            {
                x_ = 0;
                y_ = y_ + 1 == md.vtotal ? 0 : y_ + 1;
                if (start_line(y_))
                    return true;
            }
        }
        return false;
    }

    void DpVideo::enter_mode(unsigned n)
    {
        from_ += mode().dot.time_of(dots_); // the old clock's last event: the new one counts from there
        dots_ = 0;
        screen_ = n;
        const Mode &md = mode();
        x_ = 0;
        y_ = md.height; // the blank, the syncs and the next frame are the new mode's
        if (y_ == match_line_)
            isr_ |= IRQ_LINE;
    }

    bool DpVideo::start_line(unsigned y)
    {
        if (y == match_line_)
            isr_ |= IRQ_LINE;
        if (y != mode().height)
            return false;
        // The vertical blank: the frame drawn is done, in its mode; SCREEN, the handles and scrolls latched (in
        // the new mode, if SCREEN changed it), the splash on or off, held memory let go.
        front_.swap(back_);
        front_w_ = mode().width;
        front_h_ = mode().height;
        const bool changed = screen_reg_ != screen_;
        if (changed)
            enter_mode(screen_reg_);
        const size_t size = size_t{mode().width} * mode().height;
        if (back_.size() != size) // the frame to draw is the mode's size (the buffer swapped in may be another's)
            back_.assign(size, raster::BLACK);
        latch_all();
        splash_vblank();
        release_held();
        ++frames_;
        isr_ |= IRQ_VBLANK;
        if (frame_coll_) // the frame just drawn had a collision
        {
            coll_ = frame_coll_;
            frame_coll_ = 0;
            isr_ |= IRQ_COLLIDE;
        }
        if (vsync_wait_) // a VSYNC at the ring's head: it goes now, and the commands behind it
        {
            vsync_go_ = true;
            vsync_wait_ = false;
            pump();
        }
        return changed;
    }

    // ---- the class's commands ----------------------------------------------------------------------------

    int DpVideo::class_args(uint8_t op) const
    {
        switch (op)
        {
        case SURF_ALLOC:
            return 8;
        case SURF_INFO:
            return 2;
        case RECT_WRITE:
        case RECT_READ:
            return 10;
        case FILL:
        case DRAWLINE:
            return 12;
        case COPY:
            return 16;
        case BLIT:
            return 24;
        case DRAWTEXT:
            return static_cast<int>(dp::ARGS_MAX); // 15 and up to 237 codes
        case SCOLS:
            return scols_fw_ ? 26 : -1;
        case VSYNC:
            return 0;
        case APPLE_CHARS:
            return 4;
        default:
            return -1;
        }
    }

    unsigned DpVideo::class_results(uint8_t op) const
    {
        return op == SURF_ALLOC ? 6 : op == SURF_INFO ? 15 : op == SCOLS && scols_fw_ ? 4 : 0;
    }

    void DpVideo::class_names(const Command &c, std::vector<uint16_t> &out) const
    {
        switch (c.op)
        {
        case SURF_INFO: // asks, and hands nothing back
        case VSYNC:
        case APPLE_CHARS: // the card's own memory: no handle
            break;
        case COPY:
        case BLIT:
        case DRAWTEXT: // the destination or font at +6
            out.push_back(c.u16(0));
            out.push_back(c.u16(6));
            break;
        case SCOLS: // the destination, the texture, the list, and the colormap with CMAP
            out.push_back(c.u16(0));
            if (!scols_fw_)
                break;
            out.push_back(c.u16(2));
            out.push_back(c.u16(4));
            if (c.args[22] & SC_CMAP)
                out.push_back(c.u16(24));
            break;
        default:
            out.push_back(c.u16(0));
            break;
        }
    }

    DpCard::Outcome DpVideo::class_command(const Command &c, Reply &r)
    {
        switch (c.op)
        {
        case SURF_ALLOC:
            return surf_alloc(c, r);
        case SURF_INFO:
            return surf_info(c, r);
        case RECT_WRITE:
        case RECT_READ:
            return rect(c, r);
        case FILL:
            return fill(c, r);
        case COPY:
        case BLIT:
            return copy(c, r);
        case DRAWLINE:
            return drawline(c, r);
        case DRAWTEXT:
            return drawtext(c, r);
        case SCOLS:
            if (!scols_fw_)
            {
                r.status = dp::E_UNKNOWN; // firmware 1.0 and 1.1
                return Outcome::Done;
            }
            return scols(c, r);
        case VSYNC:
            return vsync(r);
        case APPLE_CHARS:
        {
            const uint32_t len = c.u32(0);
            if (len < APPLE_CHARS_MIN || len > APPLE_CHARS_MAX)
            {
                r.status = dp::E_PARAM;
                return Outcome::Done;
            }
            chars_in_.assign(len, 0xFF);
            open_transfer_into(c, chars_in_);
            return Outcome::Done;
        }
        default:
            r.status = dp::E_UNKNOWN;
            return Outcome::Done;
        }
    }

    uint8_t DpVideo::surface(uint16_t h, Handle *&out)
    {
        Handle *p = find_handle(h);
        if (!p)
            return dp::E_HANDLE;
        if (!p->format)
            return E_FORMAT; // a plain handle: no rows
        out = p;
        return 0;
    }

    uint32_t DpVideo::get(const Handle &h, uint32_t x, uint32_t y) const
    {
        const uint8_t *m = memory();
        const uint32_t row = h.addr + y * h.pitch;
        switch (h.format)
        {
        case FMT_I1:
            return (m[row + x / 8] >> (7 - x % 8)) & 1u;
        case FMT_I4:
        {
            const uint8_t b = m[row + x / 2];
            return x & 1 ? b & 0x0Fu : uint32_t{b} >> 4;
        }
        case FMT_I8:
            return m[row + x];
        default:
            return (m[row + 2 * x] | uint32_t{m[row + 2 * x + 1]} << 8) & 0x8FFFu; // bits 14-12 ignored
        }
    }

    void DpVideo::put(const Handle &h, uint32_t x, uint32_t y, uint32_t v)
    {
        uint8_t *m = memory();
        const uint32_t row = h.addr + y * h.pitch;
        v &= format_mask(h.format);
        switch (h.format)
        {
        case FMT_I1:
        {
            uint8_t &b = m[row + x / 8];
            const uint8_t bit = static_cast<uint8_t>(0x80u >> (x % 8));
            b = static_cast<uint8_t>(v ? b | bit : b & ~bit);
            break;
        }
        case FMT_I4:
        {
            uint8_t &b = m[row + x / 2];
            b = static_cast<uint8_t>(x & 1 ? (b & 0xF0u) | v : (b & 0x0Fu) | v << 4);
            break;
        }
        case FMT_I8:
            m[row + x] = static_cast<uint8_t>(v);
            break;
        default:
            m[row + 2 * x] = static_cast<uint8_t>(v);
            m[row + 2 * x + 1] = static_cast<uint8_t>(v >> 8);
            break;
        }
    }

    void DpVideo::put_clipped(const Handle &h, int32_t x, int32_t y, uint32_t v)
    {
        if (x >= 0 && y >= 0 && x < int32_t{h.width} && y < int32_t{h.height})
            put(h, static_cast<uint32_t>(x), static_cast<uint32_t>(y), v);
    }

    DpCard::Outcome DpVideo::surf_alloc(const Command &c, Reply &r)
    {
        const unsigned w = c.u16(2), h = c.u16(4);
        const uint8_t format = c.args[6];
        if (w < 1 || h < 1 || !bits_of(format)) // 1-65,535 each way
        {
            r.status = dp::E_PARAM;
            return Outcome::Done;
        }
        const uint32_t pitch = pitch_of(w, format);
        const uint64_t size = uint64_t{pitch} * h;
        if (size > memory_size())
        {
            r.status = dp::E_MEMORY;
            return Outcome::Done;
        }
        Handle *n = nullptr;
        r.status = allocate(c.u16(0), static_cast<uint32_t>(size), c.args[7], n);
        if (r.status)
            return Outcome::Done;
        n->width = static_cast<uint16_t>(w);
        n->height = static_cast<uint16_t>(h);
        n->format = format;
        n->pitch = pitch;
        r.u16(pitch);
        r.u32(static_cast<uint32_t>(size));
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::surf_info(const Command &c, Reply &r)
    {
        const Handle *h = handle(c.u16(0));
        if (!h)
        {
            r.status = dp::E_HANDLE;
            return Outcome::Done;
        }
        if (h->format)
        {
            r.u16(h->width);
            r.u16(h->height);
            r.u8(h->format);
        }
        else // a plain handle: its size as the width (up to $FFFF), and 1
        {
            r.u16(std::min<uint32_t>(h->size, 0xFFFF));
            r.u16(1);
            r.u8(0);
        }
        r.u8(static_cast<uint8_t>((h->mappable ? 0x01 : 0) | (h->held ? 0x02 : 0)));
        r.u16(h->format ? h->pitch : 0);
        r.u32(h->format ? h->pitch * h->height : h->size);
        const uint32_t a = h->held ? identity().aperture_at + aperture_offset(h->addr) : 0;
        r.u8(static_cast<uint8_t>(a));
        r.u8(static_cast<uint8_t>(a >> 8));
        r.u8(static_cast<uint8_t>(a >> 16));
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::rect(const Command &c, Reply &r)
    {
        Handle *s = nullptr;
        if ((r.status = surface(c.u16(0), s)))
            return Outcome::Done;
        const uint32_t x = c.u16(2), y = c.u16(4), w = c.u16(6), h = c.u16(8);
        const uint32_t bits = bits_of(s->format);
        if (!w || !h || (bits == 1 && (x % 8 || w % 8)) || (bits == 4 && (x % 2 || w % 2)))
        {
            r.status = dp::E_PARAM; // nothing to move, or not whole bytes
            return Outcome::Done;
        }
        if (x + w > s->width || y + h > s->height)
        {
            r.status = dp::E_RANGE;
            return Outcome::Done;
        }
        std::vector<Span> spans;
        spans.reserve(h);
        for (uint32_t row = 0; row < h; ++row) // a span a row: the rectangle's rows, top first
            spans.push_back(Span{s->addr + (y + row) * s->pitch + x * bits / 8, w * bits / 8});
        open_transfer(c, c.op == RECT_WRITE ? dp::X_IN : dp::X_OUT, std::move(spans), c.u16(0));
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::fill(const Command &c, Reply &r)
    {
        Handle *s = nullptr;
        if ((r.status = surface(c.u16(0), s)))
            return Outcome::Done;
        const uint32_t x = c.u16(2), y = c.u16(4);
        const uint32_t x1 = std::min<uint32_t>(x + c.u16(6), s->width), y1 = std::min<uint32_t>(y + c.u16(8), s->height);
        const uint32_t v = c.u16(10);
        for (uint32_t yy = y; yy < y1; ++yy)
        {
            if (s->format == FMT_I8 && x < x1)
                std::fill_n(memory() + s->addr + yy * s->pitch + x, x1 - x, static_cast<uint8_t>(v));
            else
                for (uint32_t xx = x; xx < x1; ++xx)
                    put(*s, xx, yy, v);
        }
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::copy(const Command &c, Reply &r)
    {
        Handle *s = nullptr, *d = nullptr;
        if ((r.status = surface(c.u16(0), s)) || (r.status = surface(c.u16(6), d)))
            return Outcome::Done;
        const uint8_t flags = c.op == BLIT ? c.args[16] : 0;
        const unsigned op = flags & 0x03;
        const bool key = flags & BL_KEY, expand = flags & BL_EXPAND;
        if (expand ? s->format != FMT_I1 : s->format != d->format)
        {
            r.status = E_FORMAT;
            return Outcome::Done;
        }
        const uint32_t sx = c.u16(2), sy = c.u16(4), dx = c.u16(8), dy = c.u16(10);
        const uint32_t key_v = c.u16(18) & format_mask(s->format), fg = c.u16(20), bg = c.u16(22);
        // Clipped to both surfaces: what falls outside either isn't copied.
        auto room = [](uint32_t at, uint32_t size) { return at < size ? size - at : 0u; };
        const uint32_t w = std::min({uint32_t{c.u16(12)}, room(sx, s->width), room(dx, d->width)});
        const uint32_t h = std::min({uint32_t{c.u16(14)}, room(sy, s->height), room(dy, d->height)});
        // Within one surface, in the order that reads each pixel before it is written: as if through a buffer.
        const bool same = s == d;
        const bool up = same && dy > sy, left = same && dy == sy && dx > sx;
        for (uint32_t j = 0; j < h; ++j)
        {
            const uint32_t row = up ? h - 1 - j : j;
            for (uint32_t i = 0; i < w; ++i)
            {
                const uint32_t col = left ? w - 1 - i : i;
                uint32_t v = get(*s, sx + col, sy + row);
                if (expand)
                {
                    if (key && !v)
                        continue; // KEY with EXPAND: the 0s not drawn
                    v = v ? fg : bg;
                }
                else if (key && v == key_v)
                    continue;
                if (op)
                {
                    const uint32_t under = get(*d, dx + col, dy + row);
                    v = op == 1 ? v & under : op == 2 ? v | under : v ^ under;
                }
                put(*d, dx + col, dy + row, v);
            }
        }
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::drawline(const Command &c, Reply &r)
    {
        Handle *s = nullptr;
        if ((r.status = surface(c.u16(0), s)))
            return Outcome::Done;
        int32_t x0 = c.s16(2), y0 = c.s16(4);
        const int32_t x1 = c.s16(6), y1 = c.s16(8);
        const uint32_t v = c.u16(10);
        const int32_t ddx = std::abs(x1 - x0), ddy = -std::abs(y1 - y0);
        const int32_t stepx = x0 < x1 ? 1 : -1, stepy = y0 < y1 ? 1 : -1;
        int32_t err = ddx + ddy;
        for (;;) // Bresenham's, each pixel clipped
        {
            put_clipped(*s, x0, y0, v);
            if (x0 == x1 && y0 == y1)
                break;
            const int32_t e2 = 2 * err;
            if (e2 >= ddy)
            {
                err += ddy;
                x0 += stepx;
            }
            if (e2 <= ddx)
            {
                err += ddx;
                y0 += stepy;
            }
        }
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::drawtext(const Command &c, Reply &r)
    {
        Handle *s = nullptr;
        if ((r.status = surface(c.u16(0), s)))
            return Outcome::Done;
        const Handle *font = handle(c.u16(6));
        if (!font)
        {
            r.status = dp::E_HANDLE;
            return Outcome::Done;
        }
        // The glyphs' height (0: 16) and width (flags bits 7-3; 0: 8), laid out as a text layer's font for
        // that cell: a row of 1 byte up to 8 wide (2 for 9-16), a glyph a row's bytes x 16 (x 32 over 16 high).
        const unsigned rows = c.args[8] ? c.args[8] : 16, n = c.args[14];
        const unsigned width = (c.args[9] & TX_WIDTH) ? (c.args[9] & TX_WIDTH) >> 3 : 8;
        if (rows > 32 || width > 16)
        {
            r.status = dp::E_PARAM;
            return Outcome::Done;
        }
        if (15u + n > c.len)
        {
            r.status = dp::E_LENGTH; // fewer codes than the count
            return Outcome::Done;
        }
        const int32_t x = c.s16(2), y = c.s16(4);
        const bool transparent = c.args[9] & TX_TRANSP;
        const uint32_t fg = c.u16(10), bg = c.u16(12);
        const unsigned row_bytes = width > 8 ? 2 : 1;
        const uint32_t stride = row_bytes * (rows > 16 ? 32 : 16);
        const uint8_t *m = memory();
        auto font_byte = [&](uint32_t at) { return at < font->size ? m[font->addr + at] : uint8_t{0}; };
        for (unsigned k = 0; k < n; ++k)
        {
            const uint32_t glyph = uint32_t{c.args[15 + k]} * stride;
            const int32_t gx = x + static_cast<int32_t>(width * k);
            for (unsigned row = 0; row < rows; ++row)
            {
                const uint32_t at = glyph + row * row_bytes;
                for (unsigned col = 0; col < width; ++col)
                {
                    const bool on = (font_byte(at + col / 8) >> (7 - col % 8)) & 1;
                    if (on || !transparent)
                        put_clipped(*s, gx + static_cast<int32_t>(col), y + static_cast<int32_t>(row), on ? fg : bg);
                }
            }
        }
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::scols(const Command &c, Reply &r)
    {
        // Refused, nothing drawn: the destination not an I8 surface; a handle that isn't one; the list too short or
        // the colormap; N or a reserved flag (hw/design.md, "Scaled columns").
        Handle *d = nullptr;
        if ((r.status = surface(c.u16(0), d)))
            return Outcome::Done;
        if (d->format != FMT_I8)
        {
            r.status = E_FORMAT;
            return Outcome::Done;
        }
        const uint8_t flags = c.args[22], key = c.args[23];
        const Handle *tex = handle(c.u16(2)), *list = handle(c.u16(4));
        const Handle *cmap = (flags & SC_CMAP) ? handle(c.u16(24)) : nullptr;
        if (!tex || !list || ((flags & SC_CMAP) && !cmap))
        {
            r.status = dp::E_HANDLE;
            return Outcome::Done;
        }
        const uint64_t first = c.u32(6), n = c.u16(10);
        if (first + n * SC_SIZE > list->size || (cmap && cmap->size < 256))
        {
            r.status = dp::E_RANGE;
            return Outcome::Done;
        }
        const uint32_t texels = c.u16(20);
        if (texels < 1 || texels > 256 || (flags & ~(SC_KEY | SC_CMAP)))
        {
            r.status = dp::E_PARAM;
            return Outcome::Done;
        }
        // The view, inside the destination: what is drawn is inside both.
        const int64_t vx = c.u16(12), vy = c.u16(14), vw = c.u16(16), vh = c.u16(18);
        const int64_t cx0 = vx, cy0 = vy, cx1 = std::min<int64_t>(vx + vw, d->width),
                      cy1 = std::min<int64_t>(vy + vh, d->height);
        uint8_t *m = memory();
        unsigned drawn = 0, skipped = 0;
        for (uint64_t k = 0; k < n; ++k)
        {
            const uint8_t *e = m + list->addr + first + k * SC_SIZE;
            auto get16 = [e](unsigned at) { return static_cast<uint32_t>(e[at] | e[at + 1] << 8); };
            const int64_t x = static_cast<int16_t>(get16(SC_X)), y = static_cast<int16_t>(get16(SC_Y));
            const int64_t w = get16(SC_W), h = get16(SC_H);
            const uint64_t at = get16(SC_TEX) | uint64_t{get16(SC_TEX + 2)} << 16;
            const uint64_t t0 = get16(SC_T0), t1 = get16(SC_T1);
            if (at + t1 > tex->size || t0 > t1 || t1 > texels)
            {
                ++skipped; // a bad entry: the rest drawn
                continue;
            }
            ++drawn;
            if (!w || !h || t0 == t1)
                continue;
            // The rows drawn: the run's, floor(T0 H / N) to floor(T1 H / N) - 1, then those inside the view and
            // the surface; the columns X to X + W - 1, the same.
            const int64_t r0 = std::max<int64_t>(static_cast<int64_t>(t0) * h / texels, cy0 - vy - y);
            const int64_t r1 = std::min<int64_t>(static_cast<int64_t>(t1) * h / texels, cy1 - vy - y);
            const int64_t px0 = std::max<int64_t>(vx + x, cx0), px1 = std::min<int64_t>(vx + x + w, cx1);
            if (px0 >= px1)
                continue;
            for (int64_t row = r0; row < r1; ++row)
            {
                const uint8_t texel = m[tex->addr + at + static_cast<uint64_t>((texels * row + texels - 1) / h)];
                if ((flags & SC_KEY) && texel == key)
                    continue;
                const uint8_t pixel = cmap ? m[cmap->addr + texel] : texel;
                uint8_t *line = m + d->addr + static_cast<uint64_t>(vy + y + row) * d->pitch;
                std::fill(line + px0, line + px1, pixel);
            }
        }
        r.u16(drawn);
        r.u16(skipped);
        return Outcome::Done;
    }

    DpCard::Outcome DpVideo::vsync(Reply &r)
    {
        (void)r;
        if (vsync_go_) // the vertical blank came: replied, and the commands behind it run
        {
            vsync_go_ = false;
            return Outcome::Done;
        }
        vsync_wait_ = true;
        return Outcome::Wait;
    }
} // namespace ooe::emu
