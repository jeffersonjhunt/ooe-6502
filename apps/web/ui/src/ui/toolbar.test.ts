// @vitest-environment happy-dom
import { afterEach, beforeEach, describe, expect, test, vi } from "vitest";
import { FakePort } from "../port/fake-port";
import { PanelState } from "./panel-state";
import { toolbar } from "./toolbar";

function bar(home?: string, port = new FakePort()) {
  const tb = toolbar(port, new PanelState(port), { caps: () => {}, home });
  document.body.replaceChildren(tb.element);
  return tb;
}

const ids = (el: Element) => [...el.children].map((c) => c.getAttribute("data-testid") ?? c.className);

describe("toolbar", () => {
  beforeEach(() => document.body.replaceChildren());
  afterEach(() => vi.unstubAllGlobals());

  test("no home: the name, no link", () => {
    const el = bar().element;
    expect(el.querySelector("a")).toBeNull();
    expect(el.querySelector(".ttl")?.textContent).toBe("OO-1One Off One");
  });

  test("a home: the back link goes to it", () => {
    const a = bar("/projects/oo-1/").element.querySelector<HTMLAnchorElement>('[data-testid="tb-home"]');
    expect(a?.getAttribute("href")).toBe("/projects/oo-1/");
    expect(a?.getAttribute("aria-label")).toBe("Back to the project page");
  });

  test("one row: run, step and clock, then CAPS, Sound, Settings, Debugger; the phosphor is Settings' now", () => {
    vi.stubGlobal("matchMedia", () => ({ matches: false, addEventListener() {} })); // a wide window
    const tb = bar();
    expect(ids(tb.element)).toEqual(["ttl", "sep", "tb-run", "tb-halt", "tb-step", "tb-step-cycle", "sep", "tb-clock", "grow", "tb-caps", "sep", "tb-settings", "tb-debugger"]);
    expect(tb.element.querySelector('[aria-label="Phosphor"]')).toBeNull();
    expect(tb.element.querySelector('[data-testid="tb-more"]')).toBeNull();
  });

  test("on a phone: Run or Halt, Sound, Settings and More; More holds the rest, and Escape folds it", () => {
    vi.stubGlobal("matchMedia", (q: string) => ({ matches: q.includes("600px"), addEventListener() {} }));
    const port = new FakePort();
    const sound = document.createElement("button");
    sound.dataset.testid = "tb-sound";
    const tb = toolbar(port, new PanelState(port), { caps: () => {}, sound, home: "/" });
    document.body.replaceChildren(tb.element);
    expect(ids(tb.element)).toEqual(["tb-home", "ttl", "grow", "tb-run", "tb-halt", "tb-sound", "tb-settings", "tb-more"]);
    const more = tb.element.querySelector<HTMLButtonElement>('[data-testid="tb-more"]')!;
    const menu = tb.element.querySelector<HTMLElement>('[data-testid="tb-menu"]')!;
    expect(ids(menu)).toEqual(["tb-step", "tb-step-cycle", "tb-clock", "tb-caps", "tb-debugger"]);
    expect(menu.hidden).toBe(true);
    more.click();
    expect(menu.hidden).toBe(false);
    expect(more.getAttribute("aria-expanded")).toBe("true");
    expect(tb.focusBack(tb.debug)).toBe(tb.debug); // open: the button itself
    menu.querySelector("button")!.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
    expect(menu.hidden).toBe(true);
    expect(document.activeElement).toBe(more);
    expect(tb.focusBack(tb.debug)).toBe(more); // folded away: More stands in for it
    more.click();
    tb.debug.click(); // the drawer takes over
    expect(menu.hidden).toBe(true);
  });

  test("between a phone and a wide window: the steps and the clock under More, the rest in the row", () => {
    vi.stubGlobal("matchMedia", (q: string) => ({ matches: q.includes("1279px"), addEventListener() {} }));
    const tb = bar();
    expect(ids(tb.element)).toEqual(["ttl", "sep", "tb-run", "tb-halt", "grow", "tb-caps", "sep", "tb-settings", "tb-debugger", "tb-more"]);
    const menu = tb.element.querySelector<HTMLElement>('[data-testid="tb-menu"]')!;
    expect(ids(menu)).toEqual(["tb-step", "tb-step-cycle", "tb-clock"]);
    expect(tb.element.querySelector('[data-testid="tb-more"]')!.getAttribute("aria-label")).toBe("More: step, clock");
  });

  test("CAPS is a toggle: pressed, and remembered", () => {
    const tb = bar();
    const caps = tb.element.querySelector<HTMLButtonElement>('[data-testid="tb-caps"]')!;
    expect(caps.getAttribute("aria-pressed")).toBe("true");
    caps.click();
    expect(caps.getAttribute("aria-pressed")).toBe("false");
    expect(localStorage.getItem("oo1.caps")).toBe("off");
  });

  // The clock buttons are the machine's speeds (the owner, 2026-12-07): the default, 1.02 MHz, Native and Max, until
  // connect() says the machine's; a saved speed no longer offered (1.0's 1.79 and 3.58 MHz) is Native.
  describe("the clock", () => {
    beforeEach(() => localStorage.clear());
    const buttons = (tb: { element: HTMLElement }) =>
      [...tb.element.querySelectorAll<HTMLButtonElement>(".tb-clock button")].map((b) => [b.dataset.value, b.textContent, b.getAttribute("aria-pressed")]);

    test("the default list: 1.02, Native and Max, Native picked", () => {
      const port = new FakePort();
      const tb = bar(undefined, port);
      expect(buttons(tb)).toEqual([
        ["1020484", "1.02", "false"],
        ["native", "Native", "true"],
        ["max", "Max", "false"],
      ]);
      expect(port.callsTo("setClock")).toEqual([["native"]]);
    });

    test("a saved speed no longer offered (1.79 or 3.58 MHz) runs at Native; one offered is kept", () => {
      for (const gone of ["1789773", "3579545", String(new FakePort().nativeHz)]) { // 1.0's two, and a native clock by its Hz
        localStorage.setItem("oo1.clock", gone);
        const port = new FakePort();
        const tb = bar(undefined, port);
        expect(port.callsTo("setClock")).toEqual([["native"]]);
        expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe("native");
        tb.setSpeeds(port.speeds); // the machine's list, the default: still Native
        expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe("native");
        expect(port.callsTo("setClock")).toEqual([["native"]]);
        expect(localStorage.getItem("oo1.clock")).toBe(gone); // only a pick changes what is saved
      }
      for (const kept of ["1020484", "max"]) {
        localStorage.setItem("oo1.clock", kept);
        const port = new FakePort();
        const tb = bar(undefined, port);
        expect(port.callsTo("setClock")).toEqual([[kept === "max" ? "max" : 1_020_484]]);
        expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe(kept);
      }
    });

    test("the machine's own list, in its order: a pick it doesn't offer falls back to Native", () => {
      const port = new FakePort();
      const tb = bar(undefined, port);
      tb.element.querySelector<HTMLButtonElement>('.tb-clock [data-value="max"]')!.click();
      expect(localStorage.getItem("oo1.clock")).toBe("max");
      tb.nativeClock(port.nativeHz);
      tb.setSpeeds(["native", 2_000_000, "max"]); // Max offered: kept
      expect(buttons(tb)).toEqual([
        ["native", "1.00 MHz", "false"],
        ["2000000", "2.00", "false"],
        ["max", "Max", "true"],
      ]);
      tb.element.querySelector<HTMLButtonElement>('.tb-clock [data-value="2000000"]')!.click();
      expect(port.callsTo("setClock").at(-1)).toEqual([2_000_000]);
      tb.setSpeeds(["native", "max"]); // 2 MHz not offered: Native
      expect(buttons(tb)).toEqual([
        ["native", "1.00 MHz", "true"],
        ["max", "Max", "false"],
      ]);
      expect(port.callsTo("setClock").at(-1)).toEqual(["native"]);
    });

    test("a saved speed the default lacks but the machine offers is picked once the machine says so", () => {
      localStorage.setItem("oo1.clock", "2000000");
      const port = new FakePort();
      const tb = bar(undefined, port);
      expect(port.callsTo("setClock")).toEqual([["native"]]);
      tb.setSpeeds(["native", 2_000_000, "max"]);
      expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe("2000000");
      expect(port.callsTo("setClock").at(-1)).toEqual([2_000_000]);
    });

    test("Apple II mode locks the clock at 1.02 MHz, across a new list too", () => {
      const port = new FakePort();
      const tb = bar(undefined, port);
      tb.update({ fixedHz: 1_020_484, powered: true, halted: false, stopped: false } as Parameters<typeof tb.update>[0]);
      expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe("1020484");
      tb.setSpeeds(["native", "max", 1_020_484]);
      expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe("1020484");
      expect([...tb.element.querySelectorAll<HTMLButtonElement>(".tb-clock button")].every((b) => b.disabled)).toBe(true);
      tb.update({ fixedHz: 0, powered: true, halted: false, stopped: false } as Parameters<typeof tb.update>[0]);
      expect(buttons(tb).find((b) => b[2] === "true")?.[0]).toBe("native");
    });
  });
});
