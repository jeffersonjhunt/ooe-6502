/**
 * The USB keyboard: browser key events as USB HID usage codes, for the USB
 * card (hw/design.md, "USB card registers"), which cooks them itself in its
 * own layout. KeyboardEvent.code names the physical key whatever the host's
 * layout, which is what a USB keyboard sends.
 *
 * Keys still held when the page loses focus are released, or the machine
 * would see them down for ever. Combinations with the Mac's Command key are
 * left to the browser (Cmd-R, Cmd-T...): the key-up for them can go missing.
 * But on a Mac (only: on Windows and Linux, Win+arrows and Alt+arrows are the
 * system's and the browser's), whose keyboard often has no Home, End, Page Up
 * or Page Down, the Command- and Option-arrows go to the machine as the Mac
 * app sends them (apps/mac/Kit/CommandKeys.swift): Cmd+Left Home, Cmd+Right
 * End, Cmd+Up Page Up, Cmd+Down Page Down, Option+Left Ctrl+Left and
 * Option+Right Ctrl+Right (a word left and right), with Shift carried
 * through the Cmd-arrows (Shift+Cmd+Left is Shift+Home). Option+Shift+Left
 * and Right are as before, Alt+Shift with the arrow, as on a PC keyboard
 * and as the Mac app sends them by default (EDIT's Compare copies a
 * difference across with them). Option+Up and Down, and a chord with Ctrl
 * or with both Cmd and Option, are as before too. Each is a whole press
 * (arrow()), as Cmd's key-ups can go missing.
 * Shift, Ctrl and Alt are kept in step with each event's own flags, so a
 * modifier event that never came (focus changes; some synthetic input)
 * cannot make the wrong character.
 *
 * Letters come out as the host makes them, its own Caps Lock included: the
 * page keeps no Caps Lock and never sends the Caps Lock key (the owner,
 * 2026-12-20, ooe-6502 issue 73). A letter goes with Shift when the host's
 * character is a capital and the card's own Caps Lock is off, or a small
 * letter and it is on (cardCaps: the OO-1's card and the OO-2's before
 * firmware 1.2 keep one, on from power-up; firmware 1.2 keeps none).
 */

import { IS_MAC } from "./keyboard";

const USAGES: Record<string, number> = {
  Enter: 0x28, Escape: 0x29, Backspace: 0x2a, Tab: 0x2b, Space: 0x2c, Minus: 0x2d, Equal: 0x2e,
  BracketLeft: 0x2f, BracketRight: 0x30, Backslash: 0x31, Semicolon: 0x33, Quote: 0x34, Backquote: 0x35,
  Comma: 0x36, Period: 0x37, Slash: 0x38, CapsLock: 0x39, PrintScreen: 0x46, ScrollLock: 0x47, Pause: 0x48,
  Insert: 0x49, Home: 0x4a, PageUp: 0x4b, Delete: 0x4c, End: 0x4d, PageDown: 0x4e, ArrowRight: 0x4f,
  ArrowLeft: 0x50, ArrowDown: 0x51, ArrowUp: 0x52, NumLock: 0x53, NumpadDivide: 0x54, NumpadMultiply: 0x55,
  NumpadSubtract: 0x56, NumpadAdd: 0x57, NumpadEnter: 0x58, NumpadDecimal: 0x63, IntlBackslash: 0x64,
  ContextMenu: 0x65, ControlLeft: 0xe0, ShiftLeft: 0xe1, AltLeft: 0xe2, MetaLeft: 0xe3, ControlRight: 0xe4,
  ShiftRight: 0xe5, AltRight: 0xe6, MetaRight: 0xe7,
};

/** The HID usage for a KeyboardEvent.code, or null for a key the card has no usage for. */
export function usageFor(code: string): number | null {
  let m = /^Key([A-Z])$/.exec(code);
  if (m) return 0x04 + m[1].charCodeAt(0) - 65;
  m = /^Digit([0-9])$/.exec(code);
  if (m) return m[1] === "0" ? 0x27 : 0x1e + Number(m[1]) - 1;
  m = /^Numpad([0-9])$/.exec(code);
  if (m) return m[1] === "0" ? 0x62 : 0x59 + Number(m[1]) - 1;
  m = /^F([0-9]{1,2})$/.exec(code);
  if (m && Number(m[1]) >= 1 && Number(m[1]) <= 12) return 0x3a + Number(m[1]) - 1;
  return USAGES[code] ?? null;
}

/**
 * A key sent for a Mac's Command- or Option-arrow: its HID usage, with Ctrl or not, and with Shift when the Mac's is
 * held.
 */
export interface ArrowPress {
  usage: number;
  control: boolean;
  shift: boolean;
}

/** Each arrow's key with Command (Home, End, Page Up, Page Down), and with Option (the arrow, with Ctrl) or none. */
const ARROWS: Record<string, { command: number; option?: number }> = {
  ArrowLeft: { command: 0x4a, option: 0x50 },
  ArrowRight: { command: 0x4d, option: 0x4f },
  ArrowUp: { command: 0x4b },
  ArrowDown: { command: 0x4e },
};

/**
 * The key a Mac's Command- or Option-arrow goes to the machine as, or null: the event is as before. Command or Option
 * must be held, not both, and not Ctrl; Shift is carried through with Command. Option with Shift is as before:
 * Alt+Shift with the arrow (the Mac app's default for it; the page has no settings). Only for a Mac: the caller asks
 * (UsbKeyboard's mac).
 */
export function arrowPress(e: Pick<KeyboardEvent, "code" | "shiftKey" | "ctrlKey" | "altKey" | "metaKey">): ArrowPress | null {
  const a = ARROWS[e.code];
  if (!a || e.ctrlKey || !!e.metaKey === !!e.altKey || (e.altKey && e.shiftKey)) return null;
  const usage = e.metaKey ? a.command : a.option;
  return usage === undefined ? null : { usage, control: !e.metaKey, shift: !!e.shiftKey };
}

const SHIFTED = '!@#$%^&*()_+{}|:"~<>?';
const UNSHIFTED = "1234567890-=[]\\;'`,./";
const SHIFT = 0xe1;
const CAPS_LOCK = 0x39;

/**
 * Text as a US keyboard types it (the card's own layout): each character's
 * key, with Shift where it needs it, so it comes out as written: a letter
 * with Shift when its case differs from the card's own Caps Lock
 * (`cardCaps`). Line ends (CR, LF or both) are Return; a character with no
 * key on it is left out.
 */
export function keysFor(text: string, cardCaps = false): { usage: number; shift: boolean }[] {
  const keys: { usage: number; shift: boolean }[] = [];
  for (const ch of text.replace(/\r\n?/g, "\n")) {
    const code = (c: string) => usageFor(/[a-z]/i.test(c) ? `Key${c.toUpperCase()}` : /[0-9]/.test(c) ? `Digit${c}` : PUNCTUATION[c] ?? "");
    if (ch === "\n") keys.push({ usage: 0x28, shift: false });
    else if (ch === "\t") keys.push({ usage: 0x2b, shift: false });
    else if (ch === " ") keys.push({ usage: 0x2c, shift: false });
    else if (SHIFTED.includes(ch)) keys.push({ usage: code(UNSHIFTED[SHIFTED.indexOf(ch)])!, shift: true });
    else {
      const usage = code(ch);
      const letter = /[a-z]/i.test(ch);
      if (usage !== null) keys.push({ usage, shift: letter && (ch !== ch.toLowerCase()) !== cardCaps });
    }
  }
  return keys;
}

const PUNCTUATION: Record<string, string> = {
  "-": "Minus", "=": "Equal", "[": "BracketLeft", "]": "BracketRight", "\\": "Backslash", ";": "Semicolon",
  "'": "Quote", "`": "Backquote", ",": "Comma", ".": "Period", "/": "Slash",
};

/** Type text on the USB keyboard, as written: each key pressed and let go, Shift around those that need it. */
export function typeText(text: string, send: (usage: number, down: boolean) => void, cardCaps = false): void {
  for (const { usage, shift } of keysFor(text, cardCaps)) {
    if (shift) send(SHIFT, true);
    send(usage, true);
    send(usage, false);
    if (shift) send(SHIFT, false);
  }
}

export class UsbKeyboard {
  private readonly held = new Set<number>();

  /**
   * @param send a key down or up, to the card
   * @param mac whether the Command- and Option-arrows are the machine's (arrowPress): on a Mac only
   * @param cardCaps the card's own Caps Lock now (the port's usbCapsLock()): off on firmware 1.2, which keeps none
   */
  constructor(
    private readonly send: (usage: number, down: boolean) => void,
    private readonly mac = IS_MAC,
    private readonly cardCaps: () => boolean = () => false,
  ) {}

  /** Press or release a modifier to match a flag: left if neither side is held. */
  private sync(on: boolean, left: number, right: number): void {
    const held = this.held.has(left) || this.held.has(right);
    if (on && !held) {
      this.held.add(left);
      this.send(left, true);
    } else if (!on && held) {
      for (const u of [left, right])
        if (this.held.delete(u)) this.send(u, false);
    }
  }

  /** @returns true if the event went to the machine (the page should not act on it too) */
  down(e: Pick<KeyboardEvent, "code" | "shiftKey" | "ctrlKey" | "altKey" | "metaKey"> & { key?: string; getModifierState?(key: string): boolean }): boolean {
    const arrow = this.mac ? arrowPress(e) : null;
    if (arrow) return this.arrow(arrow);
    if (e.metaKey && e.code !== "MetaLeft" && e.code !== "MetaRight") return false; // the browser's shortcut
    const usage = usageFor(e.code);
    if (usage === null || usage === CAPS_LOCK) return false; // the host's Caps Lock is the host's: never sent
    if (usage < 0xe0) {
      // A letter: Shift if the host's character differs in case from the card's Caps Lock. The character is the
      // event's key where that is a letter (what the host made, its Shift and its own Caps Lock both in it), else
      // its Shift against its Caps Lock.
      const letter = usage >= 0x04 && usage <= 0x1d;
      const k = e.key ?? "";
      const capital = k.length === 1 && k.toLowerCase() !== k.toUpperCase()
        ? k !== k.toLowerCase()
        : !!e.shiftKey !== !!e.getModifierState?.("CapsLock");
      this.sync(letter ? capital !== this.cardCaps() : !!e.shiftKey, 0xe1, 0xe5);
      this.sync(!!e.ctrlKey, 0xe0, 0xe4);
      this.sync(!!e.altKey, 0xe2, 0xe6);
    }
    if (!this.held.has(usage)) {
      this.held.add(usage);
      this.send(usage, true);
    }
    return true; // auto-repeat is the card's job: repeats from the host are swallowed
  }

  up(e: Pick<KeyboardEvent, "code">): boolean {
    const usage = usageFor(e.code);
    if (usage === null || !this.held.has(usage)) return false;
    this.held.delete(usage);
    this.send(usage, false);
    return true;
  }

  /**
   * A Mac's Command- or Option-arrow sent as Home, End, Page Up, Page Down or Ctrl with an arrow (arrowPress), as a
   * whole press, in the Mac app's order (apps/mac/Kit/Keyboard.swift, arrow()). For Ctrl with an arrow, Ctrl goes down
   * first, before Alt is let go: the machine has had Alt since Option went down, and Alt let go with nothing between
   * is a tap, which D-Flat takes as F10 and opens its menu bar; with Ctrl down first the machine sees Alt+Ctrl, then
   * Ctrl. Then Alt and the GUI key are let go if the machine has them, and Ctrl (but for Ctrl with an arrow) and Shift
   * unless the press keeps it (then Shift goes down if it isn't), the key down and up, and Ctrl up. Shift stays down
   * with the Mac's, let go when its own key-up comes. Each host repeat is another press.
   * @returns true: it went to the machine
   */
  arrow(p: ArrowPress): boolean {
    if (p.control && !this.held.has(0xe0) && !this.held.has(0xe4)) {
      this.held.add(0xe0);
      this.send(0xe0, true);
    }
    const letGo = [0xe2, 0xe6, 0xe3, 0xe7, p.usage];
    if (!p.control) letGo.push(0xe0, 0xe4);
    if (!p.shift) letGo.push(0xe1, 0xe5);
    for (const u of letGo) if (this.held.delete(u)) this.send(u, false);
    if (p.shift) this.sync(true, 0xe1, 0xe5);
    this.send(p.usage, true);
    this.send(p.usage, false);
    if (p.control) for (const u of [0xe0, 0xe4]) if (this.held.delete(u)) this.send(u, false);
    return true;
  }

  /**
   * A key pressed and let go at once (the key strip's buttons, crt/key-strip.ts), with the modifiers a click had
   * (its own Shift, Ctrl and Alt flags) made to match first, as down() does: so Shift+click gives Shift and the key
   * even when the Shift's keydown went elsewhere. A modifier pressed here is let go after; one already held stays.
   * A key already held (on the real keyboard) is left as it is.
   */
  tap(usage: number, mods: { shiftKey?: boolean; ctrlKey?: boolean; altKey?: boolean }): void {
    const before = new Set(this.held);
    this.sync(!!mods.shiftKey, 0xe1, 0xe5);
    this.sync(!!mods.ctrlKey, 0xe0, 0xe4);
    this.sync(!!mods.altKey, 0xe2, 0xe6);
    if (!this.held.has(usage)) {
      this.send(usage, true);
      this.send(usage, false);
    }
    for (const u of [...this.held])
      if (!before.has(u)) {
        this.held.delete(u);
        this.send(u, false);
      }
  }

  /** Focus went elsewhere: let go of everything. */
  releaseAll(): void {
    for (const usage of this.held) this.send(usage, false);
    this.held.clear();
  }
}
