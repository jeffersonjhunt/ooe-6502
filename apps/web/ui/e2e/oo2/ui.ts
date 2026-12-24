import { expect, type Page } from "@playwright/test";
import { BOOT_BOUND, powerOn } from "../ui";

// The OO-2 page's helpers for its ROM's monitor (docs/plans/oo2-web.md, W6): the slot left empty (?sd=empty), so
// the BIOS says "SD: no card" and goes to its monitor on COM1, the Terminal. OODOS's are in oodos.ts.

export { powerOn };

/** The BIOS's banner, whichever kit the page embeds. */
export const BANNER = /OO-2 BIOS \d+\.\d+/;

/** The screen as text: COM1's, on Terminal. */
export const said = (page: Page) => page.getByTestId("crt-text");

/** The monitor's prompt, `*`, at the end of the Terminal, after the banner. */
export async function atPrompt(page: Page): Promise<void> {
  await expect(said(page)).toContainText(BANNER, { timeout: BOOT_BOUND });
  await expect(said(page)).toHaveText(/\*$/, { timeout: BOOT_BOUND });
}

/** A first visit with the slot empty, the key turned to RUN, and the monitor's `*`. */
export async function atMonitor(page: Page, { clear = true }: { clear?: boolean } = {}): Promise<void> {
  await page.goto("./?sd=empty");
  if (clear) {
    await page.evaluate(() => localStorage.clear());
    await page.reload();
  }
  await powerOn(page);
  await atPrompt(page);
}

/** A line typed on Terminal (COM1: what is typed is sent as it is, no Caps Lock), then Return. */
export async function typeLine(page: Page, line: string): Promise<void> {
  const crt = page.getByTestId("crt");
  if ((await crt.getAttribute("data-scene")) !== "text") {
    await page.getByRole("button", { name: "Terminal" }).click();
    await expect(crt).toHaveAttribute("data-scene", "text");
  }
  await crt.click();
  await page.keyboard.type(line);
  await page.keyboard.press("Enter");
}

/** The CSS brightness of a lamp, 0 to 1. */
export const lamp = (page: Page, name: string) =>
  page.locator(`.lamp[data-lamp="${name}"]`).evaluate((e) => Number((e as HTMLElement).style.getPropertyValue("--b") || 0));
