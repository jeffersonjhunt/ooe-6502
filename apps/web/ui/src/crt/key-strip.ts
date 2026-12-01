/**
 * The key strip: a row of buttons under the screen, on Display, for the keys
 * a visitor's keyboard can't always give the machine: F1-F10 (GW-BASIC's soft
 * keys, KEY and ON KEY; a browser keeps F5 for reload and some F11 and F12,
 * and a Mac puts them behind Fn) and Ins (GW-BASIC's editor; a Mac has none).
 *
 * A button sends its key's USB usage down, then up, as a key pressed and let
 * go, through the USB card (main.ts: port.sendKey). It never takes focus (its
 * mousedown's default is prevented), so the screen keeps the keyboard, and a
 * Shift, Ctrl or Alt held on the real keyboard, which the screen has already
 * sent to the machine, applies to it: Shift+F1 is GW-BASIC's Shift+F1. Shown
 * only on Display with the VGA picture (the IIe's keyboard has no F-keys).
 */

import { h } from "../ui/dom";
import { usageFor } from "./usb-keyboard";

/** The strip's keys, in order: the label shown and the key's KeyboardEvent.code. */
export const STRIP_KEYS: readonly { label: string; code: string }[] = [
  ...Array.from({ length: 10 }, (_, i) => ({ label: `F${i + 1}`, code: `F${i + 1}` })),
  { label: "Ins", code: "Insert" },
];

export function keyStrip(o: {
  /** A USB usage down (true) or up (false), to the machine's USB card. */
  send: (usage: number, down: boolean) => void;
  /** Put the keyboard back on the screen, if it has gone elsewhere. */
  focus: () => void;
}): { element: HTMLElement; show: (on: boolean) => void } {
  const element = h("div", {
    class: "key-strip",
    role: "group",
    "aria-label": "Keys for the machine: F1 to F10 and Ins, with Shift, Ctrl or Alt held on your keyboard",
    "data-testid": "key-strip",
    hidden: true,
  });
  for (const k of STRIP_KEYS) {
    const usage = usageFor(k.code)!;
    const b = h("button", { type: "button", tabindex: "-1", "data-testid": `key-${k.code}`, title: `${k.label} to the machine` }, k.label);
    b.addEventListener("mousedown", (e) => e.preventDefault()); // the screen keeps the keyboard
    b.addEventListener("click", () => {
      o.focus();
      o.send(usage, true);
      o.send(usage, false);
    });
    element.append(b);
  }
  return {
    element,
    show(on: boolean) {
      element.hidden = !on;
    },
  };
}
