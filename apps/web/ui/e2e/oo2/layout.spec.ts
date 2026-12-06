import { expect, type Page } from "@playwright/test";
import { openDebugger, openSettings } from "../ui";
import { test } from "./oodos";
import { atMonitor, BANNER, said } from "./ui";

// The OO-2 page's layout (docs/plans/oo2-web.md, W6). The page is the OO-1's layout with a wider front panel (24
// switches and lamps, and TOPRAM), the 65C816's registers in the debugger and no ROMs section in Settings; what those
// could push out of place is checked here: the page at 1280x860 (Chromium) and on a Retina Mac (WebKit, 1440x800 at
// 2x), the drawer beside it, and narrower windows down to a phone. The drawer's own behaviour, shared with the OO-1's
// page, is e2e/layout.spec.ts's.

/** The address lamps, A0-A23. */
const ADDRESS_LAMPS = Array.from({ length: 24 }, (_, i) => `.lamp[data-lamp="A${i}"]`).join(", ");

/** The page's width as laid out, and the widest thing's right edge: neither past the window. */
async function noSidewaysScroll(page: Page): Promise<void> {
  const width = page.viewportSize()!.width;
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(width);
}

/** Every one of `selector`'s boxes inside the window's width (and so not cut off by the panel's frame). */
async function allWithin(page: Page, selector: string, count: number): Promise<void> {
  const width = page.viewportSize()!.width;
  const boxes = await page.locator(selector).evaluateAll((es) => es.map((e) => e.getBoundingClientRect()).map((r) => [r.left, r.right, r.width]));
  expect(boxes, selector).toHaveLength(count);
  for (const [left, right, w] of boxes) {
    expect(w, selector).toBeGreaterThan(0);
    expect(left, selector).toBeGreaterThanOrEqual(0);
    expect(right, selector).toBeLessThanOrEqual(width + 0.5);
  }
}

test("the page fits its window: the 24-bit panel whole, A23 to A0 and the keyswitch in view, no sideways scroll", { tag: "@smoke" }, async ({ page }) => {
  await atMonitor(page);
  await noSidewaysScroll(page);
  await allWithin(page, ".rack .sr", 24);
  await allWithin(page, ADDRESS_LAMPS, 24);
  await allWithin(page, '.lamp[data-lamp="TOPRAM"]', 1);
  const rack = (await page.locator(".rack").boundingBox())!;
  const panel = (await page.getByTestId("panel-fit").boundingBox())!;
  expect(rack.x + rack.width).toBeLessThanOrEqual(panel.x + panel.width + 0.5); // the panel within its fitted box
  // The switches in order, none on top of the next: A23 leftmost, as on the machine.
  const xs = await page.locator(".rack .sr").evaluateAll((es) => es.map((e) => [Number((e as HTMLElement).dataset.bit), e.getBoundingClientRect().left, e.getBoundingClientRect().right]));
  xs.sort((a, b) => b[0] - a[0]);
  for (let i = 1; i < xs.length; i++) expect(xs[i][1], `switch ${xs[i][0]}`).toBeGreaterThanOrEqual(xs[i - 1][2] - 0.5);
  // The monitor above the panel, side by side with nothing: the screen's whole width in the window.
  const crt = (await page.getByTestId("crt").boundingBox())!;
  expect(crt.x).toBeGreaterThanOrEqual(0);
  expect(crt.x + crt.width).toBeLessThanOrEqual(page.viewportSize()!.width);
  // The key to RUN, the cold start, in view on arrival without scrolling: wholly at 1280x860; on the Retina Mac's
  // 800 px the panel's foot is below the fold, as on the OO-1's page (whose key is lower still there).
  await expect(page.getByTestId("keyswitch")).toBeInViewport({ ratio: page.viewportSize()!.height >= 860 ? 1 : 0.5 });
  const key = (await page.getByTestId("keyswitch").boundingBox())!;
  console.log(
    `OO-2 layout (${test.info().project.name}): panel scale ${await page.getByTestId("panel-fit").getAttribute("data-scale")}, rack ${Math.round(rack.width)} px, key at y ${Math.round(key.y)}`,
  );
  await page.screenshot({ path: `test-results/oo2-layout-${test.info().project.name}.png`, fullPage: true });
});

test("the drawer beside the page: Settings down to About, and the 65C816's registers, each within the window", async ({ page }) => {
  await atMonitor(page);
  const vh = page.viewportSize()!.height;
  const drawer = page.getByTestId("drawer");
  await openSettings(page);
  await drawer.evaluate((d) => (d.scrollTop = d.scrollHeight));
  const box = (await drawer.boundingBox())!;
  expect(Math.round(box.y + box.height)).toBeLessThanOrEqual(vh);
  const credits = (await page.getByTestId("credits").boundingBox())!;
  expect(credits.y + credits.height).toBeLessThanOrEqual(vh); // its last line in view
  await expect(page.getByTestId("credits-card")).toBeInViewport();
  await noSidewaysScroll(page);
  await openDebugger(page);
  await page.locator('[data-tab="cpu"]').click();
  // PBR:PC, C, X, Y, S, D, DBR and P, at their widths: none cut off at the drawer's edge.
  for (const reg of ["reg-pc", "reg-d", "reg-dbr", "flag-e"]) {
    const r = (await page.getByTestId(reg).boundingBox())!;
    const d = (await drawer.boundingBox())!;
    expect(r.x, reg).toBeGreaterThanOrEqual(d.x);
    expect(r.x + r.width, reg).toBeLessThanOrEqual(d.x + d.width + 0.5);
  }
  await noSidewaysScroll(page);
  await allWithin(page, ".rack .sr", 24); // the page beside it still holds the whole panel
  await page.keyboard.press("Escape");
  await expect(drawer).toBeHidden();
});

test("the strip: an empty slot says so, and its link opens Settings at the SD card (the OO-2's page has no ROMs)", async ({ page }) => {
  await atMonitor(page);
  const strip = page.getByRole("region", { name: "Machine status and media" });
  await expect(strip.locator(".strip-text")).toHaveText(/^OO-2 · VGA 640×480 · RUNNING · \d+\.\d\d MHz$/, { useInnerText: true });
  await expect(page.getByTestId("no-media")).toHaveText("No disk or card in. Load in Settings");
  await page.getByTestId("load-in-settings").click();
  await expect(page.getByTestId("settings")).toBeVisible();
  await expect(page.locator("#set-sd")).toBeFocused();
  await expect(page.locator("#set-sd")).toBeInViewport();
  await page.keyboard.press("Escape");
  await expect(page.getByTestId("load-in-settings")).toBeFocused();
});

for (const [width, height] of [
  [1024, 900],
  [768, 900],
  [390, 844],
]) {
  test(`at ${width}px the 24-bit panel is scaled to fit: no sideways scroll, every switch and the key in reach`, async ({ page }) => {
    await page.setViewportSize({ width, height });
    await atMonitor(page);
    await expect(said(page)).toContainText(BANNER);
    await noSidewaysScroll(page);
    await allWithin(page, ".rack .sr", 24);
    await allWithin(page, ADDRESS_LAMPS, 24);
    await allWithin(page, '[data-testid="keyswitch"]', 1);
    const scale = Number(await page.getByTestId("panel-fit").getAttribute("data-scale"));
    console.log(`OO-2 layout at ${width}px (${test.info().project.name}): panel scale ${scale}`);
    if (width <= 768) expect(scale).toBeLessThan(1); // too wide for these unscaled
    if (width === 390) {
      // The keyswitch is the only way to start the machine: its touch area isn't scaled down with the panel.
      const key = (await page.getByTestId("keyswitch").boundingBox())!;
      expect(Math.min(key.width, key.height)).toBeGreaterThanOrEqual(43.9);
    }
  });
}
