import { expect } from "@playwright/test";
import { bootOodos, litRows, onScreen, PROMPT, said, test, VER_LINE } from "./oodos";

// Display on the OO-2: the protocol video card's 640x480 frame, which W1's bindings give the page with its CTRL and
// SPLASH (docs/plans/oo2-web.md, W3). The splash covers it at power-on; then the BIOS's text layer, where OODOS 2.13
// says what it says on COM1 too.

test("power-on: the splash on Display, then OODOS's text on it, and what is typed and answered", async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page); // the splash seen on and off (data-splash), the prompt on COM1, Display showing
  // OODOS 2.13's card starts in 800 x 600 (its /System/Startup's MODE 1), and the label under the screen follows it.
  await expect(page.getByTestId("mon-label")).toHaveText("DISPLAY · VGA 800×600 · US KEYBOARD", { useInnerText: true });
  await expect(page.getByTestId("mon-label")).toHaveAttribute("title", /Caps Lock on from power-up/);
  // The boot's lines lit, a text row each, from the second row: the screen isn't blank, and not the splash's.
  const lines = ((await said(page).textContent()) ?? "").split("\n").length;
  let before: number[] = [];
  await expect
    .poll(async () => (before = await litRows(page)).filter((n) => n > 0).length, { timeout: 10_000 })
    .toBeGreaterThan(15);
  const lit = (rows: number[]) => rows.filter((n) => n > 0).length;
  console.log(`OO-2 screen: ${lit(before)} text rows lit, COM1 ${lines} lines`);
  // VER and its answer's lines: rows lit that weren't.
  await page.keyboard.type("ver");
  await page.keyboard.press("Enter");
  await onScreen(page, new RegExp(`${PROMPT}VER\n${VER_LINE.source}`)); // typed on Display: the screen's terminal answers
  await expect.poll(async () => lit(await litRows(page)), { timeout: 10_000 }).toBeGreaterThanOrEqual(lit(before) + 2);
  await page.screenshot({ path: `test-results/oo2-oodos-${test.info().project.name}.png` });
});
