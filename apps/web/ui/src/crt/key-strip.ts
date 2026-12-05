/**
 * The key strip: a row of buttons under the screen, on Display, for the keys
 * a visitor's keyboard can't always give the machine: F1-F10 (GW-BASIC's soft
 * keys, KEY and ON KEY; a browser keeps F5 for reload and some F11 and F12,
 * and a Mac puts them behind Fn) and Ins (GW-BASIC's editor; a Mac has none).
 *
 * A button taps its key on the USB keyboard (main.ts: UsbKeyboard.tap), with
 * the click's own Shift, Ctrl and Alt: Shift+click on F1 is GW-BASIC's
 * Shift+F1, whether or not the screen saw the Shift go down. It never takes
 * focus (its mousedown's default is prevented), so the screen keeps the
 * keyboard. The last button, Leave, takes the keyboard off the screen, as
 * Ctrl+F6 does: the way off for a visitor whose system keeps Ctrl+F6 (a Mac's
 * keyboard navigation) or who has no F-keys. Shown only on Display with the
 * VGA picture (the IIe's keyboard has no F-keys, and there F6 leaves).
 *
 * On the OO-2 the strip has Break too, after Ins: the USB keyboard's Pause/Break, which is OODOS 2.x's Break (it
 * stops what runs; twice within a second, the ROM's monitor) and which a Mac's keyboard has no key for.
 */

import { h } from "../ui/dom";
import { usageFor } from "./usb-keyboard";

/** The strip's keys, in order: the label shown and the key's KeyboardEvent.code. */
export const STRIP_KEYS: readonly { label: string; code: string }[] = [
  ...Array.from({ length: 10 }, (_, i) => ({ label: `F${i + 1}`, code: `F${i + 1}` })),
  { label: "Ins", code: "Insert" },
];

/** The OO-2's Break: HID Pause ($48). */
export const BREAK_KEY: { label: string; code: string } = { label: "Break", code: "Pause" };

export function keyStrip(o: {
  /** A key tapped on the USB keyboard, with the click's modifiers. */
  tap: (usage: number, mods: { shiftKey: boolean; ctrlKey: boolean; altKey: boolean }) => void;
  /** Take the keyboard off the screen, to what follows it. */
  leave: () => void;
  /** Put the keyboard back on the screen, if it has gone elsewhere. */
  focus: () => void;
  /** Break after Ins (the OO-2's strip): BREAK_KEY. */
  breakKey?: boolean;
}): { element: HTMLElement; show: (on: boolean) => void } {
  const keys = o.breakKey ? [...STRIP_KEYS, BREAK_KEY] : STRIP_KEYS;
  const element = h("div", {
    class: "key-strip",
    role: "group",
    "aria-label": `Keys for the machine: F1 to F10 and Ins${o.breakKey ? ", Break" : ""} (Shift-, Ctrl- or Alt-click for those), and Leave, off the screen`,
    "data-testid": "key-strip",
    hidden: true,
  });
  for (const k of keys) {
    const usage = usageFor(k.code)!;
    const b = h("button", { type: "button", tabindex: "-1", "data-testid": `key-${k.code}`, title: `${k.label} to the machine` }, k.label);
    b.addEventListener("mousedown", (e) => e.preventDefault()); // the screen keeps the keyboard
    b.addEventListener("click", (e) => {
      o.focus();
      o.tap(usage, { shiftKey: e.shiftKey, ctrlKey: e.ctrlKey, altKey: e.altKey });
    });
    element.append(b);
  }
  const off = h(
    "button",
    { type: "button", tabindex: "-1", class: "leave", "data-testid": "key-leave", title: "Take the keyboard off the screen (Ctrl+F6)", "aria-label": "Leave the screen" },
    "Leave",
  );
  off.addEventListener("mousedown", (e) => e.preventDefault());
  off.addEventListener("click", () => o.leave());
  element.append(off);
  return {
    element,
    show(on: boolean) {
      element.hidden = !on;
    },
  };
}
