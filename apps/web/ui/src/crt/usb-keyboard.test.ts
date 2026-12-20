import { describe, expect, test } from "vitest";
import { isMac } from "./keyboard";
import { arrowPress, UsbKeyboard, usageFor } from "./usb-keyboard";

const ev = (code: string, more: Partial<KeyboardEvent> = {}) => ({ code, metaKey: false, ...more }) as KeyboardEvent;

describe("USB keyboard", () => {
  test("physical keys to HID usages", () => {
    expect(usageFor("KeyA")).toBe(0x04);
    expect(usageFor("KeyZ")).toBe(0x1d);
    expect(usageFor("Digit1")).toBe(0x1e);
    expect(usageFor("Digit0")).toBe(0x27);
    expect(usageFor("Numpad1")).toBe(0x59);
    expect(usageFor("Numpad0")).toBe(0x62);
    expect(usageFor("F1")).toBe(0x3a);
    expect(usageFor("F12")).toBe(0x45);
    expect(usageFor("F13")).toBeNull();
    expect(usageFor("Enter")).toBe(0x28);
    expect(usageFor("ArrowUp")).toBe(0x52);
    expect(usageFor("Pause")).toBe(0x48);
    expect(usageFor("ShiftRight")).toBe(0xe5);
    expect(usageFor("MetaLeft")).toBe(0xe3);
    expect(usageFor("Fn")).toBeNull();
  });

  test("down and up once each; host repeats swallowed; Cmd shortcuts left alone; focus loss releases", () => {
    const sent: [number, boolean][] = [];
    const k = new UsbKeyboard((u, d) => sent.push([u, d]));
    const shift = { shiftKey: true };            // as a browser flags every event while Shift is held
    expect(k.down(ev("ShiftLeft", shift))).toBe(true);
    expect(k.down(ev("KeyA", shift))).toBe(true);
    expect(k.down(ev("KeyA", shift))).toBe(true); // the host's auto-repeat: taken, not sent
    expect(k.up(ev("KeyA", shift))).toBe(true);
    expect(k.up(ev("KeyA", shift))).toBe(false); // not held
    expect(k.down(ev("KeyR", { metaKey: true, shiftKey: true }))).toBe(false); // Cmd-R: the browser's
    expect(k.down(ev("Fn", shift))).toBe(false);
    k.down(ev("KeyB", shift));
    k.releaseAll();
    expect(sent).toEqual([
      [0xe1, true],
      [0x04, true],
      [0x04, false],
      [0x05, true],
      [0xe1, false],
      [0x05, false],
    ]);
    k.releaseAll();
    expect(sent.length).toBe(6); // nothing more held
  });

  test("letters as the host makes them, its Caps Lock included; the Caps Lock key never sent", () => {
    // ooe-6502 issue 73: Shift goes with a letter when the host's character is a capital and the card's own Caps Lock
    // is off (firmware 1.2), or a small letter and it is on (the OO-1's card, the OO-2's before 1.2).
    const hostCaps = { getModifierState: (m: string) => m === "CapsLock" };
    for (const cardCaps of [false, true]) {
      const sent: [number, boolean][] = [];
      const k = new UsbKeyboard((u, d) => sent.push([u, d]), false, () => cardCaps);
      expect(k.down(ev("CapsLock", hostCaps))).toBe(false); // the host's: not sent
      k.down(ev("KeyA", hostCaps)); // "A": the host's Caps Lock
      k.up(ev("KeyA"));
      k.down(ev("KeyB", { shiftKey: true, ...hostCaps })); // "b": Shift with the host's Caps Lock
      k.up(ev("KeyB"));
      k.down(ev("KeyC")); // "c"
      k.up(ev("KeyC"));
      expect(sent).toEqual(
        cardCaps
          ? [[0x04, true], [0x04, false], [0xe1, true], [0x05, true], [0x05, false], [0x06, true], [0x06, false]]
          : [[0xe1, true], [0x04, true], [0x04, false], [0xe1, false], [0x05, true], [0x05, false], [0x06, true], [0x06, false]],
      );
    }
  });

  test("a letter's case is the event's key where that is a letter, whatever its flags say", () => {
    // A host may give a capital with no Shift flag (an input method, a test driver): the character decides.
    const sent: [number, boolean][] = [];
    const k = new UsbKeyboard((u, d) => sent.push([u, d]), false, () => false);
    k.down(ev("KeyV", { key: "V" }));
    k.up(ev("KeyV"));
    k.down(ev("KeyE", { key: "e", shiftKey: true, getModifierState: (m: string) => m === "CapsLock" }));
    k.up(ev("KeyE"));
    expect(sent).toEqual([[0xe1, true], [0x19, true], [0x19, false], [0xe1, false], [0x08, true], [0x08, false]]);
  });

  test("modifiers follow the event's flags when their own events never came", () => {
    const sent: [number, boolean][] = [];
    const k = new UsbKeyboard((u, d) => sent.push([u, d]));
    k.down(ev("Semicolon", { shiftKey: true })); // ':' with no Shift keydown first
    k.up(ev("Semicolon", { shiftKey: true }));
    k.down(ev("KeyA"));                          // Shift's release never came either
    expect(sent).toEqual([
      [0xe1, true],
      [0x33, true],
      [0x33, false],
      [0xe1, false],
      [0x04, true],
    ]);
    sent.length = 0;
    k.down(ev("ShiftRight", { shiftKey: true })); // a real right Shift: as is, no left one added
    k.down(ev("KeyB", { shiftKey: true }));
    expect(sent).toEqual([
      [0xe5, true],
      [0x05, true],
    ]);
  });

  test("a Mac's Command- and Option-arrows: Home, End, the Page keys and Ctrl with an arrow; others as before", () => {
    const cmd = { metaKey: true }, opt = { altKey: true };
    expect(arrowPress(ev("ArrowLeft", cmd))).toEqual({ usage: 0x4a, control: false, shift: false }); // Home
    expect(arrowPress(ev("ArrowRight", cmd))).toEqual({ usage: 0x4d, control: false, shift: false }); // End
    expect(arrowPress(ev("ArrowUp", cmd))).toEqual({ usage: 0x4b, control: false, shift: false }); // Page Up
    expect(arrowPress(ev("ArrowDown", cmd))).toEqual({ usage: 0x4e, control: false, shift: false }); // Page Down
    expect(arrowPress(ev("ArrowLeft", opt))).toEqual({ usage: 0x50, control: true, shift: false }); // Ctrl+Left
    expect(arrowPress(ev("ArrowRight", opt))).toEqual({ usage: 0x4f, control: true, shift: false }); // Ctrl+Right
    expect(arrowPress(ev("ArrowLeft", { ...cmd, shiftKey: true }))).toEqual({ usage: 0x4a, control: false, shift: true });
    // Option+Shift+Left and Right: Alt+Shift with the arrow, as before (EDIT's Compare copies across with them)
    expect(arrowPress(ev("ArrowLeft", { ...opt, shiftKey: true }))).toBeNull();
    expect(arrowPress(ev("ArrowRight", { ...opt, shiftKey: true }))).toBeNull();
    expect(arrowPress(ev("ArrowUp", opt))).toBeNull(); // Option+Up and Down: Alt with the arrow, as before
    expect(arrowPress(ev("ArrowDown", opt))).toBeNull();
    expect(arrowPress(ev("ArrowLeft", { ...cmd, altKey: true }))).toBeNull(); // both
    expect(arrowPress(ev("ArrowLeft", { ...cmd, ctrlKey: true }))).toBeNull(); // with Ctrl
    expect(arrowPress(ev("ArrowLeft", { ...opt, ctrlKey: true }))).toBeNull();
    expect(arrowPress(ev("ArrowLeft"))).toBeNull(); // the arrow alone
    expect(arrowPress(ev("KeyA", cmd))).toBeNull();
  });

  test("Option-Right on a Mac: Ctrl goes down before Alt is let go, so D-Flat sees no Alt tap (its F10)", () => {
    const sent: [number, boolean][] = [];
    const k = new UsbKeyboard((u, d) => sent.push([u, d]), true);
    const opt = { altKey: true };
    expect(k.down(ev("AltLeft", opt))).toBe(true); // Option, as the machine's Alt
    expect(k.down(ev("ArrowRight", opt))).toBe(true);
    expect(k.down(ev("ArrowRight", { ...opt, repeat: true }))).toBe(true); // a host repeat: another word
    expect(k.up(ev("ArrowRight", opt))).toBe(false); // the press went whole
    expect(k.up(ev("AltLeft"))).toBe(false); // the machine let go of Alt already
    expect(sent).toEqual([
      [0xe2, true],
      [0xe0, true], // Alt+Ctrl
      [0xe2, false], // then Ctrl alone: no tap
      [0x4f, true],
      [0x4f, false],
      [0xe0, false],
      [0xe0, true],
      [0x4f, true],
      [0x4f, false],
      [0xe0, false],
    ]);
  });

  test("Option-Shift-Right on a Mac, as on Linux: Alt and Shift held with the arrow (EDIT's Compare: Copy to the right)", () => {
    for (const mac of [true, false]) {
      const sent: [number, boolean][] = [];
      const k = new UsbKeyboard((u, d) => sent.push([u, d]), mac);
      const optShift = { altKey: true, shiftKey: true };
      expect(k.down(ev("AltLeft", { altKey: true }))).toBe(true);
      expect(k.down(ev("ShiftLeft", optShift))).toBe(true);
      expect(k.down(ev("ArrowRight", optShift))).toBe(true);
      expect(k.up(ev("ArrowRight", optShift))).toBe(true); // a key of its own: its up goes too
      expect(k.up(ev("ShiftLeft"))).toBe(true);
      expect(k.up(ev("AltLeft"))).toBe(true);
      expect(sent, mac ? "Mac" : "Linux").toEqual([
        [0xe2, true],
        [0xe1, true],
        [0x4f, true], // with Alt and Shift down, never Ctrl
        [0x4f, false],
        [0xe1, false],
        [0xe2, false],
      ]);
    }
  });

  test("Command-arrows on a Mac: the GUI key let go, the key as a whole press; Shift carried through and kept", () => {
    const sent: [number, boolean][] = [];
    const k = new UsbKeyboard((u, d) => sent.push([u, d]), true);
    const cmd = { metaKey: true };
    k.down(ev("MetaLeft", cmd));
    expect(k.down(ev("ArrowRight", cmd))).toBe(true); // End
    expect(sent).toEqual([
      [0xe3, true],
      [0xe3, false],
      [0x4d, true],
      [0x4d, false],
    ]);
    sent.length = 0;
    const shiftCmd = { metaKey: true, shiftKey: true };
    k.down(ev("ShiftLeft", shiftCmd));
    expect(k.down(ev("ArrowLeft", shiftCmd))).toBe(true); // Shift+Home: Shift stays with the Mac's
    k.up(ev("ShiftLeft"));
    expect(sent).toEqual([
      [0xe1, true],
      [0x4a, true],
      [0x4a, false],
      [0xe1, false],
    ]);
    sent.length = 0;
    k.down(ev("ArrowUp", { metaKey: true, shiftKey: true })); // Shift's own keydown never came: pressed for it
    k.down(ev("ArrowDown", cmd)); // and let go when the next press has none
    expect(sent).toEqual([
      [0xe1, true],
      [0x4b, true],
      [0x4b, false],
      [0xe1, false],
      [0x4e, true],
      [0x4e, false],
    ]);
  });

  test("not on a Mac, the same chords are as before: Win+arrows the system's, Alt+arrows Alt with the arrow", () => {
    const sent: [number, boolean][] = [];
    const k = new UsbKeyboard((u, d) => sent.push([u, d]), false);
    expect(k.down(ev("ArrowLeft", { metaKey: true }))).toBe(false); // the browser's
    expect(k.down(ev("ArrowRight", { altKey: true }))).toBe(true);
    expect(sent).toEqual([
      [0xe2, true],
      [0x4f, true],
    ]);
  });

  test("a Mac is told by navigator.platform, or Chromium's userAgentData where that is empty", () => {
    expect(isMac({ platform: "MacIntel" })).toBe(true);
    expect(isMac({ platform: "iPad" })).toBe(true);
    expect(isMac({ platform: "", userAgentData: { platform: "macOS" } })).toBe(true);
    expect(isMac({ platform: "Win32", userAgentData: { platform: "Windows" } })).toBe(false);
    expect(isMac({ platform: "Linux x86_64" })).toBe(false);
    expect(isMac(undefined)).toBe(false);
  });
});
