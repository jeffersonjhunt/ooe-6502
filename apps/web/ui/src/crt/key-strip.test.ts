// @vitest-environment happy-dom
import { expect, test } from "vitest";
import { keyStrip, STRIP_KEYS } from "./key-strip";

function make() {
  const sent: [number, boolean][] = [];
  let focused = 0;
  const strip = keyStrip({ send: (u, d) => sent.push([u, d]), focus: () => ++focused });
  document.body.replaceChildren(strip.element);
  const button = (code: string) => strip.element.querySelector<HTMLButtonElement>(`[data-testid="key-${code}"]`)!;
  return { strip, sent, button, focused: () => focused };
}

test("F1 to F10 and Ins, in that order, and nothing else (the owner's answer 5: no F11, F12 or Break)", () => {
  const { strip } = make();
  expect([...strip.element.querySelectorAll("button")].map((b) => b.textContent)).toEqual([
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Ins",
  ]);
  expect(STRIP_KEYS.length).toBe(11);
});

test("each button sends its key's USB usage down, then up: F1 $3A to F10 $43, Ins $49", () => {
  const { sent, button } = make();
  for (let i = 1; i <= 10; ++i) {
    sent.length = 0;
    button(`F${i}`).click();
    expect(sent).toEqual([
      [0x3a + i - 1, true],
      [0x3a + i - 1, false],
    ]);
  }
  sent.length = 0;
  button("Insert").click();
  expect(sent).toEqual([
    [0x49, true],
    [0x49, false],
  ]);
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

test("hidden until shown (Display, the VGA picture), and hidden again on Terminal", () => {
  const { strip } = make();
  expect(strip.element.hidden).toBe(true);
  strip.show(true);
  expect(strip.element.hidden).toBe(false);
  strip.show(false);
  expect(strip.element.hidden).toBe(true);
});
