#pragma once

/**
 * @file dp_video.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-2's video card (module 9, ID $93) on the device protocol's base, and its 512 KB aperture.
 * @version 0.5.0
 * @date 2026-12-18
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The spec is the oo-2 repository's hw/design.md (main c4a231a), "Video" (batch 4's dispositions), with its
 * register map in backplane/bios/backplane.inc's VIDEO_ names, and "Emulator", "The device models" (batch 6's):
 * the OO-1's drawing (video_raster.h) carried on the protocol's base (dp_card.h), with handles where the OO-1's
 * card read card addresses. Milestone M4b builds:
 *
 * - **The identity:** DP_CLASS 1, DP_DEVICE $0093, DP_HWREV 1, DP_MEMSIZE 128 (8 MB), "OO-2 video";
 *   DP_FEATURES byte 0 $1F (FWUPDATE, READ, WIDE, APERTURE, SELFTEST) and byte 2 $3B (DRAW; APPLE since
 *   0.2.0, the Apple II modes and APPLE_CHARS, below; MODES since 0.3.0, the screen modes, below; CURSOR and
 *   POINTER since 0.4.0, the text cursor and the mouse pointer, below).
 *   The aperture's run is card memory 0-512 KB (APBASE 0), shown at $F00000.
 * - **Its own registers** (+$00-$7F, revision 2's offsets where revision 2 had them):
 *
 *     $00 CTRL     bit 0 display, 1 layer 0, 2 layer 1, 3 sprites     $01 BORDER  a palette index
 *     $04 IEN      bit 0 vertical blank, 1 the line LINE, 2 a collision
 *     $05 ISR      the same, pending; write 1s to clear. ISR AND IEN sets DP_ISR's OWN and pulls /IRQ (ID 9)
 *     $06-$07 LINE write: the line interrupt's line (16 bits; one of VTOTAL or more never matches); read: the
 *                  line the beam is on, in the mode's own lines
 *     $08 STATUS   bit 7 VBLANK, bit 6 SURFBAD, bits 3-0 COLL           $09 SPLASH  bit 0: play the splash
 *     $0A-$0B PAL  $0C-$0D SPRTAB  handles, latched                    $0E SPRCTL  bit 0 FULL
 *     $0F VMODE    0 native; a write of 1 (the SNES mode, reserved) or more is ignored: reads 0
 *     layer n at $10 + n x $10: +0 CONFIG, +1-2 MAP, +3-4 TILE (handles, latched), +5-6 HSCROLL, +7-8 VSCROLL
 *                  (16 bits, latched), +9 PALOFS, +A-F CELLW, CELLH, COLS, ROWS, COLSHI, ROWSHI (bytes, latched;
 *                  below)
 *     $30 PTRCTL, $31 PTRPAL, $32-$35 PTRX and PTRY, $36-$37 PTRHOTX and PTRHOTY, $38-$39 PTRIMG: the mouse
 *                  pointer (latched; below)
 *     $40-$41 SPRIMG, $42-$43 SPLASHSRC handles; $44-$45 APBASE (read: 0)
 *     $46-$47 SCREEN the screen mode, an index into the list (latched); $48-$49 MODES (read: 2);
 *     $4A-$4B MODESEL the entry MODEINFO shows; $50-$6F MODEINFO (read) the entry's 32 bytes
 *     $70 CURCTL, $71 CURBLINK, $72 CURTOP, $73 CURBOT, $74-$77 CURX and CURY, $78 CURCOL: the text cursor
 *                  (latched; below); $7F ID $93
 *
 *   A 16-bit register takes its value when its high byte is written. Every other byte reads 0. /RESET, CTRL's
 *   RESET and FWRESTART set them all to 0 but ID, APBASE, MODES and MODEINFO: the display off, every handle
 *   register naming none, the screen at entry 0 (at once: the beam starts entry 0's frame at its line 0).
 * - **Latching** at the start of the mode's line HEIGHT (vertical blank; 480 at 640 x 480): SCREEN, PAL, SPRTAB,
 *   SPRIMG, each layer's MAP and TILE are
 *   looked up then, and the scrolls taken. A latched handle that doesn't exist, is too small for what its
 *   register reads or isn't a surface of the layer type's format shows nothing (a black palette, no layer, no
 *   sprites), and STATUS's SURFBAD says so until the next vertical blank. Handle 0 names none: nothing shows,
 *   with no SURFBAD. SURFBAD counts only what is in use then: the palette with the display on, a layer that is
 *   on (its MAP, and the font or tiles its type reads), the sprites' table and images with the sprites on.
 *   Memory a latched handle reads is kept after a free or a move (DpCard::class_holds()) until the vertical
 *   blank after which nothing latched reads it.
 * - **The text layer's cells** (oo-2 issue 16; ooe-6502 issue 28; hw/design.md, "The text layer's cells"): a
 *   text layer's CELLW (4-16), CELLH (4-32), COLS and ROWS (1-65,535 with COLSHI and ROWSHI), latched with MAP
 *   and TILE; 0 in each is the default, 8 x 16 cells and as many as fit the screen (80 or 40 by 30 at 640 x 480),
 *   today's layer exactly. The layer's extent is COLS x
 *   CELLW by ROWS x CELLH, where its scrolls wrap; it covers that from the top left (doubled across for text 40)
 *   up to the screen's edges, with the border past it. MAP holds ROWS x COLS cells of 2 bytes; TILE 256 glyphs at
 *   a stride of a glyph row's bytes (1 up to 8 wide, 2 for 9-16) x 16 (x 32 for 17-32 high). A cell out of range,
 *   or an extent over 65,535 either way, shows nothing and sets SURFBAD, as a bad handle does. The other types
 *   ignore the six (raster::text_shape()).
 * - **Surfaces** (SURF_ALLOC): formats I1, I4, I8 and RGB444, 1-65,535 each way; the pitch the width times the
 *   format's bits, rounded up to 16 bits, in bytes; a size of pitch x height. A bitmap or mono layer reads its
 *   surface at its pitch and wraps its scrolls at the surface's width and height (all of it shown); a tile layer
 *   reads its handles as bytes at revision 2's geometry, and a text layer at its cells' (above).
 * - **The class's commands:** SURF_ALLOC $20, SURF_INFO $21, RECT_WRITE $30 and RECT_READ $31 (a transfer of
 *   the rectangle's rows, a span a row), FILL $40, COPY $41, BLIT $42 (OP, KEY, EXPAND), DRAWLINE $43, DRAWTEXT
 *   $44 (glyphs of its flags' bits 7-3 wide, 1-16, 0 meaning 8, and 1-32 high, from a font laid out as a text
 *   layer's for that cell) and VSYNC $50, which waits at the ring's head until the next vertical blank begins. The draws clip to
 *   their surfaces; COPY and BLIT within one surface copy as if through a buffer. E_FORMAT ($40) for a plain
 *   handle where a surface is needed, or formats that don't suit. SURF_INFO doesn't name its handle (it hands
 *   nothing back): its "held" bit says whether the host holds it.
 * - **The splash:** SPLASH's bit 0 plays splashgen.py's image (video_raster.h's Splash) from SPLASHSRC's handle,
 *   from the next vertical blank, over everything, for its frames, then clears itself; a handle that isn't a
 *   valid image leaves SPLASH 0 and sets SURFBAD. STOP and every reset stop it.
 * - **SELFTEST** tests bits 0-2 (card memory, the line buffers and palette, the draw engine).
 *
 * - **Screen modes** (oo-2 issue 17; ooe-6502 issue 29; hw/design.md, "Screen modes"): the card's list, read
 *   through MODESEL and MODEINFO, holds entry 0, 640 x 480 at 59.94 Hz (the default, and /RESET's), and entry 1,
 *   VESA 800 x 600 at 60.32 Hz. SCREEN chooses one (a write of MODES or more is ignored), latched at the vertical
 *   blank: the frame being drawn ends in the old mode, its interrupt at the old HEIGHT, and the blank and the next
 *   frame are the new mode's (the beam goes on from the new mode's line HEIGHT, on its own dot clock). Nothing else
 *   changes; what the registers mean follows the mode: text, tile, mono, bitmap 640 and direct 640 cover the
 *   screen (a bitmap's surface at least its size), bitmap 256 and 512 stay 512 x 480 centred both ways, "as many as
 *   fit" counts the new screen, the sprites' units are the screen's (half, doubled) and they wrap at 2^SPRWRAP. The
 *   entry's limits are enforced: a direct 640 layer past DIRECT shows nothing and sets SURFBAD; a line draws its
 *   SPRDIRECT lowest-numbered sprites while a direct 640 layer is shown, else its SPRITES. The splash is drawn at
 *   640 x 480, centred, black round it; Apple IIe mode is entry 0's (its entry and exit are a /RESET).
 * - **Sprites** (an entry's X and Y): 15 bits each (X's byte 3 bit 7 is FULL), taken modulo the mode's wrap.
 * - **Bitmap 256's WIDE** (firmware 1.1, `fw=1.1`; oo-2 issue 36; ooe-6502 issue 79): CONFIG bit 3 on bitmap 256
 *   shows its I8 surface 320 across, doubled to 640 x 480, centred both ways as bitmap 256 is (the whole 640 at
 *   640 x 480; x 80-719, y 60-539 at 800 x 600); the surface at least 320 x 240, else SURFBAD. Scrolls, wrap,
 *   palette, transparency and sprites as bitmap 256's. Firmware 1.0 ignores the bit there, as every other type does
 *   (the tile layer's TILE16); DP_FWVER reads 1.1 and DP_FEATURES's byte 2 has F_WIDE256 only with 1.1.
 * - **SCOLS** (firmware 1.2, `fw=1.2`; oo-2 issue 42; ooe-6502 issue 185; hw/design.md, "Scaled columns"): a list of
 *   16-byte entries read from card memory, each a post of W columns, H rows at (X, Y) in a view of the destination
 *   (an I8 surface), row r showing the texture's byte TEX + floor((N r + N - 1) / H), only the rows
 *   floor(T0 H / N) to floor(T1 H / N) - 1, each pixel inside the view and the surface; KEY leaves a texel equal to
 *   the key out, CMAP looks it up in a colormap. In list order. Refused with nothing drawn (E_FORMAT, E_HANDLE,
 *   E_RANGE, E_PARAM); an entry past the texture's end, or with T0 over T1 or T1 over N, skipped; the reply the
 *   entries drawn and skipped. Firmware 1.0 and 1.1: E_UNKNOWN. DP_FEATURES byte 3 bit 0 says so.
 * - **Card memory** (`mem=`; oo-2 issue 39): 8 MB, DP_MEMSIZE 128, or 32 MB, 512. The aperture's run is its first
 *   512 KB either way.
 * - **BANK surfaces** (firmware 1.1; oo-2 issue 36): MEM_ALLOC's and SURF_ALLOC's flags bit 2 (DpCard's MA_BANK,
 *   Identity::bank) makes the handle mappable and holds it only at a 64 KB boundary of the aperture's run: allocated
 *   there if a bank's start has room, moved to one by MEM_HOST, E_APERTURE if none has. F_BANK says so. Firmware
 *   1.0 ignores the bit, as before.
 *
 * - **The text cursor** (oo-2 issue 23; ooe-6502 issue 40; hw/design.md, "The text cursor"): drawn by
 *   draw_text() into the pixels of the text layer CURCTL's LAYER names, on the cell at column CURX, row CURY of
 *   its map, so it moves with the scrolls, is cut where its cell is, and isn't drawn for a cell outside the layer
 *   or on a layer that shows nothing. Its lines are CURTOP to CURBOT of the cell, those of CELLH or more not
 *   drawn; each pixel the cell's other colour (PALOFS and the attribute blink as the cell shows them) or, with
 *   OWNCOL, CURCOL whole; a colour 0 is transparent. CURBLINK counts frames on a count of its own: shown for
 *   CURBLINK frames, hidden for as many; a write to CURCTL (any byte) or CURX or CURY (the high byte, which takes
 *   the value) starts it again, shown, from the frame whose vertical blank takes the write.
 * - **The mouse pointer** (oo-2 issue 29; ooe-6502 issue 45; hw/design.md, "The mouse pointer"): drawn over
 *   each finished line, after the layers, the sprites, the border and a splash, at (PTRX - the hotspot,
 *   PTRY - the hotspot), clipped at every edge; not a sprite (no count, no collisions). PTRIMG 0 is the card's
 *   arrow (8 x 16, black $000 and white $FFF, its hotspot 0, 0; PTRHOTX and PTRHOTY ignored). A loaded shape is an
 *   I8, I4 (PTRPAL x 16 + the pixel) or RGB444 surface of 1-64 each way, read whole at each vertical blank, 0 (bit
 *   15 on RGB444) clear, its palette colours as the line shows them; any other PTRIMG shows the arrow, and sets
 *   SURFBAD while the pointer is shown with the display on. None with the display off or in Apple II mode.
 *   Every register is kept across a screen mode change.
 *
 * Time: the VGA timing as the OO-1's card keeps it (video_card.h) at entry 0: 800 dot clocks a line at 25.175 MHz,
 * 525 lines (1,056 at 40 MHz, 628 lines at 800 x 600), each line drawn as its visible pixels end, from card memory
 * and the registers as they are then, the vertical blank and its latch at the start of line HEIGHT, the line
 * interrupt at the start of LINE. The draw engine's speed isn't modelled: a draw command takes no card time.
 *
 * Apple II modes (0.2.0; oo-2's hw/design.md, "Apple II modes", the OO-1's carried): while the north bridge is in
 * Apple IIe mode (AMODE, Oo2Bridge::apple(); attach_apple()), the card draws the IIe's display instead of its own
 * (raster::draw_apple(), the OO-1's card's drawing, shared): 40- and 80-column text, lo-res, hi-res, double lo-res,
 * double hi-res and mixed mode, from banks $00 and $01 as the RAM holds them (the emulator's snoop: the card's copy
 * of the video pages is the RAM itself, so it survives every /RESET) and the bridge's switches, 560 x 384 centred.
 * Its registers, protocol and aperture are out of the CPU's sight then (the bridge routes nothing there).
 *
 * - **APPLE_CHARS ($70):** +0-3 the length, 2,048-8,192 (else E_PARAM); a transfer to the card opens for the IIe's
 *   character set, into the card's own memory (not card memory, not a handle: FREEALL leaves it, /RESET keeps it,
 *   FWRESTART and power-on empty it). Taken when every byte came; an aborted transfer leaves the set it had. The
 *   card draws text from its first 2 KB: 8 bytes a code, bit 0 the leftmost of 7 dots, a dot lit where its bit is
 *   0. With no set since power-on, text shows no dots (the card's own font is an open point).
 */

#include <array>
#include <cstdint>
#include <vector>

#include "dp_card.h"
#include "timebase.h"
#include "video_raster.h"

namespace ooe::emu
{
    class Oo2Bridge;

    class DpVideo : public DpCard
    {
    public:
        static constexpr uint8_t ID = 0x93; ///< module 9, revision 3: the OO-2's register model
        static constexpr uint16_t DEVICE = 0x0093;
        static constexpr uint32_t APERTURE = 0xF00000, APERTURE_SIZE = 0x80000; ///< VIDEO_APERTURE, 512 KB

        /// Entry 0, 640 x 480, /RESET's mode: its size, timing and dot clock (a crystal of its own).
        static constexpr unsigned WIDTH = raster::WIDTH, HEIGHT = raster::HEIGHT;
        static constexpr unsigned LINE_CLOCKS = 800, LINES = 525;
        static constexpr uint32_t PIXEL_HZ = 25'175'000;
        static constexpr timebase::ClockDomain DOT = *timebase::ClockDomain::rational({PIXEL_HZ, 1});

        /// A screen mode: an entry of the card's list (hw/design.md, "A mode's entry").
        struct Mode
        {
            uint16_t width, height;
            uint16_t refresh; ///< frames a second, in hundredths
            uint16_t htotal, vtotal;
            uint32_t pclk_khz;
            uint8_t flags;   ///< MF_HPOS, MF_VPOS
            uint8_t sprwrap; ///< the sprite wrap is 2 to this power
            uint8_t direct, sprites, sprdirect;
            uint16_t fetches;
            timebase::ClockDomain dot; ///< its dot clock
            /// MODEINFO's 32 bytes.
            std::array<uint8_t, 32> info() const;
        };
        static constexpr uint8_t MF_HPOS = 0x01, MF_VPOS = 0x02; ///< a mode's FLAGS: the syncs positive
        static constexpr size_t MODE_COUNT = 2;
        /// The card's list: 640 x 480 (entry 0) and VESA's 800 x 600 at 60 Hz.
        static const std::array<Mode, MODE_COUNT> &modes();

        /// Its own registers (backplane.inc's VIDEO_ offsets).
        enum Reg : uint8_t
        {
            CTRL = 0x00,
            BORDER = 0x01,
            IEN = 0x04,
            ISR = 0x05,
            LINE = 0x06,
            STATUS = 0x08,
            SPLASH = 0x09,
            PAL = 0x0A,
            SPRTAB = 0x0C,
            SPRCTL = 0x0E,
            VMODE = 0x0F,
            LAYER0 = 0x10,
            LAYER1 = 0x20,
            PTRCTL = 0x30,  ///< the mouse pointer (oo-2 issue 29): bit 0 SHOW; latched, as all of the pointer's
            PTRPAL = 0x31,  ///< an I4 shape's palette offset, bits 3-0
            PTRX = 0x32,    ///< 16 bits: the hotspot's X on the screen, in the mode's pixels
            PTRY = 0x34,    ///< 16 bits: its Y
            PTRHOTX = 0x36, ///< the hotspot in the loaded shape: X
            PTRHOTY = 0x37, ///< Y
            PTRIMG = 0x38,  ///< 16 bits: the loaded shape's handle; 0 the card's default arrow
            SPRIMG = 0x40,
            SPLASHSRC = 0x42,
            APBASE = 0x44,
            SCREEN = 0x46,   ///< 16 bits: the screen mode, an index into the list; latched
            MODES = 0x48,    ///< 16 bits, read: the entries in the list
            MODESEL = 0x4A,  ///< 16 bits: the entry MODEINFO shows
            MODEINFO = 0x50, ///< 32 bytes, read: the entry MODESEL names
            CURCTL = 0x70,   ///< the text cursor (oo-2 issue 23): bit 0 SHOW, 1 LAYER, 2 OWNCOL; latched, as all
                             ///< of the cursor's
            CURBLINK = 0x71, ///< 0 steady; 1-255 the blink's half-period in frames
            CURTOP = 0x72,   ///< the first of its lines in the cell
            CURBOT = 0x73,   ///< the last
            CURX = 0x74,     ///< 16 bits: its column
            CURY = 0x76,     ///< 16 bits: its row
            CURCOL = 0x78,   ///< its colour with OWNCOL, a palette index
            ID_REG = 0x7F,
        };
        /// A layer's registers, from LAYER0 or LAYER1.
        enum LayerReg : uint8_t
        {
            CONFIG = 0x0,
            MAP = 0x1,
            TILE = 0x3,
            HSCROLL = 0x5,
            VSCROLL = 0x7,
            PALOFS = 0x9,
            CELLW = 0xA, ///< text: the cell's width, 4-16 (0: 8), latched
            CELLH = 0xB, ///< text: the cell's height, 4-32 (0: 16), latched
            COLS = 0xC,  ///< text: the columns' low byte (with COLSHI 1-65,535; 0: as many as fit), latched
            ROWS = 0xD,  ///< text: the rows' low byte (with ROWSHI 1-65,535; 0: as many as fit), latched
            COLSHI = 0xE, ///< text: the columns' high byte, latched
            ROWSHI = 0xF, ///< text: the rows' high byte, latched
        };
        static constexpr uint8_t DISPLAY = 0x01, LAYER0_ON = 0x02, LAYER1_ON = 0x04, SPRITES_ON = 0x08; ///< CTRL
        static constexpr uint8_t IRQ_VBLANK = 0x01, IRQ_LINE = 0x02, IRQ_COLLIDE = 0x04;               ///< IEN, ISR
        static constexpr uint8_t ST_VBLANK = 0x80, ST_SURFBAD = 0x40;                                  ///< STATUS
        static constexpr uint8_t SPLASH_ON = 0x01, SPR_FULL = 0x01;
        static constexpr uint8_t CUR_SHOW = 0x01, CUR_L1 = 0x02, CUR_OWNCOL = 0x04; ///< CURCTL
        static constexpr uint8_t PTR_SHOW = 0x01;                                   ///< PTRCTL
        /// The pointer's largest loaded shape, each way; the default arrow's size.
        static constexpr unsigned PTR_MAX = 64, ARROW_W = 8, ARROW_H = 16;
        static constexpr uint8_t TEXT80 = 0, TEXT40 = 1, TILE_T = 2, BITMAP256 = 3, BITMAP512 = 4, MONO = 5,
                                 BITMAP640 = 6, DIRECT640 = 7; ///< CONFIG's TYPE
        /// The surface formats (VIDEO_FMT_).
        static constexpr uint8_t FMT_I1 = 1, FMT_I4 = 2, FMT_I8 = 3, FMT_RGB444 = 4;
        /// The class's commands, flags, error and features.
        static constexpr uint8_t SURF_ALLOC = 0x20, SURF_INFO = 0x21, RECT_WRITE = 0x30, RECT_READ = 0x31,
                                 FILL = 0x40, COPY = 0x41, BLIT = 0x42, DRAWLINE = 0x43, DRAWTEXT = 0x44,
                                 SCOLS = 0x45, VSYNC = 0x50, APPLE_CHARS = 0x70;
        static constexpr uint8_t SC_KEY = 0x01, SC_CMAP = 0x02; ///< SCOLS's flags
        /// SCOLS's entry: its fields' offsets and its size (VIDEO_SC_).
        static constexpr unsigned SC_X = 0, SC_W = 2, SC_H = 4, SC_Y = 6, SC_TEX = 8, SC_T0 = 12, SC_T1 = 14,
                                  SC_SIZE = 16;
        static constexpr uint8_t BL_AND = 0x01, BL_OR = 0x02, BL_XOR = 0x03, BL_KEY = 0x04, BL_EXPAND = 0x08;
        static constexpr uint8_t TX_TRANSP = 0x01, TX_WIDTH = 0xF8; ///< DRAWTEXT's flags: bits 7-3 the width
        static constexpr uint8_t T_MEMORY = 0x01, T_LINES = 0x02, T_DRAW = 0x04;
        static constexpr uint8_t E_FORMAT = 0x40;
        static constexpr uint8_t F_DRAW = 0x01, F_APPLE = 0x02, F_SNES = 0x04, F_MODES = 0x08, F_CURSOR = 0x10,
                                 F_POINTER = 0x20, F_WIDE256 = 0x40, F_BANK = 0x80; ///< DP_FEATURES byte 2
        static constexpr uint8_t F3_SCOLS = 0x01;                                   ///< DP_FEATURES byte 3
        /// The firmware (the machine line's `fw=`; hw/design.md, "The card's firmware versions"): 1.0, the kits
        /// oo2/0.1-0.14's (no `fw=`), or 1.1, bitmap 256's WIDE and BANK surfaces, F_WIDE256 and F_BANK (kits
        /// oo2/0.15-0.17, oo-2 issue 36), or 1.2, 1.1's with SCOLS, F3_SCOLS (kit oo2/0.18 on, oo-2 issue 42).
        enum Firmware : unsigned
        {
            FW_1_0,
            FW_1_1,
            FW_1_2,
        };

        /// `mem_mb` card memory, 8 MB (DP_MEMSIZE 128, the kits oo2/0.1-0.17's) or 32 (512; `mem=32`, kit oo2/0.18 on,
        /// oo-2 issue 39): memory and firmware are separate things.
        explicit DpVideo(Firmware fw = FW_1_0, unsigned mem_mb = 8);

        /// The pitch of a surface `width` wide in `format` (0 for a format that isn't one).
        static uint32_t pitch_of(unsigned width, uint8_t format);

        // ---- the screen ------------------------------------------------------------------------------------
        /// The last finished frame: frame_width() x frame_height() pixels (WIDTH x HEIGHT but in another screen
        /// mode), row by row, each R, G, B, A bytes in memory. The pointer and the size change at a vertical blank
        /// (the buffers swap): ask again each time.
        const uint32_t *frame() const { return front_.data(); }
        unsigned frame_width() const { return front_w_; }
        unsigned frame_height() const { return front_h_; }
        /// The screen mode the beam is drawing: an index into modes() (SCREEN as the last vertical blank took it).
        unsigned screen() const { return screen_; }
        const Mode &mode() const { return modes()[screen_]; }
        /// Frames finished since power-on.
        uint64_t frames() const { return frames_; }
        /// The line the beam is on, 0 to the mode's VTOTAL less 1 (its HEIGHT on: vertical blank).
        unsigned beam_line() const { return y_; }
        /// The splash's frame on the screen now, or -1 when the layers are.
        int splash_frame() const { return splash_live_ ? static_cast<int>(splash_frame_) : -1; }

        // ---- the aperture's side (DpAperture) -------------------------------------------------------------
        /// The byte at aperture offset `offset` (0-$7FFFF): card memory in the run, APBASE x 64 KB + offset.
        uint8_t aperture_peek(uint32_t offset) const;
        void aperture_write(uint32_t offset, uint8_t data);

        // ---- Apple II modes ---------------------------------------------------------------------------------
        /// Apple IIe mode's display: banks 0 and 1 (main and auxiliary, 128 KB as the RAM holds them), and the
        /// north bridge whose mode (AMODE) and switches say what to draw. Not owned.
        void attach_apple(const uint8_t *banks01, const Oo2Bridge *bridge)
        {
            apple_ram_ = banks01;
            bridge_ = bridge;
        }
        /// AMODE: the bridge is in Apple IIe mode, and the card draws the IIe's display.
        bool apple_mode() const;
        /// The character set APPLE_CHARS last brought (empty: none since power-on or FWRESTART).
        const std::vector<uint8_t> &apple_chars() const { return chars_; }

    protected:
        // DpCard's hooks
        uint8_t own_peek(uint32_t offset) const override;
        void own_write(uint32_t offset, uint8_t data) override;
        bool own_irq() const override { return (isr_ & ien_ & 0x07) != 0; }
        Outcome class_command(const Command &c, Reply &r) override;
        int class_args(uint8_t op) const override;
        unsigned class_results(uint8_t op) const override;
        bool class_opens(uint8_t op) const override
        {
            return op == RECT_WRITE || op == RECT_READ || op == APPLE_CHARS;
        }
        void class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more) override;
        void class_names(const Command &c, std::vector<uint16_t> &out) const override;
        void class_reset() override;
        void class_stop() override;
        void class_empty() override;
        uint32_t class_selftest(uint32_t asked) override { return asked & (T_MEMORY | T_LINES | T_DRAW); }
        bool class_holds(uint32_t addr, uint32_t size) const override;
        void class_advance(Tick t) override;
        Tick class_next_event() const override { return event_; }

    private:
        /// A layer's registers as written.
        struct Layer
        {
            uint8_t config{0};
            uint16_t map{0}, tile{0};
            uint16_t hscroll{0}, vscroll{0};
            uint8_t palofs{0};
            std::array<uint8_t, 6> cells{}; ///< CELLW, CELLH, COLS, ROWS, COLSHI, ROWSHI as written
        };
        /// A handle as the last vertical blank looked it up: what the display reads until the next.
        struct Latched
        {
            uint16_t name{0};
            bool exists{false};
            uint32_t addr{0}, size{0};
            uint16_t width{0}, height{0};
            uint8_t format{0};
            uint32_t pitch{0};
        };
        /// What the display shows of a latched handle: its card address and bytes, if it is fit for the use.
        Latched latch(uint16_t name) const;

        // the commands
        uint8_t surface(uint16_t h, Handle *&out);
        Outcome surf_alloc(const Command &c, Reply &r);
        Outcome surf_info(const Command &c, Reply &r);
        Outcome rect(const Command &c, Reply &r);
        Outcome fill(const Command &c, Reply &r);
        Outcome copy(const Command &c, Reply &r);
        Outcome drawline(const Command &c, Reply &r);
        Outcome drawtext(const Command &c, Reply &r);
        Outcome scols(const Command &c, Reply &r);
        Outcome vsync(Reply &r);
        uint32_t get(const Handle &h, uint32_t x, uint32_t y) const;
        void put(const Handle &h, uint32_t x, uint32_t y, uint32_t v);
        void put_clipped(const Handle &h, int32_t x, int32_t y, uint32_t v);

        // the display
        /// What a layer shows: its handles fit (OK), one of them named none (NONE), or one not fit (BAD).
        static constexpr uint8_t SHOW_OK = 0, SHOW_NONE = 1, SHOW_BAD = 2;
        /// Layer `n`'s view for the drawing, and whether what it names is fit to show.
        uint8_t layer_view(unsigned n, raster::LayerView &v) const;
        bool palette_ok() const { return pal_.exists && pal_.size >= 512; }
        bool sprites_ok() const { return sprtab_.exists && sprtab_.size >= 512 && sprimg_.exists; }
        void latch_all();
        /// Pixel clocks up to `to_dots`: draw each line as it ends, start each one. @return true if a vertical
        /// blank changed the screen mode, the beam rebased on the new dot clock, before it got there
        bool advance(uint64_t to_dots);
        /// The start of line `y`. @return true if it changed the screen mode (the vertical blank's latch)
        bool start_line(unsigned y);
        /// The beam into mode `n`: its dot clock from now (the dot count rebased), at its line HEIGHT.
        void enter_mode(unsigned n);
        void draw_line(unsigned y);
        /// The pointer over line `y` of the screen, `width` pixels at `out`, if it is shown.
        void draw_pointer(unsigned y, uint32_t *out, unsigned width) const;
        /// The vertical blank's pointer: its registers taken, its shape read (the default arrow for PTRIMG 0 or
        /// a shape it can't show). @return true if PTRIMG names a shape it can't show
        bool latch_pointer();
        /// The cursor for layer `n` this frame, as draw_text() takes it.
        raster::TextCursor cursor_for(unsigned n) const;
        void splash_vblank();
        void plan();
        void stop_splash();

        // the registers
        uint8_t ctrl_{0}, border_{0}, ien_{0}, isr_{0}, splash_{0}, sprctl_{0};
        uint16_t match_line_{0};
        uint16_t screen_reg_{0}, modesel_{0}; ///< SCREEN as written (latched into screen_), MODESEL
        unsigned screen_{0};                  ///< the mode the beam is drawing
        uint16_t pal_reg_{0}, sprtab_reg_{0}, sprimg_reg_{0}, splashsrc_reg_{0};
        std::array<Layer, 2> layers_{};
        std::array<uint8_t, 0x80> low_{}; ///< a 16-bit register's low byte, until its high byte comes
        /// The text cursor's registers (CURCTL to CURCOL).
        struct Cursor
        {
            uint8_t ctl{0}, blink{0}, top{0}, bottom{0};
            uint16_t x{0}, y{0};
            uint8_t colour{0};
        };
        /// The mouse pointer's registers (PTRCTL to PTRIMG).
        struct Pointer
        {
            uint8_t ctl{0}, pal{0};
            uint16_t x{0}, y{0};
            uint8_t hot_x{0}, hot_y{0};
            uint16_t img{0};
        };
        Cursor cursor_{};
        bool cursor_moved_{false}; ///< CURCTL, CURX or CURY written since the last vertical blank: the blink restarts
        Pointer pointer_{};
        // what the last vertical blank latched
        Latched pal_, sprtab_, sprimg_;
        std::array<Latched, 2> map_{}, tile_{};
        std::array<uint16_t, 2> live_hscroll_{}, live_vscroll_{};
        std::array<std::array<uint8_t, 6>, 2> live_cells_{}; ///< each layer's CELLW, CELLH, COLS, ROWS, the highs
        Cursor live_cursor_{};
        uint64_t cursor_frames_{0}; ///< the cursor's own blink count: frames since it last restarted
        Pointer live_pointer_{};
        /// The pointer's shape as the last vertical blank read it, row by row: 0 clear, 1-255 a palette entry,
        /// raster::DIRECT | 12 bits a colour of its own (an RGB444 shape's, the default arrow's black and white).
        std::array<uint16_t, PTR_MAX * PTR_MAX> shape_{};
        unsigned shape_w_{0}, shape_h_{0}, shape_hot_x_{0}, shape_hot_y_{0};
        bool surfbad_{false};
        uint8_t coll_{0}, frame_coll_{0};
        // the splash
        bool splash_live_{false};
        unsigned splash_frame_{0};
        Latched splash_src_;
        // VSYNC: one waits at the ring's head; the vertical blank lets it go
        bool vsync_wait_{false}, vsync_go_{false};
        const bool wide_fw_;  ///< firmware 1.1 on: bitmap 256's WIDE (oo-2 issue 36)
        const bool scols_fw_; ///< firmware 1.2 on: SCOLS (oo-2 issue 42)
        // the beam
        Tick from_{0};
        uint64_t dots_{0};
        Tick event_{0};
        unsigned x_{0}, y_{0};
        uint64_t frames_{0};
        std::vector<uint32_t> front_, back_;
        unsigned front_w_{WIDTH}, front_h_{HEIGHT};
        // Apple II modes
        const uint8_t *apple_ram_{nullptr};
        const Oo2Bridge *bridge_{nullptr};
        std::vector<uint8_t> chars_;    ///< the IIe's character set, the card's own memory
        std::vector<uint8_t> chars_in_; ///< APPLE_CHARS's transfer, taken into chars_ when every byte came
        static constexpr uint32_t APPLE_CHARS_MIN = 0x800, APPLE_CHARS_MAX = 0x2000;
    };

    /**
     * @brief The video card's aperture: 512 KB of physical memory at $F00000-$F7FFFF (VIDEO_APERTURE) that the
     * card answers, flat, from its run of card memory (DpVideo::aperture_peek()). The machine's `aperture` line
     * under an OO-2 north bridge, which routes it with one wait state on a read and none on a write; without its
     * card it reads $FF.
     */
    class DpAperture : public Device
    {
    public:
        void attach(DpVideo *card) { card_ = card; }
        DpVideo *card() const { return card_; }
        size_t size() const override { return DpVideo::APERTURE_SIZE; }
        uint8_t read(uint32_t offset) override { return peek(offset); }
        uint8_t peek(uint32_t offset) const override { return card_ ? card_->aperture_peek(offset) : 0xFF; }
        void write(uint32_t offset, uint8_t data) override
        {
            if (card_)
                card_->aperture_write(offset, data);
        }

    private:
        DpVideo *card_{nullptr};
    };
} // namespace ooe::emu
