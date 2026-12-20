import { expect, test } from "vitest";
import { isPaste, keyBytes, leavesScreen, mouseBytes, pasteBytes, unshifted, xtermKeyBytes } from "./keyboard";

type Mods = Partial<{ code: string; ctrlKey: boolean; altKey: boolean; metaKey: boolean; shiftKey: boolean; altGraph: boolean }>;
const key = (k: string, { altGraph = false, ...mods }: Mods = {}) => ({
  key: k,
  code: "",
  ctrlKey: false,
  altKey: false,
  metaKey: false,
  shiftKey: false,
  getModifierState: (m: string) => m === "AltGraph" && altGraph,
  ...mods,
});
const arr = (b: Uint8Array | null) => (b ? Array.from(b) : null);

test("Enter is CR, not LF: the Woz Monitor ends a line on CR", () => {
  expect(arr(keyBytes(key("Enter")))).toEqual([0x0d]);
});
test("Backspace, Escape and Tab", () => {
  expect(arr(keyBytes(key("Backspace")))).toEqual([0x08]);
  expect(arr(keyBytes(key("Escape")))).toEqual([0x1b]);
  expect(arr(keyBytes(key("Tab")))).toEqual([0x09]);
});
test("letters go as the host makes them: no CAPS of the page's own", () => {
  expect(arr(keyBytes(key("a")))).toEqual([0x61]);
  expect(arr(keyBytes(key("A", { shiftKey: true })))).toEqual([0x41]);
  expect(arr(keyBytes(key("A")))).toEqual([0x41]); // the host's Caps Lock made it a capital
  expect(arr(keyBytes(key(".")))).toEqual([0x2e]);
});
test("Ctrl+letter is its control code", () => {
  expect(arr(keyBytes(key("c", { ctrlKey: true })))).toEqual([0x03]);
  expect(arr(keyBytes(key("[", { ctrlKey: true })))).toEqual([0x1b]);
});
test("browser shortcuts, function keys and non-ASCII are not taken", () => {
  expect(keyBytes(key("v", { metaKey: true }))).toBeNull();
  expect(keyBytes(key("x", { altKey: true }), false)).toBeNull(); // Option+X on a Mac would be "≈"
  expect(keyBytes(key("F5"))).toBeNull();
  expect(keyBytes(key("ArrowUp"))).toBeNull();
  expect(keyBytes(key("é"))).toBeNull();
});
test("paste: line ends become CR, letters as written, the rest is dropped", () => {
  expect(arr(pasteBytes("C680\r\nff00.FF0F\nx é"))).toEqual(
    Array.from("C680\rff00.FF0F\rx", (c) => c.charCodeAt(0)),
  );
});

test("AltGr's characters are typed: @ [ ] \\ { } on a German or French layout", () => {
  // Windows reports AltGr as Ctrl+Alt as well; the character is what counts.
  expect(arr(keyBytes(key("@", { ctrlKey: true, altKey: true, altGraph: true }), false))).toEqual([0x40]);
  expect(arr(keyBytes(key("{", { altGraph: true }), false))).toEqual([0x7b]);
  expect(arr(keyBytes(key("\\", { ctrlKey: true, altKey: true, altGraph: true }), false))).toEqual([0x5c]);
  expect(keyBytes(key("€", { altGraph: true }), false)).toBeNull();
});
test("Option's characters are typed on the Mac; elsewhere Alt is the browser's", () => {
  expect(arr(keyBytes(key("@", { altKey: true }), true))).toEqual([0x40]); // Option+L, German Mac
  expect(arr(keyBytes(key("[", { altKey: true }), true))).toEqual([0x5b]); // Option+5
  expect(keyBytes(key("å", { altKey: true }), true)).toBeNull();
  expect(keyBytes(key("d", { altKey: true }), false)).toBeNull(); // Alt+D: the address bar
  expect(keyBytes(key("v", { metaKey: true, altKey: true }), true)).toBeNull();
});
test("paste chords are the browser's: Ctrl+V, Ctrl+Shift+V, Shift+Insert; Cmd+V on the Mac, where Ctrl+V is ^V", () => {
  expect(isPaste(key("v", { code: "KeyV", ctrlKey: true }), false)).toBe(true);
  expect(isPaste(key("V", { code: "KeyV", ctrlKey: true, shiftKey: true }), false)).toBe(true);
  expect(isPaste(key("м", { code: "KeyV", ctrlKey: true }), false)).toBe(true); // a Russian layout: the V key
  expect(isPaste(key("k", { code: "KeyV", ctrlKey: true }), false)).toBe(false); // Dvorak: Ctrl+K is the machine's
  expect(isPaste(key("v", { code: "Period", ctrlKey: true }), false)).toBe(true); // Dvorak's V
  expect(isPaste(key("Insert", { code: "Insert", shiftKey: true }), false)).toBe(true);
  expect(isPaste(key("Insert", { code: "Insert", shiftKey: true }), true)).toBe(true);
  expect(isPaste(key("v", { code: "KeyV", ctrlKey: true }), true)).toBe(false);
  expect(isPaste(key("v", { code: "KeyV" }), false)).toBe(false);
  expect(isPaste(key("c", { code: "KeyC", ctrlKey: true }), false)).toBe(false);
  expect(isPaste(key("Insert", { code: "Insert" }), false)).toBe(false);
  expect(isPaste(key("Insert", { code: "Insert", shiftKey: true, ctrlKey: true }), false)).toBe(false);
});
test("F6 leaves the screen, Shift+F6 back the other way; with Ctrl, Alt or Cmd it is not ours", () => {
  expect(leavesScreen(key("F6", { code: "F6" }))).toBe(1);
  expect(leavesScreen(key("F6", { code: "F6", shiftKey: true }))).toBe(-1);
  expect(leavesScreen(key("F6", { code: "F6", ctrlKey: true }))).toBe(1); // one chord for both screens
  expect(leavesScreen(key("F6", { code: "F6", ctrlKey: true, shiftKey: true }))).toBe(-1);
  expect(leavesScreen(key("F6", { code: "F6", altKey: true }))).toBe(0);
  expect(leavesScreen(key("Tab", { code: "Tab" }))).toBe(0);
  expect(leavesScreen(key("Escape", { code: "Escape" }))).toBe(0);
});
test("on Display F6 and Shift+F6 are the machine's (GW-BASIC's soft key): Ctrl+F6 leaves, Ctrl+Shift+F6 back", () => {
  expect(leavesScreen(key("F6", { code: "F6" }), true)).toBe(0);
  expect(leavesScreen(key("F6", { code: "F6", shiftKey: true }), true)).toBe(0);
  expect(leavesScreen(key("F6", { code: "F6", ctrlKey: true }), true)).toBe(1);
  expect(leavesScreen(key("F6", { code: "F6", ctrlKey: true, shiftKey: true }), true)).toBe(-1);
  expect(leavesScreen(key("F6", { code: "F6", ctrlKey: true, altKey: true }), true)).toBe(0);
  expect(leavesScreen(key("F5", { code: "F5", ctrlKey: true }), true)).toBe(0);
});

test("unshifted: letters lower, a US key's shifted character its own, another layout's left alone", () => {
  const u = (k: string, code: string) => unshifted(key(k, { code, shiftKey: true }));
  expect(u("Q", "KeyQ").key).toBe("q");
  expect(u("Ä", "Quote").key).toBe("ä");
  expect(u("!", "Digit1").key).toBe("1");
  expect(u('"', "Quote").key).toBe("'");
  expect(u("~", "Backquote").key).toBe("`");
  expect(u("/", "Digit7").key).toBe("/"); // German Shift+7: its unshifted 7 is unknown here
  expect(u("Enter", "Enter").key).toBe("Enter");
  const e = u("Q", "KeyQ");
  expect(e.shiftKey).toBe(false);
  expect(e.code).toBe("KeyQ");
  expect(e.getModifierState?.("Shift")).toBe(false);
});

test("unshifted: with Caps Lock on, a letter comes out upper case, as it would unshifted", () => {
  const caps = (k: string, code: string) =>
    unshifted({ ...key(k, { code, shiftKey: true }), getModifierState: (m: string) => m === "CapsLock" });
  expect(caps("q", "KeyQ").key).toBe("Q"); // Shift with Caps Lock made it lower case
  expect(caps("ä", "Quote").key).toBe("Ä");
  expect(caps("!", "Digit1").key).toBe("1"); // Caps Lock leaves the digits alone
  expect(caps("q", "KeyQ").getModifierState?.("CapsLock")).toBe(true);
});

test("unshifted: a letter whose other case is two characters is kept as it came", () => {
  const u = (k: string, capsLock = false) =>
    unshifted({ ...key(k, { code: "KeyI", shiftKey: true }), getModifierState: (m: string) => capsLock && m === "CapsLock" });
  expect(u("İ").key).toBe("İ"); // lower case is "i" and a combining dot
  expect(u("ß", true).key).toBe("ß"); // upper case is "SS"
  expect(u("Ω").key).toBe("ω");
});

// Guards the keys a terminal sends on the OO-2's COM1 (oodos issue 159's decoder reads them; ooe-6502 issue 64).
test("the xterm's keys: cursor and editing keys, F1-F12, xterm's modifiers, Alt as Escape first", () => {
  const x = (k: string, mods: Mods = {}, app = false, mac = false) => {
    const b = xtermKeyBytes(key(k, mods), app, mac);
    return b ? String.fromCharCode(...b) : null;
  };
  expect(x("ArrowUp")).toBe("\x1b[A");
  expect(x("ArrowUp", {}, true)).toBe("\x1bOA");
  expect(x("ArrowLeft", { shiftKey: true })).toBe("\x1b[1;2D");
  expect(x("ArrowRight", { ctrlKey: true, altKey: true })).toBe("\x1b[1;7C");
  expect([x("Home"), x("End"), x("Insert"), x("Delete"), x("PageUp"), x("PageDown")]).toEqual(
    ["\x1b[H", "\x1b[F", "\x1b[2~", "\x1b[3~", "\x1b[5~", "\x1b[6~"]);
  expect(x("PageUp", { ctrlKey: true })).toBe("\x1b[5;5~");
  expect([x("F1"), x("F4", { shiftKey: true }), x("F5"), x("F12")]).toEqual(["\x1bOP", "\x1b[1;2S", "\x1b[15~", "\x1b[24~"]);
  expect(x("x", { altKey: true, code: "KeyX" })).toBe("\x1bx");
  expect(x("≈", { altKey: true, code: "KeyX" }, false, true)).toBe("\x1bx"); // Option on a Mac: the key's letter
  expect(x("X", { altKey: true, shiftKey: true, code: "KeyX" })).toBe("\x1bX");
  expect(x("Tab", { shiftKey: true })).toBe("\x1b[Z");
  expect(x("A")).toBe("A"); // as typed: no case changed
  expect(x("q", { metaKey: true })).toBe(null);
});

// Guards the mouse in EDIT on COM1 (xterm's 1002 and 1006): a click, a drag, the wheel, and nothing unasked.
test("the mouse's reports, as the modes ask", () => {
  const m = (r: Parameters<typeof mouseBytes>[0], t: 0 | 1000 | 1002 = 1002, sgr = true) => {
    const b = mouseBytes(r, t, sgr);
    return b ? String.fromCharCode(...b) : null;
  };
  expect(m({ button: 0, kind: "press", col: 4, row: 0 })).toBe("\x1b[<0;5;1M");
  expect(m({ button: 0, kind: "drag", col: 6, row: 2 })).toBe("\x1b[<32;7;3M");
  expect(m({ button: 0, kind: "release", col: 6, row: 2 })).toBe("\x1b[<0;7;3m");
  expect(m({ button: 2, kind: "press", col: 0, row: 0, ctrl: true })).toBe("\x1b[<18;1;1M");
  expect(m({ button: 65, kind: "press", col: 1, row: 1 })).toBe("\x1b[<65;2;2M");
  expect(m({ button: 0, kind: "drag", col: 1, row: 1 }, 1000)).toBe(null);
  expect(m({ button: 0, kind: "press", col: 1, row: 1 }, 1002, false)).toBe('\x1b[M ""');
  expect(m({ button: 0, kind: "press", col: 1, row: 1 }, 0)).toBe(null);
});
