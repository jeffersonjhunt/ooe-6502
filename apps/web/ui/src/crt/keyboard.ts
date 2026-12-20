/**
 * Keys and pastes to the bytes a serial terminal sends. Enter is CR (the
 * Woz Monitor ends a line on CR), Backspace is BS, Escape ESC, Ctrl+letter
 * its control code. Characters go as the host makes them, its own Caps Lock
 * included: the page keeps no Caps Lock. Keys with Alt or the platform key are left to the
 * browser, so its shortcuts keep working; but a character AltGr makes (@ [ ]
 * on a German keyboard), or Option on the Mac, is typed. The paste chords
 * are the browser's too (isPaste), and F6 (Ctrl+F6 on Display) leaves the
 * screen (leavesScreen): Tab and Escape are the machine's.
 */

export interface KeyLike {
  key: string;
  code?: string;
  ctrlKey: boolean;
  altKey: boolean;
  metaKey: boolean;
  shiftKey?: boolean;
  getModifierState?(key: string): boolean;
}

const NAMED: Record<string, number> = { Enter: 0x0d, Backspace: 0x08, Escape: 0x1b, Tab: 0x09 };

/**
 * On the Mac, Cmd is the browser's and Option makes characters; Ctrl+V is no paste there. `navigator.platform` says
 * so in every browser today; where it is empty, Chromium's `userAgentData.platform` ("macOS").
 */
export const IS_MAC = isMac(typeof navigator !== "undefined" ? navigator : undefined);

/** Whether `nav` is a Mac's (or an iPad's or iPhone's, whose keyboards have the same Command and Option). */
export function isMac(nav: { platform?: string; userAgentData?: { platform?: string } } | undefined): boolean {
  return /mac|iphone|ipad|ipod/i.test(nav?.platform || nav?.userAgentData?.platform || "");
}

/** @returns the bytes to send, or null for a key the terminal does not take */
export function keyBytes(e: KeyLike, mac = IS_MAC): Uint8Array | null {
  const altGraph = e.getModifierState?.("AltGraph") ?? false; // Windows also sets Ctrl and Alt for it
  if (e.metaKey || (e.altKey && !altGraph && !mac)) return null;
  if (e.key in NAMED) return Uint8Array.of(NAMED[e.key]);
  if (e.key.length !== 1) return null;
  const c = e.key.charCodeAt(0);
  if (c >= 0x80) return null;
  if (e.ctrlKey && !altGraph) {
    const upper = e.key.toUpperCase().charCodeAt(0);
    return upper >= 0x40 && upper <= 0x5f ? Uint8Array.of(upper & 0x1f) : null;
  }
  return Uint8Array.of(c);
}

// A US keyboard's digits and punctuation, by KeyboardEvent.code: each without Shift and with it.
const US_CODES = [
  "Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9", "Digit0", "Minus", "Equal",
  "BracketLeft", "BracketRight", "Backslash", "Semicolon", "Quote", "Backquote", "Comma", "Period", "Slash",
];
const US_PLAIN = "1234567890-=[]\\;'`,./";
const US_SHIFTED = '!@#$%^&*()_+{}|:"~<>?';

/**
 * The key as it is without Shift, for when a Shift that is down isn't the
 * typist's (the left Shift held as a joystick's fire): a letter in lower
 * case, or upper case while Caps Lock is on, as it would come unshifted
 * (kept as it came where that case is more than one character, as `İ`
 * lowercases to two); a digit or punctuation what its key makes unshifted,
 * where the event is what Shift makes on that key on a US keyboard
 * (another layout's is left as it came: there is no knowing its unshifted
 * character).
 */
export function unshifted(e: KeyLike & { code: string }): KeyLike & { code: string; shiftKey: false } {
  let key = e.key;
  const lower = key.toLowerCase();
  const upper = key.toUpperCase();
  if (key.length === 1 && lower !== upper) {
    const plain = e.getModifierState?.("CapsLock") ? upper : lower;
    if (plain.length === 1) key = plain;
  } else {
    const i = US_CODES.indexOf(e.code);
    if (i >= 0 && US_SHIFTED[i] === key) key = US_PLAIN[i];
  }
  // Fields by name: a KeyboardEvent's are getters on its prototype, which a spread would miss.
  return {
    key,
    code: e.code,
    ctrlKey: e.ctrlKey,
    altKey: e.altKey,
    metaKey: e.metaKey,
    shiftKey: false,
    getModifierState: (m: string) => m !== "Shift" && (e.getModifierState?.(m) ?? false),
  };
}

/**
 * Ctrl+V, Ctrl+Shift+V or Shift+Insert: the browser's paste, so the page gets the text (Cmd+V on the Mac is anyway).
 * The V key's code only where the layout's letter isn't Latin (Russian): on Dvorak it is K, and Ctrl+K is the machine's.
 */
export function isPaste(e: KeyLike, mac = IS_MAC): boolean {
  if (e.altKey || e.metaKey) return false;
  if (e.key === "Insert") return !!e.shiftKey && !e.ctrlKey;
  const k = e.key.toLowerCase();
  return !mac && e.ctrlKey && (k === "v" || (e.code === "KeyV" && !/^[a-z]$/.test(k)));
}

/**
 * F6 takes the keyboard off the screen (1: to what comes after it, -1:
 * Shift+F6, before), as F6 moves between a browser's panes; Tab and Escape
 * are the machine's. On Display's VGA picture (`usb`: main.ts's onMouse) F6
 * is the machine's too: the USB keyboard's, GW-BASIC's soft key F6 (and
 * Shift+F6 its own), so there it is Ctrl+F6 (Ctrl+Shift+F6 back) that leaves,
 * or the key strip's Leave; Ctrl+F6 leaves on Terminal and in Apple II mode as
 * well, where F6 alone still does. Alt and the platform key are never it.
 */
export function leavesScreen(e: KeyLike, usb = false): -1 | 0 | 1 {
  if (e.key !== "F6" || e.altKey || e.metaKey || (usb && !e.ctrlKey)) return 0;
  return e.shiftKey ? -1 : 1;
}

/** Pasted text, as written: line ends become CR, other non-ASCII is dropped. */
export function pasteBytes(text: string): Uint8Array {
  const out: number[] = [];
  const s = text.replace(/\r\n?|\n/g, "\r");
  for (const ch of s) {
    const c = ch.charCodeAt(0);
    if (c === 0x0d || c === 0x09 || (c >= 0x20 && c < 0x7f)) out.push(c);
  }
  return Uint8Array.from(out);
}

/** The keys with an xterm sequence (ooe-6502 issue 64): ESC [ (or ESC O) and a letter, or ESC [ n ~. */
const XTERM: Record<string, { f: string; ss3?: boolean; cursor?: boolean } | { n: number }> = {
  ArrowUp: { f: "A", cursor: true },
  ArrowDown: { f: "B", cursor: true },
  ArrowRight: { f: "C", cursor: true },
  ArrowLeft: { f: "D", cursor: true },
  Home: { f: "H", cursor: true },
  End: { f: "F", cursor: true },
  Insert: { n: 2 },
  Delete: { n: 3 },
  PageUp: { n: 5 },
  PageDown: { n: 6 },
  F1: { f: "P", ss3: true },
  F2: { f: "Q", ss3: true },
  F3: { f: "R", ss3: true },
  F4: { f: "S", ss3: true },
  F5: { n: 15 },
  F6: { n: 17 },
  F7: { n: 18 },
  F8: { n: 19 },
  F9: { n: 20 },
  F10: { n: 21 },
  F11: { n: 23 },
  F12: { n: 24 },
};

const ascii = (s: string) => Uint8Array.from(s, (c) => c.charCodeAt(0));

/**
 * The xterm's bytes for a key (the OO-2's COM1 terminal, as the Mac app's SerialKeys.xterm): the arrows (ESC [ A, or
 * ESC O A in the cursor keys' application form, `appCursor`), Home and End, Insert, Delete, Page Up and Down (ESC [ 2
 * ~, 3 ~, 5 ~, 6 ~), F1-F4 (ESC O P-S) and F5-F12 (ESC [ 15 ~ to 24 ~), with xterm's modifier when one is held (m is
 * 1, and Shift 1, Alt 2, Ctrl 4: ESC [ 1 ; m A); Shift+Tab ESC [ Z; Alt (Option on a Mac) as Escape before the key,
 * the key's own letter (by its code where Option made another character). Otherwise keyBytes()'s.
 */
export function xtermKeyBytes(e: KeyLike, appCursor = false, mac = IS_MAC): Uint8Array | null {
  if (e.metaKey) return null;
  const altGraph = e.getModifierState?.("AltGraph") ?? false;
  const alt = e.altKey && !altGraph;
  const seq = XTERM[e.key];
  if (seq) {
    const m = 1 + (e.shiftKey ? 1 : 0) + (alt ? 2 : 0) + (e.ctrlKey ? 4 : 0);
    if ("n" in seq) return ascii(`\x1b[${seq.n}${m > 1 ? `;${m}` : ""}~`);
    if (m > 1) return ascii(`\x1b[1;${m}${seq.f}`);
    return ascii(`\x1b${seq.ss3 || (seq.cursor && appCursor) ? "O" : "["}${seq.f}`);
  }
  if (e.key === "Tab" && e.shiftKey) return ascii("\x1b[Z");
  if (!alt) return keyBytes(e, mac);
  // Alt: the key as it is without it, after Escape.
  let key = e.key;
  const letter = /^Key([A-Z])$/.exec(e.code ?? "");
  const digit = /^Digit([0-9])$/.exec(e.code ?? "");
  if (letter) key = e.shiftKey ? letter[1] : letter[1].toLowerCase();
  else if (digit) key = digit[1];
  // Fields by name: a KeyboardEvent's are getters on its prototype, which a spread would miss.
  const plain = keyBytes({ key, code: e.code, ctrlKey: e.ctrlKey, shiftKey: e.shiftKey, altKey: false, metaKey: false, getModifierState: () => false }, mac);
  return plain ? Uint8Array.of(0x1b, ...plain) : null;
}

/** A mouse event for xterm's reports: the button (0 left, 1 middle, 2 right; 64, 65 the wheel), at a cell from 0. */
export interface MouseReport {
  button: number;
  kind: "press" | "release" | "drag";
  col: number;
  row: number;
  shift?: boolean;
  alt?: boolean;
  ctrl?: boolean;
}

/**
 * The report for `e` under the terminal's modes (crt/terminal.ts `mouse`, `mouseSgr`), or null where they ask for
 * none: SGR's ESC [ < b ; x ; y M (m for a release), else ESC [ M and the bytes 32 + b, x, y (a release button 3).
 */
export function mouseBytes(e: MouseReport, tracking: 0 | 1000 | 1002, sgr: boolean): Uint8Array | null {
  if (tracking === 0 || (e.kind === "drag" && tracking !== 1002)) return null;
  if (e.kind === "release" && e.button >= 64) return null;
  let b = e.button + (e.shift ? 4 : 0) + (e.alt ? 8 : 0) + (e.ctrl ? 16 : 0) + (e.kind === "drag" ? 32 : 0);
  const x = e.col + 1;
  const y = e.row + 1;
  if (sgr) return ascii(`\x1b[<${b};${x};${y}${e.kind === "release" ? "m" : "M"}`);
  if (e.kind === "release") b = (b & ~3) | 3;
  if (x > 223 || y > 223) return null;
  return Uint8Array.of(0x1b, 0x5b, 0x4d, 32 + b, 32 + x, 32 + y);
}
