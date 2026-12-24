import { expect, test, type Page } from "@playwright/test";
import { framesPass, onTerminal, powerOn } from "./ui";

async function booted(page: Page) {
  await page.goto("./?sd=empty");
  await page.evaluate(() => localStorage.clear());
  await page.reload();
  await powerOn(page);
  await expect(page.getByTestId("crt-text")).toContainText("BACKPLANE BIOS 0.26", { timeout: 15_000 });
}

const lamp = (page: Page, name: string) =>
  page.locator(`.lamp[data-lamp="${name}"]`).evaluate((e) => Number((e as HTMLElement).style.getPropertyValue("--b") || 0));
const sw = (page: Page, bit: number) => page.locator(`.sr[data-bit="${bit}"]`);
const ctl = (page: Page, id: string) => page.locator(`[data-ctl="${id}"]`);

/** Set the switch register to `value` by clicking the switches that differ. */
async function setSwitches(page: Page, value: number) {
  for (let bit = 0; bit < 20; bit++) {
    const up = (await sw(page, bit).getAttribute("aria-pressed")) === "true";
    if (up !== (((value >> bit) & 1) === 1)) await sw(page, bit).click();
  }
  await expect(page.getByTestId("readout-swr")).toHaveText(value.toString(16).toUpperCase().padStart(5, "0"));
}

test("the lamps glow with the monitor's loop: code at $FCBxx, the serial card at $0C3xx, the USB card at $0C5xx", async ({ page }) => {
  await booted(page);
  await onTerminal(page); // the serial line's screen, drawn at once
  await expect.poll(() => lamp(page, "A19")).toBeGreaterThan(0.3);
  await expect.poll(() => lamp(page, "A14")).toBeGreaterThan(0.9); // high in all three (low only for the odd stack access)
  expect(await lamp(page, "A13")).toBeLessThan(0.3); // low in all three
  expect(await lamp(page, "POWER")).toBe(1);
  expect(await lamp(page, "RUN")).toBe(1);
  expect(await lamp(page, "HALT")).toBe(0);
  // The CRT is drawn too, not just the lamps: a resize wipes the canvas, and
  // under load WebKit was slow enough with the next frame to catch it blank.
  const lit = await page.evaluate(() => {
    const c = document.querySelector<HTMLCanvasElement>("[data-testid=crt] canvas")!;
    const d = c.getContext("2d")!.getImageData(0, 0, c.width, c.height / 4).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 4) if (d[i] > 60) n++;
    return n;
  });
  expect(lit).toBeGreaterThan(200);
  await page.screenshot({ path: `test-results/panel-${test.info().project.name}.png` });
});

test("HALT on the panel stops the CPU, freezes the lamps, and CONT steps", async ({ page }) => {
  await booted(page);
  await ctl(page, "halt").click();
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  await expect.poll(() => lamp(page, "HALT")).toBe(1);
  expect(await lamp(page, "RUN")).toBe(0);
  await expect(page.getByTestId("readout-addr")).toHaveText(/^[0-9A-F]{5}$/);
  const seen = new Set<string>();
  for (let i = 0; i < 6; i++) {
    await ctl(page, "cont").click();
    await framesPass(page, 2); // the readout drawn since, with the cycle CONT latched
    seen.add((await page.getByTestId("readout-addr").textContent())!);
  }
  expect(seen.size).toBeGreaterThan(1); // the latched address moves as it steps
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  await ctl(page, "halt").click(); // ENABLE
  await ctl(page, "cont").click();
  await expect(page.getByTestId("status")).toContainText("RUNNING");
});

test("LOAD ADRS, DEP and EXAM through physical memory, and the monitor sees the deposit", async ({ page }) => {
  await booted(page);
  await ctl(page, "halt").click();
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  await setSwitches(page, 0x00300);
  await ctl(page, "load").click();
  await setSwitches(page, 0x00342); // DEP takes bits 7-0: $42
  await ctl(page, "dep").click();
  await expect(page.getByTestId("readout-addr")).toHaveText("00300");
  await expect(page.getByTestId("readout-data")).toHaveText("42");
  await ctl(page, "dep").click(); // a second DEP steps on
  await expect(page.getByTestId("readout-addr")).toHaveText("00301");
  await setSwitches(page, 0x00300);
  await ctl(page, "load").click();
  await ctl(page, "exam").click();
  await expect(page.getByTestId("readout-data")).toHaveText("42");
  await page.getByTestId("tb-run").click();
  await page.getByTestId("crt").click();
  await page.keyboard.type("300.301");
  await page.keyboard.press("Enter");
  await expect(page.getByTestId("crt-text")).toContainText("0300: 42 42");
});

test("keyswitch: LOCK ignores the panel, OFF powers down, RUN is a cold start", { tag: "@smoke" }, async ({ page }) => {
  await booted(page);
  const key = page.getByTestId("keyswitch");
  await key.click(); // LOCK
  await ctl(page, "halt").click();
  await framesPass(page, 2); // the click handled, and the strip drawn since
  await expect(page.getByTestId("status")).toContainText("RUNNING"); // ignored
  await expect(page.getByTestId("tb-halt")).toBeDisabled();
  await key.click(); // OFF
  await expect(page.getByTestId("status")).toHaveText("POWER OFF");
  await expect.poll(() => lamp(page, "POWER")).toBe(0);
  expect(await lamp(page, "A19")).toBe(0);
  await key.click(); // RUN
  await expect(page.getByTestId("status")).toContainText("RUNNING");
  await expect(page.getByTestId("crt-text")).toHaveText(/^\s*BACKPLANE BIOS 0\.26\n\\$/); // a fresh screen
  await expect(page.getByTestId("tb-halt")).toBeEnabled();
});

test("the switch register stays where it was left", async ({ page }) => {
  await booted(page);
  await setSwitches(page, 0x0c680);
  await page.reload();
  await expect(page.getByTestId("readout-swr")).toHaveText("0C680");
  await expect(sw(page, 7)).toHaveAttribute("aria-pressed", "true");
});

test("Apple II mode locks the clock at 1.02 MHz until a cold start", async ({ page }) => {
  await booted(page);
  const clock = page.getByRole("group", { name: "Clock" });
  await expect(clock.getByRole("button", { name: "8.18 MHz" })).toHaveAttribute("aria-pressed", "true");
  await onTerminal(page);
  await page.keyboard.type("C685: 1");                   // MODE: Apple II mode (no IIe ROM: it just sits there)
  await page.keyboard.press("Enter");
  await expect(clock.getByRole("button", { name: "1.02" })).toHaveAttribute("aria-pressed", "true");
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "apple"); // a switch: off Terminal, to the Apple's picture
  await expect(clock.getByRole("button", { name: "8.18 MHz" })).toBeDisabled();
  const key = page.getByTestId("keyswitch");
  await key.click(); // LOCK
  await key.click(); // OFF
  await key.click(); // RUN: a cold start, native again
  await expect(clock.getByRole("button", { name: "8.18 MHz" })).toBeEnabled();
  await expect(clock.getByRole("button", { name: "8.18 MHz" })).toHaveAttribute("aria-pressed", "true");
});

test("the keyswitch's slot points at the position it is at: OFF, RUN and LOCK sit at its angles, and that one is lit", async ({ page }) => {
  await booted(page);
  // Where the slot ends up, not the turn: WebKit reports a pseudo-element's style stale while it animates.
  await page.addStyleTag({ content: ".keysw .knob::after, .kdial .kl { transition: none !important; }" });
  const key = page.getByTestId("keyswitch");
  const dial = page.getByTestId("keydial");
  /** The slot's angle, and each label's direction from the key's centre, in degrees clockwise from up. */
  const angles = () =>
    dial.evaluate((d) => {
      const k = d.querySelector(".keysw .knob")!;
      const m = new DOMMatrix(getComputedStyle(k, "::after").transform);
      const slot = (Math.atan2(m.b, m.a) * 180) / Math.PI;
      const kr = k.getBoundingClientRect();
      const [cx, cy] = [kr.left + kr.width / 2, kr.top + kr.height / 2];
      const labels: Record<string, { angle: number; lit: boolean }> = {};
      for (const l of d.querySelectorAll<HTMLElement>(".kl")) {
        const r = l.getBoundingClientRect();
        const angle = (Math.atan2(r.left + r.width / 2 - cx, cy - (r.top + r.height / 2)) * 180) / Math.PI;
        labels[l.dataset.at!] = { angle, lit: getComputedStyle(l).color === "rgb(255, 176, 0)" };
      }
      return { slot, labels };
    });
  for (const pos of ["run", "lock", "off"]) {
    await expect(key).toHaveAttribute("data-pos", pos);
    const { slot, labels } = await angles();
    expect(Math.abs(labels[pos].angle - slot), `${pos}: slot ${slot}, label ${labels[pos].angle}`).toBeLessThan(6);
    for (const other of Object.keys(labels)) expect(labels[other].lit, other).toBe(other === pos);
    await key.click();
  }
});

