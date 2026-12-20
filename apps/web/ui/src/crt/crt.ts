/**
 * The CRT: draws the terminal, or another scene, on the 640x480 canvas
 * inside the monitor's glass (the scanlines, vignette and glow are CSS
 * overlays, styles/crt.css).
 *
 * Text is drawn from a glyph atlas made once per phosphor colour (VT323,
 * whose 20 px glyphs are VGA's 8 pixels wide: a crisp core over a soft
 * halo), and only rows that changed are redrawn, so an idle screen costs
 * nothing per frame.
 *
 * Drawing is in VGA's 640x480, but the canvas holds a whole multiple of
 * that, at least as many pixels as the glass shows on this display
 * (resize()): the browser only ever scales the picture down, never blurs
 * it up, which on a 2x display it otherwise does by half again.
 *
 * Scenes are the monitor's input select. "text" is the serial terminal: on
 * the OO-2 an xterm (crt/terminal.ts), its cells in their 16 colours (on a
 * mono phosphor, as that phosphor's brightness), the box drawing and blocks
 * of code page 437 drawn as lines and fills so frames join, and any other
 * character past ASCII in the browser's font, squeezed to the cell.
 * "vga" is the video card: its frames (setVideo()), drawn pixel for pixel
 * at the canvas's scale (a frame of another size, the OO-2's 800x600,
 * scaled to fill the same glass, softened), in colour, or on a monochrome
 * phosphor as a mono
 * monitor shows them (brightness in the phosphor's colour). Without a card
 * it shows NO SIGNAL. "apple" is Apple II mode as an Apple monitor shows
 * it: the video card's frame cut to the IIe's 560x384 picture and filling
 * the screen, as the Apple's 280x192 filled a TV; NO SIGNAL while the
 * machine is not in Apple II mode (setApple()).
 */

import type { VideoFrame } from "../port/machine-port";
import { BOLD, COLS, DIM, HIDDEN, NORMAL, PALETTE, REVERSE, ROWS, UNDERLINE, bgOf, fgOf, flagsOf, type Terminal } from "./terminal";

export type Scene = "text" | "vga" | "apple";
export type Phosphor = "colour" | "p1" | "p3" | "p4";

export const PHOSPHORS: Record<Phosphor, { fg: string; rgb: [number, number, number] | null; halo: string }> = {
  colour: { fg: "#d6d6d6", rgb: null, halo: "#9bb7ff10" },
  p1: { fg: "#33ff66", rgb: [51, 255, 102], halo: "#33ff6614" },
  p3: { fg: "#ffb000", rgb: [255, 176, 0], halo: "#ffb00014" },
  p4: { fg: "#e8eef5", rgb: [232, 238, 245], halo: "#e8eef510" },
};

const W = 640;
const H = 480;
const CW = 8;
const CH = 16;
const FIRST = 0x20;
const GLYPHS = 0x7f - FIRST;
const BLINK_MS = 530;
const MAX_SCALE = 4;
/** Where the video card puts Apple II mode's 560x384 picture (hw/design.md). */
export const APPLE_PICTURE = { x: 40, y: 48, w: 560, h: 384 };

export class Crt {
  private readonly ctx: CanvasRenderingContext2D;
  private atlas: HTMLCanvasElement | null = null;
  private scene: Scene = "text";
  private phosphor: Phosphor = "p3";
  private powered = true;
  private full = true;
  private cursorOn = true;
  private cursorAt = { col: -1, row: -1 };
  private lastBlink = 0;
  private scrolls = -1;
  private apple = false;
  private readonly blinks: boolean;
  /** Canvas pixels per VGA pixel. */
  private k = 0;
  /** The video card's last frame as it came, and as this phosphor shows it. */
  private videoIn: Uint8ClampedArray | null = null;
  private videoDirty = false;
  private readonly videoCanvas: HTMLCanvasElement;
  /** The frame's size: VGA's 640x480, or the card's screen mode's (the OO-2's 800x600). */
  private videoImage: ImageData;

  constructor(
    private readonly canvas: HTMLCanvasElement,
    private readonly terminal: Terminal,
    options: { reducedMotion?: boolean } = {},
  ) {
    const ctx = canvas.getContext("2d");
    if (!ctx) throw new Error("no 2D canvas");
    this.ctx = ctx;
    this.blinks = !options.reducedMotion;
    this.videoCanvas = document.createElement("canvas");
    this.videoCanvas.width = W;
    this.videoCanvas.height = H;
    this.videoImage = new ImageData(W, H);
    this.resize(W, 1);
  }

  setScene(scene: Scene): void {
    this.scene = scene;
    this.full = true;
  }

  setPhosphor(phosphor: Phosphor): void {
    this.phosphor = phosphor;
    this.atlas = null;
    this.full = true;
    this.videoDirty = this.videoIn !== null;
  }

  /** A new frame from the video card (FrameState.video); kept until the next. */
  setVideo(frame: VideoFrame): void {
    if (frame.width !== this.videoImage.width || frame.height !== this.videoImage.height) {
      // A new screen mode: the frame's own size, scaled to the same glass (both are 4:3).
      this.videoCanvas.width = frame.width;
      this.videoCanvas.height = frame.height;
      this.videoImage = new ImageData(frame.width, frame.height);
      this.full = true;
    }
    this.videoIn = frame.pixels;
    this.videoDirty = true;
  }

  /** The video card's picture is gone (power off, or not watched): NO SIGNAL until a frame comes. */
  clearVideo(): void {
    this.videoIn = null;
    this.full = true;
  }

  /** The machine is in Apple II mode: the Apple II scene has a picture. */
  setApple(on: boolean): void {
    if (on !== this.apple) this.full = true;
    this.apple = on;
  }

  setPowered(on: boolean): void {
    if (on !== this.powered) this.full = true;
    this.powered = on;
  }

  /**
   * The canvas is shown `cssWidth` CSS pixels wide at `dpr` device pixels
   * each: hold enough pixels for that, a whole multiple of VGA's.
   */
  resize(cssWidth: number, dpr: number): void {
    const k = Math.min(MAX_SCALE, Math.max(1, Math.ceil((cssWidth * dpr) / W - 0.05)));
    if (k === this.k) return;
    this.k = k;
    this.canvas.width = W * k;
    this.canvas.height = H * k;
    this.canvas.dataset.scale = String(k);
    this.ctx.setTransform(k, 0, 0, k, 0, 0);
    this.atlas = null;
    this.full = true;
    // Resizing wiped the canvas: draw again now, not on the next animation
    // frame, which may be a while coming (a throttled or busy page).
    this.draw(performance.now());
  }

  /** Canvas pixels per VGA pixel (for tests). */
  get scale(): number {
    return this.k;
  }

  /** The fonts arrived: rebuild the glyphs. */
  fontsReady(): void {
    this.atlas = null;
    this.full = true;
  }

  get currentScene(): Scene {
    return this.scene;
  }

  /** Called every animation frame. */
  draw(now: number): void {
    const ctx = this.ctx;
    if (!this.powered) {
      if (this.full) {
        ctx.fillStyle = "#000";
        ctx.fillRect(0, 0, W, H);
        this.full = false;
      }
      return;
    }
    if (this.scene === "vga") {
      if (this.videoIn && (this.videoDirty || this.full)) this.drawVideo();
      else if (!this.videoIn && this.full) this.noSignal("no video card on this machine");
      this.full = false;
      return;
    }
    if (this.scene === "apple") {
      if (this.apple && this.videoIn && (this.videoDirty || this.full)) this.drawVideo(APPLE_PICTURE);
      else if ((!this.apple || !this.videoIn) && this.full)
        this.noSignal(this.apple ? "no video card on this machine" : "not in Apple II mode: insert a IIe ROM, then Start Apple IIe");
      this.full = false;
      return;
    }

    if (!this.atlas) {
      this.atlas = this.buildAtlas();
      this.full = true;
    }
    const rows = this.terminal.takeDirty();
    if (this.full || this.terminal.scrolls !== this.scrolls) {
      ctx.fillStyle = "#000";
      ctx.fillRect(0, 0, W, H);
      for (let r = 0; r < ROWS; ++r) this.drawRow(r);
      this.full = false;
      this.scrolls = this.terminal.scrolls;
      this.cursorAt = { col: -1, row: -1 };
    } else {
      for (const r of rows) this.drawRow(r);
    }

    if (this.blinks && now - this.lastBlink >= BLINK_MS) {
      this.cursorOn = !this.cursorOn;
      this.lastBlink = now;
    }
    const { col, row } = this.terminal;
    if (col !== this.cursorAt.col || row !== this.cursorAt.row) {
      if (this.cursorAt.row >= 0) this.drawRow(this.cursorAt.row); // rub out the old cursor
      this.cursorAt = { col, row };
    }
    this.drawCursor();
  }

  private drawRow(r: number): void {
    const ctx = this.ctx;
    const atlas = this.atlas!;
    ctx.fillStyle = "#000";
    ctx.fillRect(0, r * CH, W, CH);
    const { cells, attrs } = this.terminal;
    for (let c = 0; c < COLS; ++c) {
      const i = r * COLS + c;
      const ch = cells[i];
      const a = attrs[i];
      if (a === (NORMAL | (NORMAL << 8)) && ch < 0x7f) {
        if (ch > FIRST)
          ctx.drawImage(atlas, (ch - FIRST) * CW * this.k, 0, CW * this.k, CH * this.k, c * CW, r * CH, CW, CH);
        continue;
      }
      this.drawCell(ch, a, c * CW, r * CH);
    }
  }

  /** A colour index (0-15) as this phosphor shows it: itself in colour, else its brightness in the phosphor's. */
  private colour(i: number, alpha = 1): string {
    const [r, g, b] = PALETTE[i & 15];
    const rgb = PHOSPHORS[this.phosphor].rgb;
    if (!rgb) return `rgba(${r},${g},${b},${alpha})`;
    const l = (77 * r + 150 * g + 29 * b) / 256 / 255;
    return `rgba(${Math.round(rgb[0] * l)},${Math.round(rgb[1] * l)},${Math.round(rgb[2] * l)},${alpha})`;
  }

  /** A cell with colours or past ASCII (the xterm's). */
  private drawCell(ch: number, a: number, x: number, y: number): void {
    const ctx = this.ctx;
    const flags = flagsOf(a);
    let fg = fgOf(a);
    if (flags & BOLD && fg < 8) fg += 8;
    const alpha = flags & DIM ? 0.6 : 1;
    let fore = fg === NORMAL ? PHOSPHORS[this.phosphor].fg : this.colour(fg, alpha);
    let back = bgOf(a) === NORMAL ? null : this.colour(bgOf(a));
    if (flags & REVERSE) [fore, back] = [back ?? "#000", fore];
    if (back) {
      ctx.fillStyle = back;
      ctx.fillRect(x, y, CW, CH);
    }
    if (flags & HIDDEN) return;
    ctx.fillStyle = fore;
    if (flags & UNDERLINE) ctx.fillRect(x, y + 14, CW, 1);
    if (ch <= FIRST) return;
    if (ch < 0x7f && fore === PHOSPHORS[this.phosphor].fg) {
      ctx.drawImage(this.atlas!, (ch - FIRST) * CW * this.k, 0, CW * this.k, CH * this.k, x, y, CW, CH);
      return;
    }
    if (drawBox(ctx, ch, x, y)) return;
    ctx.save();
    ctx.font = "20px VT323, 'Courier New', monospace";
    ctx.textBaseline = "top";
    const glyph = String.fromCodePoint(ch);
    const wide = ctx.measureText(glyph).width;
    ctx.translate(x, y - 1);
    if (wide > CW) ctx.scale(CW / wide, 1);
    ctx.fillText(glyph, 0, 0);
    ctx.restore();
  }

  private drawCursor(): void {
    const { col, row } = this.cursorAt;
    if (col >= COLS || !this.terminal.cursorShown) return;
    const ctx = this.ctx;
    ctx.fillStyle = this.cursorOn || !this.blinks ? PHOSPHORS[this.phosphor].fg : "#000";
    ctx.fillRect(col * CW, row * CH + 13, CW, 2);
  }

  private buildAtlas(): HTMLCanvasElement {
    const atlas = document.createElement("canvas");
    atlas.width = GLYPHS * CW * this.k;
    atlas.height = CH * this.k;
    const g = atlas.getContext("2d")!;
    g.scale(this.k, this.k);
    const fg = PHOSPHORS[this.phosphor].fg;
    g.font = "20px VT323, 'Courier New', monospace";
    g.textBaseline = "top";
    g.fillStyle = fg;
    const sx = CW / (g.measureText("M").width || CW); // 1 for VT323; squeezes a fallback font
    const glyphs = () => {
      for (let i = 0; i < GLYPHS; ++i) {
        g.save();
        g.translate(i * CW, -1);
        g.scale(sx, 1);
        g.fillText(String.fromCharCode(FIRST + i), 0, 0);
        g.restore();
      }
    };
    // The phosphor's halo, soft and faint (shadowBlur is in canvas pixels)...
    g.shadowColor = fg;
    g.shadowBlur = 2.5 * this.k;
    g.globalAlpha = 0.55;
    glyphs();
    // ...then the beam itself, sharp.
    g.shadowBlur = 0;
    g.globalAlpha = 1;
    glyphs();
    return atlas;
  }

  /** The frame, through the phosphor: all of it scaled up by whole pixels, or a part of it filling the screen. */
  private drawVideo(
    part: { x: number; y: number; w: number; h: number } = { x: 0, y: 0, w: this.videoImage.width, h: this.videoImage.height },
  ): void {
    const src = this.videoIn!;
    const out = this.videoImage.data;
    const rgb = PHOSPHORS[this.phosphor].rgb;
    if (!rgb) out.set(src);
    else {
      for (let i = 0; i < out.length; i += 4) {
        const l = (77 * src[i] + 150 * src[i + 1] + 29 * src[i + 2]) >> 8; // luma, 0-255
        out[i] = (rgb[0] * l) >> 8;
        out[i + 1] = (rgb[1] * l) >> 8;
        out[i + 2] = (rgb[2] * l) >> 8;
        out[i + 3] = 255;
      }
    }
    this.videoCanvas.getContext("2d")!.putImageData(this.videoImage, 0, 0);
    const whole = part.w === W && part.h === H;
    this.ctx.imageSmoothingEnabled = !whole; // not whole pixels: soften, as the tube would
    this.ctx.drawImage(this.videoCanvas, part.x, part.y, part.w, part.h, 0, 0, W, H);
    this.videoDirty = false;
  }

  private noSignal(why: string): void {
    const ctx = this.ctx;
    const fg = PHOSPHORS[this.phosphor].fg;
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, W, H);
    ctx.fillStyle = fg;
    ctx.shadowColor = fg;
    ctx.shadowBlur = 6;
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.font = "48px VT323, 'Courier New', monospace";
    ctx.fillText("NO SIGNAL", W / 2, H / 2 - 16);
    ctx.shadowBlur = 0;
    ctx.font = "20px VT323, 'Courier New', monospace";
    ctx.fillText(why, W / 2, H / 2 + 28);
    ctx.textAlign = "start";
  }
}

/**
 * Code page 437's box drawing, as each arm from the cell's centre: up, right, down, left, 0 none, 1 single, 2 double.
 */
const BOX: Record<number, string> = {
  0x2500: "0101", 0x2502: "1010", 0x250c: "0110", 0x2510: "0011", 0x2514: "1100", 0x2518: "1001", 0x251c: "1110",
  0x2524: "1011", 0x252c: "0111", 0x2534: "1101", 0x253c: "1111", 0x2550: "0202", 0x2551: "2020", 0x2552: "0210",
  0x2553: "0120", 0x2554: "0220", 0x2555: "0012", 0x2556: "0021", 0x2557: "0022", 0x2558: "1200", 0x2559: "2100",
  0x255a: "2200", 0x255b: "1002", 0x255c: "2001", 0x255d: "2002", 0x255e: "1210", 0x255f: "2120", 0x2560: "2220",
  0x2561: "1012", 0x2562: "2021", 0x2563: "2022", 0x2564: "0212", 0x2565: "0121", 0x2566: "0222", 0x2567: "1202",
  0x2568: "2101", 0x2569: "2202", 0x256a: "1212", 0x256b: "2121", 0x256c: "2222",
};

/** A block or shade: its rectangle in the 8x16 cell and its opacity. */
const BLOCKS: Record<number, [number, number, number, number, number]> = {
  0x2588: [0, 0, 8, 16, 1], 0x2580: [0, 0, 8, 8, 1], 0x2584: [0, 8, 8, 8, 1], 0x258c: [0, 0, 4, 16, 1],
  0x2590: [4, 0, 4, 16, 1], 0x2591: [0, 0, 8, 16, 0.25], 0x2592: [0, 0, 8, 16, 0.5], 0x2593: [0, 0, 8, 16, 0.75],
  0x25a0: [1, 4, 6, 7, 1],
};

/** Draws a box-drawing character or a block in the fill style, so neighbours join; false for any other. */
function drawBox(ctx: CanvasRenderingContext2D, ch: number, x: number, y: number): boolean {
  const block = BLOCKS[ch];
  if (block) {
    const [bx, by, bw, bh, alpha] = block;
    ctx.save();
    ctx.globalAlpha = alpha;
    ctx.fillRect(x + bx, y + by, bw, bh);
    ctx.restore();
    return true;
  }
  const arms = BOX[ch];
  if (!arms) return false;
  const cx = x + CW / 2;
  const cy = y + CH / 2;
  const [up, right, down, left] = [...arms].map(Number);
  // Single: one line through the centre; double: two, 2 pixels either side.
  const vertical = (w: number, from: number, to: number) => {
    if (w === 1) ctx.fillRect(cx - 0.5, from, 1, to - from);
    if (w === 2) for (const dx of [-2, 2]) ctx.fillRect(cx + dx - 0.5, from, 1, to - from);
  };
  const horizontal = (w: number, from: number, to: number) => {
    if (w === 1) ctx.fillRect(from, cy - 0.5, to - from, 1);
    if (w === 2) for (const dy of [-2, 2]) ctx.fillRect(from, cy + dy - 0.5, to - from, 1);
  };
  const reachH = Math.max(left, right) === 2 ? 2.5 : 0.5; // a vertical arm meets a double horizontal's far line
  const reachV = Math.max(up, down) === 2 ? 2.5 : 0.5;
  vertical(up, y, cy + reachH);
  vertical(down, cy - reachH, y + CH);
  horizontal(left, x, cx + reachV);
  horizontal(right, cx - reachV, x + CW);
  return true;
}
