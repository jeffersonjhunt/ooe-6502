import { expect } from "@playwright/test";
import { mouseButtons } from "../ui";
import { bootOodos, litRows, test } from "./oodos";

// The OO-2's mouse on Display, in a program that reads it: EDIT, OODOS 2.x's D-Flat editor. EDIT puts the USB card's
// mouse in absolute mode and draws its pointer, a sprite, where the card says the mouse is; the page gives the card the
// host's pointer (main.ts, usbMouseTo), so the host's pointer moves EDIT's, and a click lands where it points. The
// screen's rows are read as lit pixels (oodos.ts's litRows): EDIT's desktop is the same pattern on every row, so a row
// the pointer is on has more lit than one it isn't, and a menu dropped over rows lights them.

test("in EDIT the host's pointer is the program's: its pointer follows, and a click on File opens the menu", async ({ page }) => {
  // On WebKit the emulator runs a few times slower, and D-Flat reads the buttons' state when it polls (as a PC's mouse
  // driver gives it): a press and release both between two polls is no click there. Chromium's run is the guard.
  test.skip(test.info().project.name === "oo2-webkit", "a person's click can fall between EDIT's polls at WebKit's speed");
  test.setTimeout(120_000);
  await bootOodos(page);
  const glass = page.getByTestId("crt");
  const box = (await page.locator("[data-testid=crt] canvas").boundingBox())!;
  // A text cell's place on the page (80 x 30 cells of 8 x 16 pixels), a few pixels into it.
  const cell = (col: number, row: number) => ({ x: box.x + ((col * 8 + 3) / 640) * box.width, y: box.y + ((row * 16 + 3) / 480) * box.height });
  // Onto it from a few pixels off, so the card is sent a move even if the pointer is already there.
  const moveTo = async (col: number, row: number) => {
    const at = cell(col, row);
    await page.mouse.move(at.x - 4, at.y - 4);
    await page.mouse.move(at.x, at.y);
  };
  await page.keyboard.type("EDIT");
  await page.keyboard.press("Enter");
  // EDIT takes the mouse in absolute mode: the page hides the host's pointer over the screen, as EDIT draws its own.
  await expect
    .poll(async () => (await moveTo(40, 10), glass.getAttribute("data-pointer")), { timeout: 30_000 })
    .toBe("machine");
  // EDIT's screen: the title and menu bar at the top, the status line at the bottom.
  await expect.poll(async () => (await litRows(page))[29], { timeout: 30_000 }).toBeGreaterThan(0);
  // The pointer at row 10, then at row 20: the row it is on is lit beyond the empty one two rows above it, and the row
  // it left is as that one again.
  await moveTo(40, 10);
  await expect.poll(async () => { const r = await litRows(page); return r[10] - r[8]; }, { timeout: 10_000 }).toBeGreaterThan(0);
  await moveTo(60, 20);
  await expect.poll(async () => { const r = await litRows(page); return [r[20] > r[18], r[10] === r[8]]; }, { timeout: 10_000 }).toEqual([true, true]);
  // A click on File, the menu bar's first word (row 1), drops its menu over the rows under it, and Escape closes it.
  const before = await litRows(page);
  await moveTo(5, 1);
  await page.mouse.down();
  // Held until the press is in the USB card's MBTN, where D-Flat's poll reads it: the card then holds the release back
  // until the machine has read MBTN since the press (usb_card.h), so the click is the program's however late it looks.
  await expect.poll(() => mouseButtons(page)).toBe(1);
  await page.mouse.up();
  await expect.poll(async () => (await litRows(page))[4] - before[4], { timeout: 10_000 }).toBeGreaterThan(0);
  await page.keyboard.press("Escape");
  await expect.poll(async () => (await litRows(page))[4] - before[4], { timeout: 10_000 }).toBe(0);
});
