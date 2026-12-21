/**
 * @file video_raster.cpp
 * @brief The video cards' drawing: the layers, the sprites, the compositor and the splash (video_raster.h).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Moved from video_card.cpp, the OO-1's revision 2 card, with each layer's fixed geometry made the LayerView's:
 * the arithmetic is the same, so the OO-1's card draws as it did.
 */

#include "video_raster.h"

#include "apple_io.h"

#include <algorithm>
#include <vector>

namespace ooe::emu::raster
{
    uint32_t rgba(uint16_t rgb12)
    {
        const uint32_t r = (rgb12 >> 8) & 0xF, g = (rgb12 >> 4) & 0xF, b = rgb12 & 0xF;
        return 0xFF000000 | (b * 17) << 16 | (g * 17) << 8 | (r * 17);
    }

    const std::array<uint32_t, 4096> DIRECT_RGBA = [] {
        std::array<uint32_t, 4096> t{};
        for (unsigned i = 0; i < t.size(); ++i)
            t[i] = rgba(static_cast<uint16_t>(i));
        return t;
    }();

    namespace
    {
        /// One layer pixel: a nonzero value (before PALOFS) covers what is below.
        void put(int16_t &px, unsigned value, uint8_t palofs)
        {
            if (value)
                px = static_cast<int16_t>(static_cast<uint8_t>((unsigned{palofs} << 4) + value));
            else if (px == UNCOVERED)
                px = 0; // the layer covers it, transparently: palette entry 0 shows
        }
    } // namespace

    void draw_layer(const Memory &vram, const LayerView &l, unsigned y, int16_t *line, uint64_t frames)
    {
        switch (l.config & 0x07)
        {
        case TEXT80:
            draw_text(vram, l, y, line, false, frames);
            break;
        case TEXT40:
            draw_text(vram, l, y, line, true, frames);
            break;
        case MONO:
            draw_mono(vram, l, y, line);
            break;
        case BITMAP256:
            draw_bitmap(vram, l, y, line, true);
            break;
        case BITMAP512:
            draw_bitmap(vram, l, y, line, false);
            break;
        case TILE:
            draw_tiles(vram, l, y, line);
            break;
        case BITMAP640:
            draw_bitmap640(vram, l, y, line);
            break;
        case DIRECT640:
            draw_direct640(vram, l, y, line);
            break;
        default:
            break;
        }
    }

    TextShape text_shape(const LayerView &l, bool wide)
    {
        TextShape t;
        t.cell_w = l.cell_w ? l.cell_w : 8;
        t.cell_h = l.cell_h ? l.cell_h : 16;
        t.ok = t.cell_w >= 4 && t.cell_w <= 16 && t.cell_h >= 4 && t.cell_h <= 32;
        if (!t.ok)
            return t;
        // 0: as many as fit the screen, by the cell's shown width (doubled for text 40) and its height.
        t.cols = l.cols ? l.cols : l.screen_w / (t.cell_w * (wide ? 2 : 1));
        t.rows = l.rows ? l.rows : l.screen_h / t.cell_h;
        t.row_bytes = t.cell_w > 8 ? 2 : 1;
        t.stride = t.row_bytes * (t.cell_h > 16 ? 32 : 16);
        t.extent_w = t.cols * t.cell_w;
        t.extent_h = t.rows * t.cell_h;
        t.ok = t.extent_w <= 0xFFFF && t.extent_h <= 0xFFFF; // the scroll registers' reach, 16 bits
        return t;
    }

    void draw_text(const Memory &vram, const LayerView &l, unsigned y, int16_t *line, bool wide, uint64_t frames)
    {
        const TextShape t = text_shape(l, wide);
        if (!t.ok)
            return; // out of range: the layer shows nothing (its card says SURFBAD)
        // The layer covers its extent from the top left, up to the screen's edges; past it the border shows.
        const unsigned cover_w = std::min(l.screen_w, t.extent_w * (wide ? 2 : 1));
        if (y >= t.extent_h)
            return;
        const unsigned sy = (y + l.vscroll) % t.extent_h;
        const uint32_t map = l.map + (sy / t.cell_h) * t.cols * 2;
        const uint32_t font = l.tile + (sy % t.cell_h) * t.row_bytes;
        const bool blink_mode = l.config & BLINK;
        const bool blink_off = (frames / BLINK_FRAMES) & 1;
        // The cursor (oo-2 issue 23) is on this line if its cell is in this row and the line within the cell is
        // one of its lines; a line past the cell never is, since the line is less than CELLH.
        const TextCursor &cur = l.cursor;
        const unsigned cell_line = sy % t.cell_h;
        const bool cursor_line = cur.on && cur.y == sy / t.cell_h && cell_line >= cur.top && cell_line <= cur.bottom;
        // Walk the row's cells from where HSCROLL puts the left edge, wrapping at the extent.
        const unsigned sx = l.hscroll % t.extent_w;
        unsigned col = sx / t.cell_w, px = sx % t.cell_w;
        for (unsigned x = 0; x < cover_w; ++x)
        {
            const uint32_t cell = map + col * 2;
            const uint8_t ch = vram(cell), attr = vram(cell + 1);
            unsigned fg = attr & 0x0F, bg = attr >> 4;
            bool on = (vram(font + uint32_t{ch} * t.stride + px / 8) >> (7 - px % 8)) & 1;
            if (blink_mode)
            {
                if ((bg & 0x08) && blink_off)
                    on = false;
                bg &= 0x07;
            }
            if (cursor_line && col == cur.x) // the cursor: its own colour whole, or the cell's other colour
            {
                if (cur.own)
                    put(line[x], cur.colour, 0);
                else
                    put(line[x], on ? bg : fg, l.palofs);
            }
            else
                put(line[x], on ? fg : bg, l.palofs);
            if (wide && !(x & 1))
                continue; // text 40: each of the layer's pixels twice across
            if (++px == t.cell_w)
            {
                px = 0;
                if (++col == t.cols)
                    col = 0;
            }
        }
    }

    void draw_mono(const Memory &vram, const LayerView &l, unsigned y, int16_t *line)
    {
        const unsigned sy = (y + l.vscroll) % l.wrap_h;
        const uint32_t row = l.map + sy * l.stride;
        for (unsigned x = 0; x < l.screen_w; ++x)
        {
            const unsigned sx = (x + l.hscroll) % l.wrap_w;
            put(line[x], (vram(row + sx / 8) >> (7 - sx % 8)) & 1, l.palofs);
        }
    }

    void draw_bitmap(const Memory &vram, const LayerView &l, unsigned y, int16_t *line, bool bpp8)
    {
        // 512x480, centred both ways (x 64-575 at 640x480, where the centring down is 0; halves rounded down, and
        // a screen smaller than 512x480 cuts it at the edges): 256x240 at 8 bits doubled, or 512x480 at 4 bits,
        // left pixel high. Bitmap 256's WIDE (oo-2 issue 36): 640x480, 320x240 doubled, centred the same way.
        auto half_down = [](int n) { return n >= 0 ? n / 2 : -((1 - n) / 2); };
        const int shown_w = bpp8 && l.wide ? 640 : 512;
        const int left = half_down(static_cast<int>(l.screen_w) - shown_w), top = half_down(static_cast<int>(l.screen_h) - 480);
        const int ry = static_cast<int>(y) - top;
        if (ry < 0 || ry >= 480)
            return; // above or below it: the border
        const unsigned h = l.wrap_h, w = l.wrap_w;
        const unsigned sy = ((bpp8 ? static_cast<unsigned>(ry) / 2 : static_cast<unsigned>(ry)) + l.vscroll) % h;
        const uint32_t row = l.map + sy * l.stride;
        const unsigned from = static_cast<unsigned>(std::max(0, left)),
                       to = static_cast<unsigned>(std::clamp(left + shown_w, 0, static_cast<int>(l.screen_w)));
        for (unsigned x = from; x < to; ++x)
        {
            const unsigned rx = static_cast<unsigned>(static_cast<int>(x) - left);
            const unsigned sx = ((bpp8 ? rx / 2 : rx) + l.hscroll) % w;
            if (bpp8)
                put(line[x], vram(row + sx), 0); // PALOFS is for 4-bit pixels
            else
            {
                const uint8_t b = vram(row + sx / 2);
                put(line[x], sx & 1 ? b & 0x0F : b >> 4, l.palofs);
            }
        }
    }

    void draw_bitmap640(const Memory &vram, const LayerView &l, unsigned y, int16_t *line)
    {
        // The whole screen at 8 bits a pixel; the colour is the pixel: PALOFS isn't used.
        const unsigned sy = (y + l.vscroll) % l.wrap_h;
        const uint32_t row = l.map + sy * l.stride;
        for (unsigned x = 0; x < l.screen_w; ++x)
            put(line[x], vram(row + ((x + l.hscroll) % l.wrap_w)), 0);
    }

    void draw_direct640(const Memory &vram, const LayerView &l, unsigned y, int16_t *line)
    {
        // Words, $0RGB low byte first (a palette entry's layout). Bit 15 set is transparent; bits 12-14 are
        // ignored; 0 is opaque black.
        const unsigned sy = (y + l.vscroll) % l.wrap_h;
        const uint32_t row = l.map + sy * l.stride;
        const unsigned w = l.wrap_w;
        unsigned sx = l.hscroll % w;
        for (unsigned x = 0; x < l.screen_w; ++x, sx = sx + 1 == w ? 0 : sx + 1)
        {
            const uint32_t at = row + sx * 2;
            const unsigned v = vram(at) | unsigned{vram(at + 1)} << 8;
            // Without a branch (a picture's transparent pixels are no pattern a predictor learns): opaque, the
            // direct colour; transparent, what is below, or 0 (covered, transparently) where nothing was.
            const int16_t below = line[x] == UNCOVERED ? int16_t{0} : line[x];
            line[x] = !(v & 0x8000) ? static_cast<int16_t>(DIRECT | (v & 0x0FFF)) : below;
        }
    }

    void draw_tiles(const Memory &vram, const LayerView &l, unsigned y, int16_t *line)
    {
        // Half the screen each way (320x240 at 640x480), doubled. The map is 32 or 64 entries each way of 2 bytes (VERA's): tile number
        // bits 0-7, then bits 0-1 tile bits 8-9, bit 2 H flip, bit 3 V flip, bits 4-7 palette offset.
        const unsigned size = l.config & TILE16 ? 16 : 8;
        const bool bpp8 = l.config & TILE8BPP;
        const unsigned map_w = l.config & MAP_W64 ? 64 : 32, map_h = l.config & MAP_H64 ? 64 : 32;
        const unsigned tile_bytes = size * size / (bpp8 ? 1 : 2);
        const unsigned ly = (y / 2 + l.vscroll) % (map_h * size);
        const uint32_t map_row = l.map + (ly / size) * map_w * 2;
        const uint32_t tiles = l.tile;
        for (unsigned x = 0; x < l.screen_w; ++x)
        {
            const unsigned lx = (x / 2 + l.hscroll) % (map_w * size);
            const uint32_t entry = map_row + (lx / size) * 2;
            const uint8_t lo = vram(entry), hi = vram(entry + 1);
            const unsigned tile = lo | (hi & 0x03u) << 8;
            const unsigned tx = hi & 0x04 ? size - 1 - lx % size : lx % size;
            const unsigned ty = hi & 0x08 ? size - 1 - ly % size : ly % size;
            const uint32_t at = tiles + tile * tile_bytes;
            if (bpp8)
                put(line[x], vram(at + ty * size + tx), 0); // 8 bits: no offsets
            else
            {
                const uint8_t b = vram(at + (ty * size + tx) / 2);
                put(line[x], tx & 1 ? b & 0x0F : b >> 4, static_cast<uint8_t>(((hi >> 4) + l.palofs) & 0x0F));
            }
        }
    }

    namespace
    {
        /// A line's collision masks, the screen's width, all 0.
        uint8_t *clear_masks(unsigned width)
        {
            static thread_local std::vector<uint8_t> masks;
            masks.assign(width, 0);
            return masks.data();
        }
    } // namespace

    void draw_sprites640(const Memory &vram, uint32_t table, uint32_t images, unsigned y, SpritePixel *line,
                         uint8_t &coll, const SpriteSpace &space)
    {
        // SPRCTL 1: the line the screen's width (640). An entry with byte 3 bit 7 set is full resolution: its row
        // from the screen line, its pixel at x (0-639). The others are doubled: the row from y / 2, the pixel at
        // 2x and 2x + 1 (x 0-319). One count (32) and one front order cover both sizes; each screen pixel has its
        // own collision mask, so two doubled sprites collide just as in the 320-wide space. X and Y are 15 bits,
        // taken modulo the wrap (1,024).
        uint8_t *masks = clear_masks(space.width);
        const unsigned wrap = space.wrap - 1;
        unsigned drawn = 0;
        for (unsigned n = 0; n < SPRITES && drawn < space.per_line; ++n)
        {
            const uint32_t e = table + n * 8;
            const uint8_t flags = vram(e + 6), size = vram(e + 7), xhi = vram(e + 3);
            const unsigned depth = (flags >> 2) & 3;
            if (!depth)
                continue;
            const bool one = xhi & SPRX_FULL;
            const unsigned w = 8u << ((size >> 4) & 3), h = 8u << (size >> 6);
            const unsigned sx = (vram(e + 2) | unsigned{xhi} << 8) & SPRITE_POS & wrap;
            const unsigned sy = (vram(e + 4) | unsigned{vram(e + 5)} << 8) & SPRITE_POS & wrap;
            const unsigned row = ((one ? y : y / 2) - sy) & wrap;
            if (row >= h)
                continue;
            ++drawn;
            const unsigned image = vram(e) | (vram(e + 1) & 0x7Fu) << 8; // 15 bits
            const bool bpp8 = vram(e + 1) & 0x80;
            const unsigned ty = flags & 0x02 ? h - 1 - row : row;
            const uint32_t at = images + uint32_t{image} * 256 + ty * (bpp8 ? w : w / 2);
            const uint8_t group = flags >> 4, palofs = size & 0x0F;
            const unsigned span = one ? space.width : space.width / 2, k = one ? 1 : 2; // k: screen pixels a sprite pixel
            for (unsigned i = 0; i < w; ++i)
            {
                const unsigned x = (sx + i) & wrap;
                if (x >= span)
                    continue;
                const unsigned tx = flags & 0x01 ? w - 1 - i : i;
                unsigned v;
                if (bpp8)
                    v = vram(at + tx);
                else
                {
                    const uint8_t b = vram(at + tx / 2);
                    v = tx & 1 ? b & 0x0F : b >> 4;
                }
                if (!v)
                    continue; // transparent
                const uint8_t colour = static_cast<uint8_t>(bpp8 ? v : (unsigned{palofs} << 4) | v);
                for (unsigned q = x * k, end = q + k; q < end; ++q)
                {
                    if (masks[q] & group)
                        coll |= static_cast<uint8_t>(masks[q] & group);
                    masks[q] |= group;
                    if (line[q].depth)
                        continue; // a lower-numbered sprite is already here, in front
                    line[q].colour = colour;
                    line[q].depth = static_cast<uint8_t>(depth);
                }
            }
        }
    }

    void draw_sprites320(const Memory &vram, uint32_t table, uint32_t images, unsigned ly, SpritePixel *line,
                         uint8_t &coll, const SpriteSpace &space)
    {
        // 64 entries of 8 bytes (VERA's): the lowest-numbered 32 (the screen's count) on this line are drawn,
        // and a lower number is in front. Collision groups (masks) record where opaque pixels overlap.
        const unsigned span = space.width / 2, wrap = space.wrap - 1;
        uint8_t *masks = clear_masks(span);
        unsigned drawn = 0;
        for (unsigned n = 0; n < SPRITES && drawn < space.per_line; ++n)
        {
            const uint32_t e = table + n * 8;
            const uint8_t flags = vram(e + 6), size = vram(e + 7);
            const unsigned depth = (flags >> 2) & 3;
            if (!depth)
                continue;
            const unsigned w = 8u << ((size >> 4) & 3), h = 8u << (size >> 6);
            const unsigned sx = (vram(e + 2) | unsigned{vram(e + 3)} << 8) & SPRITE_POS & wrap;
            const unsigned sy = (vram(e + 4) | unsigned{vram(e + 5)} << 8) & SPRITE_POS & wrap;
            const unsigned row = (ly - sy) & wrap;
            if (row >= h)
                continue;
            ++drawn;
            // The image: 15 bits of 256-byte units.
            const unsigned image = vram(e) | (vram(e + 1) & 0x7Fu) << 8;
            const bool bpp8 = vram(e + 1) & 0x80;
            const unsigned ty = flags & 0x02 ? h - 1 - row : row;
            const uint32_t at = images + uint32_t{image} * 256 + ty * (bpp8 ? w : w / 2);
            const uint8_t group = flags >> 4, palofs = size & 0x0F;
            for (unsigned i = 0; i < w; ++i)
            {
                const unsigned x = (sx + i) & wrap;
                if (x >= span)
                    continue;
                const unsigned tx = flags & 0x01 ? w - 1 - i : i;
                unsigned v;
                if (bpp8)
                    v = vram(at + tx);
                else
                {
                    const uint8_t b = vram(at + tx / 2);
                    v = tx & 1 ? b & 0x0F : b >> 4;
                }
                if (!v)
                    continue; // transparent
                if (masks[x] & group)
                    coll |= static_cast<uint8_t>(masks[x] & group);
                masks[x] |= group;
                if (line[x].depth)
                    continue; // a lower-numbered sprite is already here, in front
                line[x].colour = static_cast<uint8_t>(bpp8 ? v : (unsigned{palofs} << 4) | v);
                line[x].depth = static_cast<uint8_t>(depth);
            }
        }
    }

    void read_palette(const Memory &vram, uint32_t at, std::array<uint32_t, 256> &pal)
    {
        for (unsigned i = 0; i < 256; ++i)
            pal[i] = rgba(static_cast<uint16_t>((vram(at + 2 * i + 1) & 0x0F) << 8 | vram(at + 2 * i)));
    }

    void compose_line(const Memory &vram, const Scene &s, unsigned y, uint64_t frames, uint8_t &coll, uint32_t *out)
    {
        const std::array<uint32_t, 256> &pal = *s.palette;
        const unsigned width = s.space.width;
        // The line's buffers, the screen's width (640 at 640x480, the OO-1's one timing).
        static thread_local std::vector<int16_t> l0, l1;
        static thread_local std::vector<SpritePixel> spr;
        l0.assign(width, UNCOVERED);
        l1.assign(width, UNCOVERED);
        if ((s.ctrl & LAYER0_ON) && s.layer0)
            draw_layer(vram, *s.layer0, y, l0.data(), frames);
        if ((s.ctrl & LAYER1_ON) && s.layer1)
            draw_layer(vram, *s.layer1, y, l1.data(), frames);
        // SPRCTL 0: the half-width sprite line, read at x / 2. SPRCTL 1: the screen-wide one.
        spr.assign(width, SpritePixel{});
        if ((s.ctrl & SPRITES_ON) && s.sprites)
        {
            if (s.full)
                draw_sprites640(vram, s.sprtab, s.sprimg, y, spr.data(), coll, s.space);
            else
                draw_sprites320(vram, s.sprtab, s.sprimg, y / 2, spr.data(), coll, s.space);
        }
        const unsigned shift = s.full ? 0 : 1;
        for (unsigned x = 0; x < width; ++x)
        {
            const SpritePixel sp = spr[x >> shift];
            int c = l0[x] == UNCOVERED && l1[x] == UNCOVERED ? UNCOVERED : 0;
            if (sp.depth == 1)
                c = sp.colour;
            if (l0[x] > 0)
                c = l0[x];
            if (sp.depth == 2)
                c = sp.colour;
            if (l1[x] > 0)
                c = l1[x];
            if (sp.depth == 3)
                c = sp.colour;
            out[x] = c == UNCOVERED ? pal[s.border] : c >= DIRECT ? DIRECT_RGBA[c & 0xFFF] : pal[static_cast<uint8_t>(c)];
        }
    }

    // --- the boot splash ----------------------------------------------------------------------------------

    namespace
    {
        // The image's layout, version 3 (splashgen.py's docstring).
        constexpr unsigned PALETTE = 0x20, PARTS = 0x80, CURVES = 0xE0, PART_SIZE = 12, HEADER = 0xF0;
        constexpr uint8_t MIRROR = 0x01, ZOOM = 0x02, INK = 0x04;
    } // namespace

    bool Splash::valid() const
    {
        if (!rom_ || size_ < HEADER || rom_[0] != 'O' || rom_[1] != 'O' || rom_[2] != 'E' || rom_[3] != 'S')
            return false;
        const unsigned parts = rom_[5], curves = rom_[6];
        if (parts > 8 || curves > 4 || frames() == 0)
            return false;
        for (unsigned c = 0; c < curves; ++c)
            if (u16(CURVES + 4 * c) + 2u * rom_[CURVES + 4 * c + 2] > size_)
                return false;
        for (unsigned p = 0; p < parts; ++p)
        {
            const unsigned e = PARTS + p * PART_SIZE;
            const unsigned image = u16(e), w = u16(e + 2), h = u16(e + 4);
            if (image + static_cast<size_t>((w + 3) / 4) * h > size_)
                return false;
        }
        return true;
    }

    unsigned Splash::raw(unsigned c, int t) const
    {
        if (c >= rom_[6] || t < 0 || t >= rom_[CURVES + 4 * c + 2])
            return 0;
        return u16(u16(CURVES + 4 * c) + 2 * static_cast<unsigned>(t));
    }

    Splash::Step Splash::step(unsigned c, int t) const
    {
        Step s;
        const unsigned e = raw(c, t);
        if (!e)
            return s;
        s.visible = e & 0x8000;
        s.offset = static_cast<int>(e & 0x7FF);
        if (s.offset & 0x400)
            s.offset -= 0x800;
        s.blur = (e >> 11) & 7;
        s.flash = (e >> 14) & 1;
        return s;
    }

    void Splash::draw_line(unsigned frame, unsigned y, uint32_t *out) const
    {
        const unsigned parts = rom_[5], curves = rom_[6], band = rom_[7], glint_start = u16(10),
                       glint_speed = rom_[12], fade = rom_[13], shake_start = u16(14), shake_curve = rom_[16];
        const int f = static_cast<int>(frame);
        const int shake = shake_curve < curves ? step(shake_curve, f - static_cast<int>(shake_start)).offset : 0;
        std::array<uint8_t, WIDTH> v{};    // palette index 0-47 at each x
        std::array<uint8_t, WIDTH> best{}; // its intensity: the brightest part wins, a later one on a tie
        std::array<int, 1024> sums{};      // a row's coverage (0-3) as prefix sums
        auto put = [&](int x, int i, unsigned high) {
            const auto at = static_cast<size_t>(x);
            if (i > 0 && i >= best[at])
            {
                best[at] = static_cast<uint8_t>(i);
                v[at] = static_cast<uint8_t>(static_cast<unsigned>(i) | high);
            }
        };
        for (unsigned p = 0; p < parts; ++p)
        {
            const unsigned e = PARTS + p * PART_SIZE;
            const unsigned image = u16(e), w = u16(e + 2), h = u16(e + 4);
            const int home_x = static_cast<int>(u16(e + 6)), home_y = static_cast<int>(u16(e + 8));
            const int t = f - rom_[e + 10];
            const uint8_t flags = rom_[e + 11];
            const unsigned curve = (flags >> 4) & 3, ink = flags & INK ? 32 : 0;
            if (t < 0 || w + 1 > sums.size())
                continue;
            const unsigned stride = (w + 3) / 4;
            const int iw = static_cast<int>(w), ih = static_cast<int>(h);
            auto cov = [&](unsigned c, unsigned sy) { return (rom_[image + sy * stride + (c >> 2)] >> (6 - 2 * (c & 3))) & 3; };
            auto floor_div256 = [](int n) { return n >= 0 ? n / 256 : -((-n + 255) / 256); };
            if (flags & ZOOM)
            {
                // Scaled about its centre: the source steps inv/256 a pixel. (On the card: an
                // accumulator stepped by inv each pixel, another each line; one read a pixel.)
                const unsigned c = raw(curve, t);
                if (c && !(c & 0x8000))
                    continue;
                const int inv = c ? static_cast<int>(c & 0x7FF) : 256, level = c ? static_cast<int>((c >> 11) & 15) : 15;
                const int cx = home_x + iw / 2, cy = home_y + ih / 2 + shake;
                const int sy = ih / 2 + floor_div256((static_cast<int>(y) - cy) * inv);
                if (sy < 0 || sy >= ih || inv <= 0)
                    continue;
                for (int x = 0; x < static_cast<int>(WIDTH); ++x)
                {
                    const int sx = iw / 2 + floor_div256((x - cx) * inv);
                    if (sx >= 0 && sx < iw)
                        put(x, (cov(static_cast<unsigned>(sx), static_cast<unsigned>(sy)) * 5 * (level + 1)) >> 4, ink);
                }
                continue;
            }
            Step s = step(curve, t);
            if (!s.visible)
                continue;
            if (flags & MIRROR)
                s.offset = -s.offset;
            const int sy = static_cast<int>(y) - (home_y + shake);
            if (sy < 0 || sy >= ih)
                continue;
            // The row's coverage as prefix sums: a box of any width is one subtraction. (The card
            // keeps a running sum over a delay line instead, as the pixels stream past.)
            for (unsigned c = 0; c < w; ++c)
                sums[c + 1] = sums[c] + cov(c, static_cast<unsigned>(sy));
            const int bw = 1 << s.blur, lo = bw / 2, hi = bw - lo;
            const int left = home_x + s.offset;
            for (int x = std::max(0, left - hi + 1); x < std::min<int>(WIDTH, left + iw + lo); ++x)
            {
                const int sx = x - left; // the box is sx - lo .. sx + hi - 1, clipped to the image
                const int a = std::clamp(sx - lo, 0, iw), b = std::clamp(sx + hi, 0, iw);
                put(x, ((sums[static_cast<size_t>(b)] - sums[static_cast<size_t>(a)]) * 5) >> s.blur, s.flash << 4 | ink);
            }
        }
        if (f >= static_cast<int>(glint_start))
        {
            const int pos = (f - static_cast<int>(glint_start)) * static_cast<int>(glint_speed) -
                            static_cast<int>(band) - 240;
            if (pos < static_cast<int>(WIDTH))
                for (unsigned x = 0; x < WIDTH; ++x)
                {
                    const int d = static_cast<int>(x + y / 2) - pos;
                    if (v[x] && v[x] < 32 && d >= 0 && d < static_cast<int>(band)) // ink doesn't shine
                        v[x] |= 16;
                }
        }
        const int k = static_cast<int>(frames()) - f;
        if (k <= 1 << fade)
            for (uint8_t &c : v)
            {
                const int i = ((c & 15) * k) >> fade;
                c = i ? static_cast<uint8_t>((c & 0x30) | i) : 0;
            }
        for (unsigned x = 0; x < WIDTH; ++x)
        {
            const unsigned at = PALETTE + 2u * v[x];
            out[x] = rgba(static_cast<uint16_t>((rom_[at + 1] & 0x0F) << 8 | rom_[at]));
        }
    }

    // --- Apple II mode ---------------------------------------------------------------------------------------

    namespace
    {
        /// The IIe's 16 lo-res colours (the hi-res ones are among them), in 12 bits.
        constexpr std::array<uint16_t, 16> LORES = {0x000, 0xE26, 0x65B, 0xF4F, 0x0A6, 0x999, 0x1CF, 0xDCF,
                                                    0x670, 0xF64, 0x999, 0xFAD, 0x1F4, 0xDD9, 0x7FD, 0xFFF};
        constexpr unsigned VIOLET = 3, GREEN = 12, BLUE = 6, ORANGE = 9, WHITE = 15;

        /// Text and lo-res row r's offset in a page; hi-res line a's.
        uint16_t text_row(unsigned r) { return static_cast<uint16_t>((r & 7) * 0x80 + (r >> 3) * 0x28); }
        uint16_t hires_line(unsigned a)
        {
            return static_cast<uint16_t>((a & 7) * 0x400 + ((a >> 3) & 7) * 0x80 + (a >> 6) * 0x28);
        }
    } // namespace

    void draw_apple(const Memory &vram, uint32_t chars, const uint8_t *ram01, const AppleSwitches &s,
                    uint64_t frames, unsigned y, uint32_t *out)
    {
        const auto apple = [ram01](uint32_t bank, uint16_t addr) -> uint8_t {
            return ram01 ? ram01[bank << 16 | addr] : 0;
        };
        const uint32_t black = rgba(0x000);
        for (unsigned x = 0; x < WIDTH; ++x)
            out[x] = black;
        if (y < APPLE_TOP || y >= APPLE_TOP + 384)
            return;
        const unsigned a = (y - APPLE_TOP) / 2; // the Apple's line, 0-191
        const bool page2 = s.page2 && !s.store80;
        uint32_t *px = out + APPLE_LEFT;

        if (s.text || (s.mixed && a >= 160))
        {
            const uint16_t row = static_cast<uint16_t>((page2 ? 0x0800 : 0x0400) + text_row(a / 8));
            const bool flash_on = (frames / BLINK_FRAMES) & 1;
            const uint32_t on = rgba(LORES[WHITE]);
            auto dots = [&](uint8_t code) {
                unsigned idx = code;
                if (!s.altchar && code >= 0x40 && code < 0x80) // flashing: inverse, then normal
                    idx = flash_on ? (code & 0x3Fu) | 0x80 : code & 0x3Fu;
                return static_cast<uint8_t>(~vram(chars + idx * 8 + a % 8)); // lit where 0
            };
            if (s.col80)
            {
                for (unsigned col = 0; col < 80; ++col)
                {
                    const uint8_t d = dots(apple(col & 1 ? 0 : 1, static_cast<uint16_t>(row + col / 2)));
                    for (unsigned b = 0; b < 7; ++b)
                        px[col * 7 + b] = (d >> b) & 1 ? on : black;
                }
            }
            else
            {
                for (unsigned col = 0; col < 40; ++col)
                {
                    const uint8_t d = dots(apple(0, static_cast<uint16_t>(row + col)));
                    for (unsigned b = 0; b < 7; ++b)
                        px[col * 14 + b * 2] = px[col * 14 + b * 2 + 1] = (d >> b) & 1 ? on : black;
                }
            }
            return;
        }
        const bool twice = s.col80 && s.dhires; // the double modes: 80COL with AN3 off
        if (!s.hires && twice) // double lo-res: 80 blocks of 7 dots, aux then main
        {
            const uint16_t row = static_cast<uint16_t>((page2 ? 0x0800 : 0x0400) + text_row(a / 8));
            for (unsigned col = 0; col < 80; ++col)
            {
                const uint8_t b = apple(col & 1 ? 0 : 1, static_cast<uint16_t>(row + col / 2));
                unsigned n = (a & 4) ? b >> 4 : b & 0x0F;
                if (!(col & 1))
                    n = (n >> 1 | n << 3) & 0x0F; // aux blocks fall a dot out of phase: shown rotated
                const uint32_t c = rgba(LORES[n]);
                for (unsigned i = 0; i < 7; ++i)
                    px[col * 7 + i] = c;
            }
            return;
        }
        if (s.hires && twice) // double hi-res: 560 dots, aux and main bytes in turn
        {
            const uint16_t line = static_cast<uint16_t>((page2 ? 0x4000 : 0x2000) + hires_line(a));
            std::array<uint8_t, 560> dots{};
            for (unsigned col = 0; col < 40; ++col)
                for (unsigned half = 0; half < 2; ++half)
                {
                    const uint8_t b = apple(half ? 0 : 1, static_cast<uint16_t>(line + col));
                    for (unsigned i = 0; i < 7; ++i)
                        dots[col * 14 + half * 7 + i] = (b >> i) & 1;
                }
            for (unsigned g = 0; g < 560; g += 4) // each 4 dots, by where they fall: a colour
            {
                const unsigned v = unsigned{dots[g]} | unsigned{dots[g + 1]} << 1 | unsigned{dots[g + 2]} << 2 | unsigned{dots[g + 3]} << 3;
                const uint32_t c = rgba(LORES[v]);
                for (unsigned i = 0; i < 4; ++i)
                    px[g + i] = c;
            }
            return;
        }
        if (!s.hires) // lo-res: two blocks a byte, the low nibble on top
        {
            const uint16_t row = static_cast<uint16_t>((page2 ? 0x0800 : 0x0400) + text_row(a / 8));
            for (unsigned col = 0; col < 40; ++col)
            {
                const uint8_t b = apple(0, static_cast<uint16_t>(row + col));
                const uint32_t c = rgba(LORES[(a & 4) ? b >> 4 : b & 0x0F]);
                for (unsigned i = 0; i < 14; ++i)
                    px[col * 14 + i] = c;
            }
            return;
        }
        // hi-res: 7 dots a byte, bit 0 first; bit 7 delays them half a dot
        const uint16_t line = static_cast<uint16_t>((page2 ? 0x4000 : 0x2000) + hires_line(a));
        std::array<bool, 282> dot{}; // one each side, off
        std::array<bool, 40> shift{};
        for (unsigned col = 0; col < 40; ++col)
        {
            const uint8_t b = apple(0, static_cast<uint16_t>(line + col));
            shift[col] = b & 0x80;
            for (unsigned i = 0; i < 7; ++i)
                dot[1 + col * 7 + i] = (b >> i) & 1;
        }
        auto colour = [&](unsigned d) { // a lone dot's colour, from where it falls
            const bool hi = shift[d / 7];
            return d & 1 ? (hi ? ORANGE : GREEN) : (hi ? BLUE : VIOLET);
        };
        for (unsigned d = 0; d < 280; ++d)
        {
            const bool hi = shift[d / 7];
            unsigned c = WHITE;
            if (!dot[1 + d])
            {
                // NTSC smears colour across a gap: off between two dots of one colour, that colour
                if (!(d > 0 && d < 279 && dot[d] && dot[2 + d]) || colour(d - 1) != colour(d + 1) ||
                    (d > 1 && dot[d - 1]) || (d < 278 && dot[3 + d]))
                    continue;
                c = colour(d - 1);
            }
            else if (!dot[d] && !dot[2 + d])
                c = colour(d);
            const uint32_t rgb = rgba(LORES[c]);
            const unsigned x = d * 2 + (hi ? 1 : 0);
            px[x] = rgb;
            if (x + 1 < 560)
                px[x + 1] = rgb;
        }
    }
} // namespace ooe::emu::raster
