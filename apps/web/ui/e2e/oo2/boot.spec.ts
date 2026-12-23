import { expect, type Page } from "@playwright/test";
import { BOOT_BOUND, framesPass, openSettings, powerOn, seen } from "../ui";
import { test } from "./oodos";
import { BANNER } from "./ui";

// The OO-2's page (VITE_MACHINE=oo2, dist-oo2/): the OO-2's own build of the same WebUI (docs/plans/oo2-web.md, W2).
// It starts off, as the OO-1's does; the key to RUN boots oo2/0.14's BIOS. These specs leave the slot empty (?sd=empty:
// the page's own card is oodos.spec.ts's), so the BIOS says so and goes to its monitor on COM1, the Terminal.


/** The monitor's prompt, `*`, at the end of the Terminal. */
async function atMonitor(page: Page): Promise<void> {
  await expect(page.getByTestId("crt-text")).toContainText(BANNER, { timeout: BOOT_BOUND });
  await expect(page.getByTestId("crt-text")).toHaveText(/\*$/, { timeout: BOOT_BOUND });
}

/** The CSS brightness of a lamp, 0 to 1. */
const lamp = (page: Page, name: string) =>
  page.locator(`.lamp[data-lamp="${name}"]`).evaluate((e) => Number((e as HTMLElement).style.getPropertyValue("--b") || 0));

test("the OO-2's page starts off; the key to RUN boots its BIOS to the monitor on Terminal", { tag: "@smoke" }, async ({ page, cardFetches }) => {
  await page.goto("./?sd=empty");
  await expect(page).toHaveTitle("OO-2 Workbench");
  await expect(page.locator(".tb .ttl")).toContainText("OO-2");
  await expect(page.getByTestId("strip")).toContainText("OO-2 ·");
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await expect(page.getByTestId("power-hint")).toContainText("power the OO-2 on");
  await expect(page.getByTestId("crt-text")).toHaveText(""); // nothing has run
  await powerOn(page); // and the splash takes Display
  await atMonitor(page);
  await expect(page.getByTestId("crt-text")).toContainText("SD: no card"); // ?sd=empty: the slot left empty
  expect(cardFetches()).toBe(0); // and the card not fetched
  await expect(page.getByTestId("status")).toContainText("RUNNING");
  await page.screenshot({ path: `test-results/oo2-boot-${test.info().project.name}.png` });
});

test("only the OO-2's panels: SD, .sid, joysticks, phosphor and About; no BIOS row, Apple II mode, Disk II or Catalog…", { tag: "@smoke" }, async ({ page }) => {
  await page.goto("./?catalog=http://127.0.0.1:9/catalogs/&sd=empty"); // a catalog named: the OO-1's page would show Catalog…
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await openSettings(page);
  for (const shown of ["sd-bar", "sid-bar", "settings-sd", "settings-sound", "settings-joysticks", "settings-display", "settings-about"])
    await expect(page.getByTestId(shown), shown).toBeVisible();
  for (const hidden of ["settings-roms", "settings-disk"]) await expect(page.getByTestId(hidden), hidden).toBeHidden();
  for (const none of ["bios-load", "apple-start", "apple-reset", "pill-d1", "pill-d2", "bios-quiet"]) await expect(page.getByTestId(none), none).toHaveCount(0);
  await expect(page.getByRole("button", { name: /Catalog/ })).toHaveCount(0);
  await expect(page.getByTestId("credits")).not.toContainText("GW-BASIC");
  await expect(page.getByTestId("sd-bar")).toContainText("The slot"); // empty, as asked
});

test("the front panel is 24 bits wide, with TOPRAM; A23 lights in the ROM's bank; the switches are kept as oo2.*", { tag: "@smoke" }, async ({ page }) => {
  await page.goto("./?sd=empty");
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await expect(page.locator(".rack .sr")).toHaveCount(24);
  await expect(page.locator('.lamp[data-lamp="A23"]')).toHaveCount(1);
  await expect(page.locator('.lamp[data-lamp="TOPRAM"]')).toHaveCount(1);
  await expect(page.locator(".rack .lg")).toHaveText("OO-2");
  await powerOn(page);
  await atMonitor(page);
  await expect.poll(() => lamp(page, "A23"), { timeout: 10_000 }).toBeGreaterThan(0); // the monitor runs in bank $FF
  await page.locator('.sr[data-bit="23"]').click();
  await expect(page.getByTestId("readout-swr")).toHaveText("800000");
  const kept = await page.evaluate(() => Object.keys(localStorage).map((k) => [k, localStorage.getItem(k)]));
  expect(kept).toContainEqual(["oo2.swr", String(0x800000)]);
  expect(kept.filter(([k]) => !k?.startsWith("oo2."))).toEqual([]); // nothing of the OO-1's
});

// The emulated speed in this browser, at the monitor's prompt: printed for the owner, never asserted (a measurement,
// docs/plans/oo2-web.md: W1's risk, W2's WebKit figure). The strip's figure is what the page ran over the last second.
test("prints the OO-2's emulated speed at Native and at Max (a measurement, not a check)", { tag: "@smoke" }, async ({ page }) => {
  test.setTimeout(60_000);
  await page.goto("./?sd=empty");
  await powerOn(page);
  await atMonitor(page);
  const status = page.getByTestId("status");
  // The page measures over its own windows of about a second (FrameState.hz): the first to end after a click may
  // have begun before it, so the second is the one read, all of it at the speed clicked.
  const read = async () => {
    const from = (await seen(page)).speedWindows;
    await expect.poll(async () => (await seen(page)).speedWindows - from, { timeout: 20_000 }).toBeGreaterThanOrEqual(2);
    await framesPass(page, 1); // the strip drawn with it
    return ((await status.textContent()) ?? "").replace(/^RUNNING · /, "");
  };
  // Max first, then Native: the strip's figure at Native is then the one measured there, not the clock's own label.
  await page.locator('.tb [data-value="max"]').click();
  const max = await read();
  await page.locator('.tb [data-value="native"]').click();
  const native = await read();
  console.log(`OO-2 speed (${test.info().project.name}): at Native ${native} (asked 10.23 MHz); at Max ${max} (10 ms of each frame)`);
  expect(native).toMatch(/MHz/); // the strip says a speed: the figure itself is not checked
});

// The clock's buttons are the machine's speeds (the owner, 2026-12-07): the OO-2 kit has no `speeds` line, so the
// default, 1.02 MHz, Native (10.23 MHz) and Max. A saved 3.58 MHz, 1.0's and gone, runs at Native.
test("the OO-2's clock offers 1.02 MHz, Native and Max; a saved 3.58 MHz runs at Native", { tag: "@smoke" }, async ({ page }) => {
  await page.addInitScript(() => localStorage.setItem("oo2.clock", "3579545"));
  await page.goto("./?sd=empty");
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await expect(page.locator(".tb .tb-clock button")).toHaveText(["1.02", "10.23 MHz", "Max"]);
  await expect(page.locator('.tb .tb-clock [data-value="native"]')).toHaveAttribute("aria-pressed", "true");
  await expect(page.locator('.tb .tb-clock [aria-pressed="true"]')).toHaveCount(1);
});
