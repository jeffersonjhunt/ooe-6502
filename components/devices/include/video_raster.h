#pragma once

/**
 * @file video_raster.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The video cards' drawing: the layers, the sprites, the compositor, the boot splash's renderer and Apple II
 *        mode's display.
 * @version 0.2.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The OO-1's revision 2 card (video_card.h) drew these itself; the OO-2's card (dp_video.h) carries them (oo-2's
 * hw/design.md, "Video": "the OO-1's `VideoCard` drawing code ... carried on the base"), so they live here, once,
 * and both cards call them. Each reads card memory through a Memory view (a byte past what is fitted reads $FF,
 * as the OO-1's card_peek()), with each layer's geometry given (LayerView): where its map and tiles are, its
 * scrolls, and for a bitmap or mono layer the row's bytes and where the scrolls wrap. The OO-1's card gives its
 * fixed rows (256, 80, 1,024 or 1,280 bytes) and wraps; the OO-2's gives a surface's pitch, width and height. The
 * arithmetic is the OO-1's, unchanged, so the OO-1's card draws exactly as before. A text layer's cell, columns
 * and rows (the OO-2's CELLW, CELLH, COLS and ROWS, oo-2 issue 16) are the LayerView's too; the OO-1's card leaves
 * them 0, which is its fixed 8 x 16 layer. The OO-2's hardware text cursor (oo-2 issue 23) is the LayerView's too,
 * drawn into a text layer's pixels; the OO-1's card leaves it off.
 *
 * The screen's size is the LayerView's and the Scene's too (the OO-2's screen modes, oo-2 issue 17): WIDTH x
 * HEIGHT, 640 x 480, by default, which is the OO-1's one timing and the OO-2's entry 0. In another size text, tile,
 * mono, bitmap 640 and direct 640 cover the screen, bitmap 256 and 512 keep their 512 x 480 centred both ways, and
 * the sprites' space is the screen's (half of it each way, doubled), with the Scene's wrap and count a line.
 *
 * A layer's line is int16_t a pixel: UNCOVERED (-1) where the layer doesn't reach (the border shows), 0
 * transparent, 1-255 a palette entry, DIRECT | 12 bits a direct 640 colour.
 *
 * Apple II mode's display (draw_apple()) is the OO-1's card's, moved here unchanged (0.2.0) so that the OO-2's card
 * draws the IIe as the OO-1's does (oo-2's hw/design.md, "Apple II modes": the OO-1's rules carried).
 *
 * The splash (Splash) is the OO-1's renderer over an image in splashgen.py's version 3 layout, wherever the image
 * is: the OO-1's card's own ROM (splash_rom.h), or the OO-2's handle, its image loaded from the system flash.
 */

#include <array>
#include <cstddef>
#include <cstdint>

namespace ooe::emu
{
    struct AppleSwitches; // apple_io.h
} // namespace ooe::emu

namespace ooe::emu::raster
{
    constexpr unsigned WIDTH = 640, HEIGHT = 480;
    constexpr uint32_t BLACK = 0xFF000000;
    constexpr int16_t UNCOVERED = -1;
    /// A direct 640 pixel in the line: DIRECT | its 12 bits (all > 0, so it covers as a palette index does).
    constexpr int16_t DIRECT = 0x1000;
    constexpr unsigned BLINK_FRAMES = 16; ///< on, then off: about 1.9 Hz, as on the PC
    constexpr uint8_t TEXT80 = 0, TEXT40 = 1, TILE = 2, BITMAP256 = 3, BITMAP512 = 4, MONO = 5, BITMAP640 = 6,
                      DIRECT640 = 7;
    constexpr uint8_t BLINK = 0x80, TILE16 = 0x08, TILE8BPP = 0x10, MAP_W64 = 0x20, MAP_H64 = 0x40; ///< CONFIG
    /// CONFIG bit 3 on bitmap 256 with the OO-2's video firmware 1.1 (oo-2 issue 36): WIDE, 320 across. The bit is
    /// TILE16's; the card that has it says so in LayerView::wide, so this file never reads it from CONFIG.
    constexpr uint8_t WIDE = 0x08;
    constexpr uint8_t DISPLAY = 0x01, LAYER0_ON = 0x02, LAYER1_ON = 0x04, SPRITES_ON = 0x08;     ///< CTRL
    constexpr uint8_t SPRX_FULL = 0x80; ///< a sprite entry's byte 3 (X high) bit 7

    /// 12-bit palette colour (0x0RGB) as a frame pixel: R, G, B, A bytes in memory.
    uint32_t rgba(uint16_t rgb12);
    /// Direct 640's colours: the 4,096 rgba() values.
    extern const std::array<uint32_t, 4096> DIRECT_RGBA;

    /// Card memory as the drawing reads it: a byte past `size` reads $FF.
    struct Memory
    {
        const uint8_t *bytes{nullptr};
        size_t size{0};
        uint8_t operator()(uint32_t addr) const { return addr < size ? bytes[addr] : 0xFF; }
    };

    /// A text layer's hardware cursor (the OO-2's CURCTL to CURCOL, oo-2 issue 23), as its card resolves it for a
    /// frame: `on` only while it is shown this frame (SHOW set and in the blink's shown half). Its cell is the one
    /// at column `x`, row `y` of the layer's map; its lines `top` to `bottom` of the cell, clipped to the cell.
    struct TextCursor
    {
        bool on{false};
        uint16_t x{0}, y{0};
        uint8_t top{0}, bottom{0};
        bool own{false};   ///< drawn in `colour`, a palette index taken whole; else the cell's colours swapped
        uint8_t colour{0}; ///< CURCOL
    };

    /// One layer as it is drawn: CONFIG, and where its registers point now.
    struct LayerView
    {
        uint8_t config{0};
        uint32_t map{0}, tile{0}; ///< card addresses
        uint16_t hscroll{0}, vscroll{0};
        uint8_t palofs{0};
        /// A bitmap or mono layer's: a row's bytes, and the width and height its scrolls wrap at.
        uint32_t stride{0};
        unsigned wrap_w{1}, wrap_h{1};
        /// A text layer's cell, columns and rows (the OO-2's CELLW, CELLH, COLS and ROWS, as latched; COLS and
        /// ROWS 16 bits with COLSHI and ROWSHI). 0 in each is the default, 8 x 16 cells and as many as fit the
        /// screen: the OO-1's fixed layer, which its card draws by leaving them 0.
        uint8_t cell_w{0}, cell_h{0};
        uint16_t cols{0}, rows{0};
        /// The screen the layer is drawn on: the OO-2's screen mode's WIDTH and HEIGHT (the OO-1's, 640 x 480).
        unsigned screen_w{WIDTH}, screen_h{HEIGHT};
        /// A text layer's cursor, drawn into the layer's pixels (the OO-1's card leaves it off).
        TextCursor cursor{};
        /// Bitmap 256's WIDE (the OO-2's video firmware 1.1, oo-2 issue 36): 320 x 240 doubled to 640 x 480, centred
        /// as bitmap 256 is, in place of 256 x 240 doubled to 512 x 480. The OO-1's card leaves it false.
        bool wide{false};
    };

    /// A text layer's shape, its settings resolved (oo-2's hw/design.md, "The text layer's cells").
    struct TextShape
    {
        unsigned cell_w{8}, cell_h{16}; ///< the cell in the layer's own pixels (text 40 shows it doubled across)
        unsigned cols{80}, rows{30};
        unsigned row_bytes{1}; ///< a glyph row's bytes: 1 for a cell up to 8 wide, 2 for one 9-16 wide
        uint32_t stride{16};   ///< a glyph's bytes: a row's x 16 up to 16 high, x 32 for 17-32
        unsigned extent_w{640}, extent_h{480}; ///< COLS x CELLW by ROWS x CELLH: where the scrolls wrap
        bool ok{true}; ///< in range: a cell of 4-16 by 4-32 and an extent of at most 65,535 each way
        uint32_t map_bytes() const { return uint32_t{cols} * rows * 2; }
        uint32_t font_bytes() const { return 256 * stride; }
    };
    /// Layer `l`'s shape as text 80 (`wide` false) or text 40 (`wide` true).
    TextShape text_shape(const LayerView &l, bool wide);

    struct SpritePixel
    {
        uint8_t colour{0};
        uint8_t depth{0}; ///< 0: no sprite here
    };

    /// Line `y` of layer `l` into `line`, by its type; `frames` the frames since reset (text's blink).
    void draw_layer(const Memory &vram, const LayerView &l, unsigned y, int16_t *line, uint64_t frames);
    void draw_text(const Memory &vram, const LayerView &l, unsigned y, int16_t *line, bool wide, uint64_t frames);
    void draw_mono(const Memory &vram, const LayerView &l, unsigned y, int16_t *line);
    void draw_bitmap(const Memory &vram, const LayerView &l, unsigned y, int16_t *line, bool bpp8);
    void draw_bitmap640(const Memory &vram, const LayerView &l, unsigned y, int16_t *line);
    void draw_direct640(const Memory &vram, const LayerView &l, unsigned y, int16_t *line);
    void draw_tiles(const Memory &vram, const LayerView &l, unsigned y, int16_t *line);

    constexpr unsigned SPRITES = 64, SPRITES_PER_LINE = 32, SPRITE_WIDTH = WIDTH / 2;
    constexpr unsigned SPRITE_WRAP = 1024; ///< 640 x 480's (and 800 x 600's): X and Y taken modulo it
    constexpr unsigned SPRITE_POS = 0x7FFF; ///< an entry's X and Y: 15 bits (X's bit 15 is FULL)
    /// How a screen draws its sprites: its width (the doubled space is half), the most drawn a line, the wrap.
    struct SpriteSpace
    {
        unsigned width{WIDTH};
        unsigned per_line{SPRITES_PER_LINE};
        unsigned wrap{SPRITE_WRAP}; ///< a power of two
    };
    /// Line `ly` of the half-size sprite space (320 x 240 at 640 x 480), every sprite doubled (SPRCTL 0), from
    /// the table at `table` and the images at `images` + an entry's offset x 256; collisions' groups ORed into
    /// `coll`.
    void draw_sprites320(const Memory &vram, uint32_t table, uint32_t images, unsigned ly, SpritePixel *line,
                         uint8_t &coll, const SpriteSpace &space = {});
    /// Screen line `y`, the screen's width (SPRCTL 1): doubled and full-resolution sprites; collisions per screen
    /// pixel.
    void draw_sprites640(const Memory &vram, uint32_t table, uint32_t images, unsigned y, SpritePixel *line,
                         uint8_t &coll, const SpriteSpace &space = {});

    /// The compositor's inputs for a line: the palette (256 entries already looked up), CTRL, BORDER, the
    /// layers to draw (nullptr: that layer shows nothing), and the sprites' table and images (`sprites` false: none).
    struct Scene
    {
        const std::array<uint32_t, 256> *palette{nullptr};
        uint8_t ctrl{0}, border{0};
        bool full{false}; ///< SPRCTL's FULL
        const LayerView *layer0{nullptr}, *layer1{nullptr};
        bool sprites{false};
        uint32_t sprtab{0}, sprimg{0};
        /// The screen's width, and its sprites' count a line and wrap (the OO-1's: 640, 32, 1,024). The layers
        /// carry the screen's size each (LayerView's screen_w and screen_h).
        SpriteSpace space{};
    };
    /// Line `y` of the display, s.space.width pixels into `out`, CTRL's display bit set: back to front the border or entry 0, depth-1 sprites,
    /// layer 0, depth-2 sprites, layer 1, depth-3 sprites. Sprite collisions ORed into `coll`.
    void compose_line(const Memory &vram, const Scene &s, unsigned y, uint64_t frames, uint8_t &coll, uint32_t *out);
    /// The palette at card address `at` (256 entries of 2 bytes, `$0RGB`), as compose_line() takes it.
    void read_palette(const Memory &vram, uint32_t at, std::array<uint32_t, 256> &pal);

    /// Apple II mode's picture: 560 x 384 centred in 640 x 480 (each Apple dot 2 x 2, or 1 x 2 in the
    /// 560-dot modes).
    constexpr unsigned APPLE_LEFT = (WIDTH - 560) / 2, APPLE_TOP = (HEIGHT - 384) / 2;
    /// Line `y` of Apple II mode's display: the IIe's (an enhanced IIe's with the extended 80-column card) as
    /// switches `s` say, from banks 0 and 1 (`ram01`: main memory, then auxiliary, 128 KB; nullptr reads 0), its
    /// text from the character set at card address `chars` (8 bytes a code, 256 codes, bit 0 the leftmost of 7
    /// dots, lit where 0), flashing characters by `frames`. 40- and 80-column text, lo-res, hi-res, the double
    /// modes and mixed mode, colour by the OO-1's simple NTSC rules (video_card.h says them).
    void draw_apple(const Memory &vram, uint32_t chars, const uint8_t *ram01, const AppleSwitches &s,
                    uint64_t frames, unsigned y, uint32_t *out);

    /**
     * @brief The boot splash's image (splashgen.py's version 3: 'OOES', its header, palette, parts, curves and
     * images), drawn a line at a time. `rom` must hold the whole image; valid() checks what can be checked.
     */
    class Splash
    {
    public:
        explicit Splash(const uint8_t *rom = nullptr, size_t size = 0) : rom_(rom), size_(size) {}
        /// The header's magic and counts in range, every part's, curve's and image's bytes inside the image.
        bool valid() const;
        unsigned frames() const { return u16(8); }
        /// Line `y` of splash frame `frame` into `out` (WIDTH pixels).
        void draw_line(unsigned frame, unsigned y, uint32_t *out) const;

    private:
        unsigned u16(unsigned at) const { return static_cast<unsigned>(rom_[at] | rom_[at + 1] << 8); }
        unsigned raw(unsigned c, int t) const;
        struct Step
        {
            bool visible{true};
            int offset{0};
            unsigned blur{0}, flash{0};
        };
        Step step(unsigned c, int t) const;
        const uint8_t *rom_;
        size_t size_;
    };
} // namespace ooe::emu::raster
