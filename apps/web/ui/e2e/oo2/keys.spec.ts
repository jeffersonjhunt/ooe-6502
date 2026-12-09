import { expect } from "@playwright/test";
import { bootOodos, PROMPT, said, test } from "./oodos";

// The OO-2's keyboard on Display: the USB card's (revision 2 with firmware 1.1, in kit oo2/0.12), into OODOS 2.3.1's
// shell; and the key strip's Break, OODOS 2.x's, which a Mac's keyboard has no key for (docs/plans/oo2-web.md, W3).

test("typed on Display, OODOS's shell answers: Caps Lock is on from power-up, so ver comes as VER", { tag: "@smoke" }, async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  await page.keyboard.type("ver"); // no Shift: capitals, as the card's Caps Lock has them
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText(`${PROMPT}VER\nOODOS 2.3.1 build 41; ROM BIOS 0.12; the shell 5`, { timeout: 20_000 });
  // Shift held gives the small letters (names are taken in either case).
  await page.keyboard.type("echo ");
  await page.keyboard.down("Shift");
  await page.keyboard.type("hi");
  await page.keyboard.up("Shift");
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText(`${PROMPT}ECHO hi\nhi`, { timeout: 20_000 });
});

test("Break under the screen ends the running shell, which starts again; twice within a second is the ROM's monitor", async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  const brk = page.getByTestId("key-Pause");
  await expect(brk).toBeVisible(); // on Display's VGA picture, after Ins
  await expect(brk).toHaveText("Break");
  // A line half typed, then Break: the shell (SYSTEM:/System/SHELL.816, the program running) is ended, OODOS says
  // so and starts it again, the keys typed ahead thrown away (the User's Guide, chapter 1, "Break").
  await page.keyboard.type("dir");
  await expect(said(page)).toContainText(`${PROMPT}DIR`, { timeout: 10_000 });
  await brk.click();
  await expect(said(page)).toContainText(`${PROMPT}DIR\nOODOS: Break (another within a second: the ROM's monitor)\n${PROMPT}`, { timeout: 20_000 });
  await expect(page.getByTestId("crt")).toBeFocused(); // the strip doesn't take the keyboard
  // The shell answers again, so the line was dropped.
  await page.keyboard.type("ver");
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText("OODOS 2.3.1 build 41", { timeout: 20_000 });
  // Twice within a second: the volumes synced, then the ROM's monitor.
  await brk.click();
  await brk.click();
  await expect(said(page)).toContainText("OODOS: Break twice: to the ROM's monitor", { timeout: 20_000 });
  await expect(said(page)).toHaveText(/\*$/, { timeout: 20_000 });
});
