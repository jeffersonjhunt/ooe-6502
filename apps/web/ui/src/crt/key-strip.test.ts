// @vitest-environment happy-dom
import { expect, test } from "vitest";
import { keyStrip, STRIP_KEYS } from "./key-strip";
import { UsbKeyboard } from "./usb-keyboard";

/** The strip as main.ts wires it: its taps through a real UsbKeyboard, whose usages are recorded. */
function make() {
  const sent: [number, boolean][] = [];
  const usb = new UsbKeyboard((u, d) => sent.push([u, d]));
  let focused = 0, left = 0;
  const strip = keyStrip({ tap: (u, m) => usb.tap(u, m), leave: () => ++left, focus: () => ++focused });
  document.body.replaceChildren(strip.element);
  const button = (id: string) => strip.element.querySelector<HTMLButtonElement>(`[data-testid="key-${id}"]`)!;
  const click = (id: string, mods: MouseEventInit = {}) =>
    button(id).dispatchEvent(new MouseEvent("click", { bubbles: true, cancelable: true, ...mods }));
  return { strip, sent, usb, button, click, focused: () => focused, left: () => left };
}

const SHIFT_L = 0xe1, CTRL_L = 0xe0, F1 = 0x3a;

test("F1 to F10 and Ins, in that order, then Leave, and nothing else (the owner's answer 5: no F11, F12 or Break)", () => {
  const { strip } = make();
  expect([...strip.element.querySelectorAll("button")].map((b) => b.textContent)).toEqual([
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Ins", "Leave",
  ]);
  expect(STRIP_KEYS.length).toBe(11);
});

test("each key button taps its key's USB usage, down then up: F1 $3A to F10 $43, Ins $49", () => {
  const { sent, click } = make();
  for (let i = 1; i <= 10; ++i) {
    sent.length = 0;
    click(`F${i}`);
    expect(sent).toEqual([
      [F1 + i - 1, true],
      [F1 + i - 1, false],
    ]);
  }
  sent.length = 0;
  click("Insert");
  expect(sent).toEqual([
    [0x49, true],
    [0x49, false],
  ]);
});

test("a Shift-click on F1 arrives as Shift+F1, the Shift let go after; Ctrl too (review V5)", () => {
  const { sent, click } = make();
  click("F1", { shiftKey: true });
  expect(sent).toEqual([
    [SHIFT_L, true],
    [F1, true],
    [F1, false],
    [SHIFT_L, false],
  ]);
  sent.length = 0;
  click("F1", { ctrlKey: true });
  expect(sent).toEqual([
    [CTRL_L, true],
    [F1, true],
    [F1, false],
    [CTRL_L, false],
  ]);
});

test("a Shift held on the real keyboard stays held through a Shift-click, and its record stays right", () => {
  const { sent, click, usb } = make();
  usb.down({ code: "ShiftLeft", shiftKey: true, ctrlKey: false, altKey: false, metaKey: false });
  sent.length = 0;
  click("F2", { shiftKey: true });
  expect(sent).toEqual([
    [F1 + 1, true],
    [F1 + 1, false],
  ]);
  sent.length = 0;
  expect(usb.up({ code: "ShiftLeft" })).toBe(true); // still the keyboard's to let go
  expect(sent).toEqual([[SHIFT_L, false]]);
});

test("a key held on the real keyboard isn't let go behind the keyboard's back by its strip button", () => {
  const { sent, click, usb } = make();
  usb.down({ code: "F1", shiftKey: false, ctrlKey: false, altKey: false, metaKey: false });
  sent.length = 0;
  click("F1");
  expect(sent).toEqual([]);
  expect(usb.up({ code: "F1" })).toBe(true);
});

test("a button takes no focus: its mousedown's default is prevented, it is out of the tab order, and the keyboard goes back to the screen", () => {
  const { button, focused } = make();
  const b = button("F6");
  const down = new MouseEvent("mousedown", { bubbles: true, cancelable: true });
  b.dispatchEvent(down);
  expect(down.defaultPrevented).toBe(true);
  expect(b.getAttribute("tabindex")).toBe("-1");
  b.click();
  expect(focused()).toBe(1);
});

test("Leave takes the keyboard off the screen, taking no focus itself and sending no key (review V4)", () => {
  const { button, sent, left, focused } = make();
  const b = button("leave");
  expect(b.getAttribute("aria-label")).toBe("Leave the screen");
  const down = new MouseEvent("mousedown", { bubbles: true, cancelable: true });
  b.dispatchEvent(down);
  expect(down.defaultPrevented).toBe(true);
  expect(b.getAttribute("tabindex")).toBe("-1");
  b.click();
  expect(left()).toBe(1);
  expect(focused()).toBe(0);
  expect(sent).toEqual([]);
});

test("hidden until shown (Display, the VGA picture), and hidden again on Terminal", () => {
  const { strip } = make();
  expect(strip.element.hidden).toBe(true);
  strip.show(true);
  expect(strip.element.hidden).toBe(false);
  strip.show(false);
  expect(strip.element.hidden).toBe(true);
});

test("the OO-2's strip: Break after Ins, tapping HID Pause ($48), OODOS 2.x's Break; the OO-1's has none", () => {
  const sent: [number, boolean][] = [];
  const usb = new UsbKeyboard((u, d) => sent.push([u, d]));
  const strip = keyStrip({ tap: (u, m) => usb.tap(u, m), leave: () => {}, focus: () => {}, breakKey: true });
  document.body.replaceChildren(strip.element);
  expect([...strip.element.querySelectorAll("button")].map((b) => b.textContent)).toEqual([
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Ins", "Break", "Leave",
  ]);
  expect(strip.element.getAttribute("aria-label")).toContain("Ins, Break");
  strip.element.querySelector<HTMLButtonElement>('[data-testid="key-Pause"]')!.click();
  expect(sent).toEqual([
    [0x48, true],
    [0x48, false],
  ]);
  expect(make().strip.element.querySelector('[data-testid="key-Pause"]')).toBe(null);
});
