/**
 * The serial terminal's screen: an 80x30 grid of characters (8x16 cells
 * fill the 640x480 CRT, as VGA text does) fed with the machine's output.
 *
 * It reads COM1 one of two ways, `xterm` off or on (as the Mac app's
 * Kit/Terminal.swift does).
 *
 * Off (the OO-1's, and OODOS 1.x's). Control bytes as the native app's
 * terminal treats them: CR starts a new line, and an LF straight after a CR
 * is swallowed, so CR, LF and CRLF endings all give one new line; a lone LF
 * is a new line too. BS moves left. Bit 7 is dropped (the Woz Monitor and
 * the Apple-1 set it), and anything else below space, or DEL, is ignored.
 * Writing past column 80 wraps; a new line past row 30 scrolls.
 *
 * ANSI's cursor and erase controls, as OODOS sends them on the serial line
 * (its VT52 screen codes, oodos/sys/bios.s's TTYOUT): ESC [ n A, B, C, D
 * move the cursor n (1 if none) up, down, right, left, stopping at the
 * edges; ESC [ row ; col H (or f) moves to that row and column, from 1, past
 * the edge the last; ESC [ J and ESC [ K erase to the end of the screen and
 * of the line, 1 to their start, 2 all of it, the cursor staying. Any other
 * ESC [ sequence is dropped, to its final byte; an ESC not followed by [ is
 * ignored and the byte after it treated as ever (the Woz Monitor echoes ESC
 * before its backslash).
 *
 * On (the OO-2's: OODOS 2.14's full-screen programs on COM1, oodos issue
 * 159; ooe-6502 issue 64): an xterm as far as OODOS and its programs use
 * one, at the CRT's 80x30. UTF-8 and DEC's line drawing (ESC ( 0); CR to the
 * line's start, LF down a line and to its start; writing in the last column
 * waits there, so the bottom right cell is written without a scroll; the
 * cursor's moves, the erases, ICH DCH ECH IL DL SU SD and the scroll region;
 * SGR's 16 colours, bold, dim, underline, reverse; the cursor keys'
 * application form (?1), the cursor shown (?25), the mouse's reports (?1000,
 * ?1002, and their SGR form ?1006) and the second screen (?1049). It
 * answers the size (CSI 18 t), the cursor's place (CSI 6 n) and what it is
 * (CSI c: a VT220 without sixel's 4), into takeReplies(), for the page to
 * send back on COM1. OSC 0 and 2 set `title`; any other string (OSC, DCS, a
 * sixel image, APC, PM) is taken whole and dropped.
 *
 * The renderer redraws only what changed: `dirty` holds the rows touched
 * since takeDirty(); `scrolls` moves when every row must be redrawn.
 */

export const COLS = 80;
export const ROWS = 30;

const CR = 0x0d;
const LF = 0x0a;
const BS = 0x08;
const ESC = 0x1b;

/** A cell's colours and styles, packed: fg (0-15, NORMAL the screen's own), bg << 8, flags << 16. */
export const NORMAL = 0xff;
export const BOLD = 1;
export const DIM = 2;
export const UNDERLINE = 4;
export const REVERSE = 8;
export const HIDDEN = 16;
const PLAIN = NORMAL | (NORMAL << 8);
export const fgOf = (a: number) => a & 0xff;
export const bgOf = (a: number) => (a >> 8) & 0xff;
export const flagsOf = (a: number) => (a >> 16) & 0xff;

/** What a program has the mouse report: off, presses (1000), or presses and moves with a button held (1002). */
export type MouseTracking = 0 | 1000 | 1002;

/** DEC's special graphics for _ through ~. */
const DEC_GRAPHICS = [
  0x00a0, 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c,
  0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265,
  0x03c0, 0x2260, 0x00a3, 0x00b7,
];

/** The 16 colours as the PC's (VGA's) are, in ANSI's order. */
export const PALETTE: readonly (readonly [number, number, number])[] = [
  [0, 0, 0], [0xaa, 0, 0], [0, 0xaa, 0], [0xaa, 0x55, 0], [0, 0, 0xaa], [0xaa, 0, 0xaa], [0, 0xaa, 0xaa],
  [0xaa, 0xaa, 0xaa], [0x55, 0x55, 0x55], [0xff, 0x55, 0x55], [0x55, 0xff, 0x55], [0xff, 0xff, 0x55],
  [0x55, 0x55, 0xff], [0xff, 0x55, 0xff], [0x55, 0xff, 0xff], [0xff, 0xff, 0xff],
];

function nearest(r: number, g: number, b: number): number {
  let best = 0;
  let bestD = Infinity;
  PALETTE.forEach(([pr, pg, pb], i) => {
    const d = (pr - r) ** 2 + (pg - g) ** 2 + (pb - b) ** 2;
    if (d < bestD) [best, bestD] = [i, d];
  });
  return best;
}

function nearestIndex(i: number): number {
  if (i < 16) return Math.max(0, i);
  if (i >= 232) {
    const l = 8 + (Math.min(i, 255) - 232) * 10;
    return nearest(l, l, l);
  }
  const k = i - 16;
  const steps = [0, 95, 135, 175, 215, 255];
  return nearest(steps[Math.floor(k / 36)], steps[Math.floor(k / 6) % 6], steps[k % 6]);
}

type State = "ground" | "esc" | "csi" | "string" | "stringEsc" | "charset" | "skip";

export class Terminal {
  /** Each cell's character, as a Unicode code point. */
  cells = new Uint32Array(COLS * ROWS).fill(0x20);
  /** Each cell's colours and styles (fgOf, bgOf, flagsOf). */
  attrs = new Uint32Array(COLS * ROWS).fill(PLAIN);
  col = 0;
  row = 0;
  private afterCr = false;
  /** 0, 1 after ESC, 2 in an ESC [ sequence (its parameters in `params`). */
  private esc = 0;
  private params = "";
  private dirty = new Set<number>();
  /** Bumped on every scroll, so a renderer can redraw the whole screen. */
  scrolls = 0;

  /** The xterm's way (on) or the OO-1's (off): set by the page for its machine. */
  xterm = false;
  /** The second screen is shown (?1049). */
  alternate = false;
  cursorShown = true;
  /** The cursor keys' application form (?1). */
  appCursor = false;
  mouse: MouseTracking = 0;
  mouseSgr = false;
  /** The title a program gave (OSC 0 or 2). */
  title = "";

  private state: State = "ground";
  private stringKind = 0;
  private stringText = "";
  private utf8Left = 0;
  private utf8Code = 0;
  private attr = PLAIN;
  private lineDrawing = false;
  private wraps = true;
  private top = 0;
  private bottom = ROWS - 1;
  private saved = { row: 0, col: 0, attr: PLAIN, lineDrawing: false };
  private other = { cells: new Uint32Array(COLS * ROWS).fill(0x20), attrs: new Uint32Array(COLS * ROWS).fill(PLAIN) };
  private mainCursor = { row: 0, col: 0 };
  private replies: number[] = [];

  write(bytes: Uint8Array): void {
    if (this.xterm) for (const b of bytes) this.feed(b);
    else for (const raw of bytes) this.put(raw & 0x7f);
  }

  /** The terminal's answers since the last call, for COM1's input. */
  takeReplies(): Uint8Array {
    const r = Uint8Array.from(this.replies);
    this.replies = [];
    return r;
  }

  private put(c: number): void {
    if (this.esc === 1) {
      this.esc = 0;
      if (c === 0x5b) {
        this.esc = 2;
        this.params = "";
        return;
      }
    } else if (this.esc === 2) {
      if (c >= 0x40 && c <= 0x7e) {
        this.esc = 0;
        this.control(c, this.params);
      } else if (c >= 0x20) {
        this.params += String.fromCharCode(c);
      }
      return;
    }
    if (c === ESC) {
      this.esc = 1;
      this.afterCr = false;
      return;
    }
    if (c === LF && this.afterCr) {
      this.afterCr = false;
      return;
    }
    this.afterCr = c === CR;
    if (c === CR || c === LF) {
      this.newline();
      return;
    }
    if (c === BS) {
      if (this.col > 0) --this.col;
      this.touch(this.row);
      return;
    }
    if (c < 0x20 || c === 0x7f) return;
    if (this.col >= COLS) this.newline();
    this.cells[this.row * COLS + this.col] = c;
    ++this.col;
    this.touch(this.row);
  }

  /** An ESC [ sequence's final byte `f`, with its parameters (off). */
  private control(f: number, params: string): void {
    const n = params.split(";").map((p) => (/^\d+$/.test(p) ? Number(p) : 0));
    const count = Math.max(1, n[0] ?? 0);
    const col = Math.min(this.col, COLS - 1);
    switch (String.fromCharCode(f)) {
      case "A":
        this.moveTo(this.row - count, col);
        break;
      case "B":
        this.moveTo(this.row + count, col);
        break;
      case "C":
        this.moveTo(this.row, col + count);
        break;
      case "D":
        this.moveTo(this.row, col - count);
        break;
      case "H":
      case "f":
        this.moveTo(Math.max(1, n[0] ?? 0) - 1, Math.max(1, n[1] ?? 0) - 1);
        break;
      case "J":
        this.erase(n[0] ?? 0, this.row * COLS + col, 0, ROWS * COLS);
        break;
      case "K":
        this.erase(n[0] ?? 0, this.row * COLS + col, this.row * COLS, (this.row + 1) * COLS);
        break;
    }
  }

  private moveTo(row: number, col: number): void {
    this.touch(this.row);
    this.row = Math.min(Math.max(row, 0), ROWS - 1);
    this.col = Math.min(Math.max(col, 0), COLS - 1);
    this.touch(this.row);
  }

  /** Erase from the cursor `at` to `end` (mode 0), from `start` through it (1), or all of start-end (2). */
  private erase(mode: number, at: number, start: number, end: number): void {
    if (mode > (this.xterm ? 3 : 2)) return;
    const [from, to] = mode === 1 ? [start, at + 1] : mode >= 2 ? [start, end] : [at, end];
    this.cells.fill(0x20, from, to);
    this.attrs.fill(this.xterm ? this.blank() : PLAIN, from, to);
    for (let r = Math.floor(from / COLS); r <= Math.floor((to - 1) / COLS); ++r) this.touch(r);
  }

  private newline(): void {
    this.touch(this.row);
    this.col = 0;
    if (this.row < ROWS - 1) {
      ++this.row;
    } else {
      this.scrollUp(0, ROWS - 1, 1);
    }
    this.touch(this.row);
  }

  // --- on: the xterm -------------------------------------------------------------------------------------------

  private feed(b: number): void {
    switch (this.state) {
      case "ground":
        if (this.utf8Left > 0) {
          if ((b & 0xc0) === 0x80) {
            this.utf8Code = (this.utf8Code << 6) | (b & 0x3f);
            if (--this.utf8Left === 0) this.print(this.utf8Code < 0x80 || this.utf8Code > 0x10ffff ? 0xfffd : this.utf8Code);
            return;
          }
          this.utf8Left = 0;
          this.print(0xfffd);
        }
        if (b === ESC) this.state = "esc";
        else if (b < 0x20 || b === 0x7f) this.c0(b);
        else if (b < 0x80) this.print(b);
        else if ((b & 0xe0) === 0xc0) [this.utf8Code, this.utf8Left] = [b & 0x1f, 1];
        else if ((b & 0xf0) === 0xe0) [this.utf8Code, this.utf8Left] = [b & 0x0f, 2];
        else if ((b & 0xf8) === 0xf0) [this.utf8Code, this.utf8Left] = [b & 0x07, 3];
        else this.print(0xfffd);
        return;
      case "esc":
        this.state = "ground";
        this.escape(b);
        return;
      case "charset":
        this.state = "ground";
        this.lineDrawing = b === 0x30;
        return;
      case "skip":
        this.state = "ground";
        return;
      case "csi":
        if (b >= 0x40 && b <= 0x7e) {
          this.state = "ground";
          this.csi(b);
        } else if (b === ESC) this.state = "esc";
        else if (b >= 0x20 && this.params.length < 64) this.params += String.fromCharCode(b);
        return;
      case "string":
        if (b === ESC) this.state = "stringEsc";
        else if (b === 0x07 && this.stringKind === 0x5d) {
          this.state = "ground";
          this.endString();
        } else if (this.stringText.length < 256) this.stringText += String.fromCharCode(b);
        return;
      case "stringEsc":
        if (b === 0x5c) {
          this.state = "ground";
          this.endString();
        } else if (b !== ESC) this.state = "string";
        return;
    }
  }

  private c0(b: number): void {
    this.touch(this.row);
    if (b === CR) this.col = 0;
    else if (b === LF || b === 0x0b || b === 0x0c) {
      this.col = 0;
      this.lineFeed();
    } else if (b === BS) this.col = Math.max(0, Math.min(this.col, COLS - 1) - 1);
    else if (b === 0x09) this.col = Math.min(COLS - 1, (Math.floor(Math.min(this.col, COLS - 1) / 8) + 1) * 8);
    this.touch(this.row);
  }

  private escape(b: number): void {
    switch (String.fromCharCode(b)) {
      case "[":
        this.state = "csi";
        this.params = "";
        break;
      case "]":
      case "P":
      case "_":
      case "^":
      case "X":
        this.state = "string";
        this.stringKind = b;
        this.stringText = "";
        break;
      case "(":
        this.state = "charset";
        break;
      case ")":
      case "*":
      case "+":
      case "#":
      case " ":
        this.state = "skip";
        break;
      case "7":
        this.saveCursor();
        break;
      case "8":
        this.restoreCursor();
        break;
      case "D":
        this.lineFeed();
        break;
      case "E":
        this.col = 0;
        this.lineFeed();
        break;
      case "M":
        if (this.row === this.top) this.scrollDown(this.top, this.bottom, 1);
        else if (this.row > 0) this.moveTo(this.row - 1, this.col);
        break;
      case "c":
        this.clear();
        break;
    }
  }

  private endString(): void {
    if (this.stringKind === 0x5d) {
      const m = /^([02]);(.*)$/s.exec(this.stringText);
      if (m) this.title = new TextDecoder().decode(Uint8Array.from(m[2], (c) => c.charCodeAt(0))).slice(0, 64);
    }
    this.stringText = "";
  }

  private print(cp: number): void {
    if (this.lineDrawing && cp >= 0x5f && cp <= 0x7e) cp = DEC_GRAPHICS[cp - 0x5f];
    if (this.col >= COLS) {
      if (this.wraps) {
        this.col = 0;
        this.lineFeed();
      } else this.col = COLS - 1;
    }
    const i = this.row * COLS + this.col;
    this.cells[i] = cp;
    this.attrs[i] = this.attr;
    ++this.col;
    this.touch(this.row);
  }

  /** A blank's attributes: the current background, as xterm erases. */
  private blank(): number {
    return NORMAL | (bgOf(this.attr) << 8);
  }

  private lineFeed(): void {
    if (this.row === this.bottom) this.scrollUp(this.top, this.bottom, 1);
    else if (this.row < ROWS - 1) {
      this.touch(this.row);
      ++this.row;
      this.touch(this.row);
    }
  }

  /** Rows top-bottom up `n`, blank rows in at the bottom. */
  private scrollUp(top: number, bottom: number, n: number): void {
    n = Math.min(n, bottom - top + 1);
    if (n <= 0) return;
    const blank = this.xterm ? this.blank() : PLAIN;
    this.cells.copyWithin(top * COLS, (top + n) * COLS, (bottom + 1) * COLS);
    this.attrs.copyWithin(top * COLS, (top + n) * COLS, (bottom + 1) * COLS);
    this.cells.fill(0x20, (bottom + 1 - n) * COLS, (bottom + 1) * COLS);
    this.attrs.fill(blank, (bottom + 1 - n) * COLS, (bottom + 1) * COLS);
    this.all();
  }

  private scrollDown(top: number, bottom: number, n: number): void {
    n = Math.min(n, bottom - top + 1);
    if (n <= 0) return;
    this.cells.copyWithin((top + n) * COLS, top * COLS, (bottom + 1 - n) * COLS);
    this.attrs.copyWithin((top + n) * COLS, top * COLS, (bottom + 1 - n) * COLS);
    this.cells.fill(0x20, top * COLS, (top + n) * COLS);
    this.attrs.fill(this.blank(), top * COLS, (top + n) * COLS);
    this.all();
  }

  /** Every row to redraw. */
  private all(): void {
    ++this.scrolls;
    for (let r = 0; r < ROWS; ++r) this.dirty.add(r);
  }

  private saveCursor(): void {
    this.saved = { row: this.row, col: Math.min(this.col, COLS - 1), attr: this.attr, lineDrawing: this.lineDrawing };
  }

  private restoreCursor(): void {
    this.moveTo(this.saved.row, this.saved.col);
    this.attr = this.saved.attr;
    this.lineDrawing = this.saved.lineDrawing;
  }

  private reply(s: string): void {
    for (const ch of s) this.replies.push(ch.charCodeAt(0));
  }

  private csi(f: number): void {
    const p = this.params;
    const lead = p[0];
    if (/[\x20-\x2f]$/.test(p)) return; // CSI n SP q (the cursor's shape) and the like: the far end's own
    const isPrivate = lead === "?";
    const isOther = lead === ">" || lead === "=" || lead === "<";
    const n = (isPrivate || isOther ? p.slice(1) : p).split(";").map((s) => Number(/^\d*/.exec(s)![0] || 0));
    if (isPrivate) {
      if (f === 0x68 || f === 0x6c) for (const m of n) this.mode(m, f === 0x68);
      return;
    }
    if (isOther) return;
    const p0 = n[0] ?? 0;
    const count = Math.max(1, p0);
    const c = Math.min(this.col, COLS - 1);
    const row = this.row;
    const at = row * COLS;
    switch (String.fromCharCode(f)) {
      case "A":
        this.moveTo(Math.max(row - count, row >= this.top ? this.top : 0), c);
        break;
      case "B":
      case "e":
        this.moveTo(Math.min(row + count, row <= this.bottom ? this.bottom : ROWS - 1), c);
        break;
      case "C":
      case "a":
        this.moveTo(row, c + count);
        break;
      case "D":
        this.moveTo(row, c - count);
        break;
      case "E":
        this.moveTo(row + count, 0);
        break;
      case "F":
        this.moveTo(row - count, 0);
        break;
      case "G":
      case "`":
        this.moveTo(row, count - 1);
        break;
      case "d":
        this.moveTo(count - 1, c);
        break;
      case "H":
      case "f":
        this.moveTo(Math.max(1, p0) - 1, Math.max(1, n[1] ?? 0) - 1);
        break;
      case "J":
        this.erase(p0, at + c, 0, ROWS * COLS);
        break;
      case "K":
        this.erase(p0, at + c, at, at + COLS);
        break;
      case "X":
        this.cells.fill(0x20, at + c, at + Math.min(COLS, c + count));
        this.attrs.fill(this.blank(), at + c, at + Math.min(COLS, c + count));
        this.touch(row);
        break;
      case "@": {
        const k = Math.min(count, COLS - c);
        this.cells.copyWithin(at + c + k, at + c, at + COLS - k);
        this.attrs.copyWithin(at + c + k, at + c, at + COLS - k);
        this.cells.fill(0x20, at + c, at + c + k);
        this.attrs.fill(this.blank(), at + c, at + c + k);
        this.col = c;
        this.touch(row);
        break;
      }
      case "P": {
        const k = Math.min(count, COLS - c);
        this.cells.copyWithin(at + c, at + c + k, at + COLS);
        this.attrs.copyWithin(at + c, at + c + k, at + COLS);
        this.cells.fill(0x20, at + COLS - k, at + COLS);
        this.attrs.fill(this.blank(), at + COLS - k, at + COLS);
        this.col = c;
        this.touch(row);
        break;
      }
      case "L":
      case "M":
        if (row < this.top || row > this.bottom) break;
        if (f === 0x4c) this.scrollDown(row, this.bottom, count);
        else this.scrollUp(row, this.bottom, count);
        this.col = 0;
        break;
      case "S":
        this.scrollUp(this.top, this.bottom, count);
        break;
      case "T":
        this.scrollDown(this.top, this.bottom, count);
        break;
      case "m":
        this.sgr(n);
        break;
      case "r": {
        const t = Math.max(1, p0) - 1;
        const b = (n[1] && n[1] > 0 ? n[1] : ROWS) - 1;
        if (t < b && b < ROWS) {
          [this.top, this.bottom] = [t, b];
          this.moveTo(0, 0);
        }
        break;
      }
      case "s":
        this.saveCursor();
        break;
      case "u":
        this.restoreCursor();
        break;
      case "n":
        if (p0 === 6) this.reply(`\x1b[${row + 1};${c + 1}R`);
        else if (p0 === 5) this.reply("\x1b[0n");
        break;
      case "c":
        if (p0 === 0) this.reply("\x1b[?62;22c");
        break;
      case "t":
        if (p0 === 18) this.reply(`\x1b[8;${ROWS};${COLS}t`);
        break;
    }
  }

  private mode(m: number, on: boolean): void {
    if (m === 1) this.appCursor = on;
    else if (m === 7) this.wraps = on;
    else if (m === 25) {
      this.cursorShown = on;
      this.touch(this.row);
    } else if (m === 1000) this.mouse = on ? 1000 : 0;
    else if (m === 1002 || m === 1003) this.mouse = on ? 1002 : 0;
    else if (m === 1006) this.mouseSgr = on;
    else if (m === 1049 || m === 1047 || m === 47) this.second(on, m === 1049, m !== 47);
    else if (m === 1048) {
      if (on) this.saveCursor();
      else this.restoreCursor();
    }
  }

  /** The second screen on or off: the screens swap; 1049 saves the cursor and clears the second on the way in. */
  private second(on: boolean, saving: boolean, clearing: boolean): void {
    if (on === this.alternate) return;
    if (on && saving) this.saveCursor();
    if (on) this.mainCursor = { row: this.row, col: Math.min(this.col, COLS - 1) };
    [this.cells, this.other.cells] = [this.other.cells, this.cells];
    [this.attrs, this.other.attrs] = [this.other.attrs, this.attrs];
    this.alternate = on;
    if (on && clearing) {
      this.cells.fill(0x20);
      this.attrs.fill(PLAIN);
    }
    if (!on) {
      this.moveTo(this.mainCursor.row, this.mainCursor.col);
      if (saving) this.restoreCursor();
    }
    this.all();
  }

  private sgr(n: number[]): void {
    let fg = fgOf(this.attr);
    let bg = bgOf(this.attr);
    let flags = flagsOf(this.attr);
    for (let i = 0; i < n.length; ++i) {
      const v = n[i];
      if (v === 0) [fg, bg, flags] = [NORMAL, NORMAL, 0];
      else if (v === 1) flags |= BOLD;
      else if (v === 2) flags |= DIM;
      else if (v === 4) flags |= UNDERLINE;
      else if (v === 7) flags |= REVERSE;
      else if (v === 8) flags |= HIDDEN;
      else if (v === 21 || v === 22) flags &= ~(BOLD | DIM);
      else if (v === 24) flags &= ~UNDERLINE;
      else if (v === 27) flags &= ~REVERSE;
      else if (v === 28) flags &= ~HIDDEN;
      else if (v >= 30 && v <= 37) fg = v - 30;
      else if (v === 39) fg = NORMAL;
      else if (v >= 40 && v <= 47) bg = v - 40;
      else if (v === 49) bg = NORMAL;
      else if (v >= 90 && v <= 97) fg = v - 90 + 8;
      else if (v >= 100 && v <= 107) bg = v - 100 + 8;
      else if (v === 38 || v === 48) {
        let colour: number | undefined;
        if (n[i + 1] === 5 && i + 2 < n.length) {
          colour = nearestIndex(n[i + 2]);
          i += 2;
        } else if (n[i + 1] === 2 && i + 4 < n.length) {
          colour = nearest(n[i + 2], n[i + 3], n[i + 4]);
          i += 4;
        }
        if (colour !== undefined) {
          if (v === 38) fg = colour;
          else bg = colour;
        }
      }
    }
    this.attr = fg | (bg << 8) | (flags << 16);
  }

  // --- both ------------------------------------------------------------------------------------------------------

  private touch(row: number): void {
    this.dirty.add(row);
  }

  clear(): void {
    if (this.alternate) {
      [this.cells, this.other.cells] = [this.other.cells, this.cells];
      [this.attrs, this.other.attrs] = [this.other.attrs, this.attrs];
    }
    this.cells.fill(0x20);
    this.attrs.fill(PLAIN);
    this.col = 0;
    this.row = 0;
    this.afterCr = false;
    this.esc = 0;
    this.state = "ground";
    this.utf8Left = 0;
    this.attr = PLAIN;
    this.lineDrawing = false;
    this.wraps = true;
    [this.top, this.bottom] = [0, ROWS - 1];
    this.alternate = false;
    this.cursorShown = true;
    this.appCursor = false;
    this.mouse = 0;
    this.mouseSgr = false;
    this.title = "";
    this.replies = [];
    for (let r = 0; r < ROWS; ++r) this.dirty.add(r);
  }

  /** Rows changed since the last call. */
  takeDirty(): number[] {
    const rows = [...this.dirty];
    this.dirty.clear();
    return rows;
  }

  line(row: number): string {
    return String.fromCodePoint(...this.cells.subarray(row * COLS, (row + 1) * COLS)).replace(/ +$/, "");
  }

  /** The screen as text, trailing blank lines dropped. */
  text(): string {
    const lines: string[] = [];
    for (let r = 0; r < ROWS; ++r) lines.push(this.line(r));
    while (lines.length > 1 && lines[lines.length - 1] === "") lines.pop();
    return lines.join("\n");
  }
}
