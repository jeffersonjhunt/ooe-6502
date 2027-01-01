import { readFileSync } from "node:fs";
import { gzipSync } from "node:zlib";
import { expect } from "@playwright/test";
import { BOOT_BOUND, openSettings, powerOn } from "../ui";
import { bootOodos, CARD, CARD_NAME, cardIn, onScreen, oodosCard, PROMPT, said, test } from "./oodos";

// The OO-2 page's own card (docs/plans/oo2-web.md, W5): the page fetches OODOS's card from the site at each visit and
// puts it in the slot only if its sha256s are the ones src/oo2-card.json pins. Here the page is given the published
// card from build/cards/ (oodos.ts), or, for the refusal, a card that isn't it. Break twice to the monitor is
// keys.spec.ts's, and ?sd=empty's "no card" boot.spec.ts's.

test("the page puts OODOS's card in by itself; power-on boots it to SYSTEM:/>, and VER and DIR answer", { tag: "@smoke" }, async ({ page, cardFetches }) => {
  test.setTimeout(90_000);
  await page.goto("./");
  await cardIn(page); // fetched and checked, with the machine off
  await openSettings(page);
  await expect(page.getByTestId("sd-note")).toContainText("OODOS's card, from this site and checked");
  await expect(page.getByTestId("sd-meta")).toHaveText(/^\d+ MB$/);
  expect(cardFetches()).toBe(1);
  await powerOn(page);
  await expect(said(page)).toContainText(PROMPT, { timeout: 60_000 }); // the User's Guide, chapter 1
  await page.getByTestId("crt").click();
  await page.keyboard.type("VER");
  await page.keyboard.press("Enter");
  await onScreen(page, `${PROMPT}VER\nOODOS 2.`);
  await page.keyboard.type("DIR");
  await page.keyboard.press("Enter");
  // The system volume's root: its System folder, then the count.
  await onScreen(page, `${PROMPT}DIR\n`);
  await onScreen(page, /DIR\n(.*\n)*SYSTEM\/.*\n(.*\n)*\d+ files?, \d+ bytes; \d+ folders?\n/i);
});

test("Save gives the card back with the machine's writes", async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  await page.keyboard.type("MKDIR W5");
  await page.keyboard.press("Enter");
  await onScreen(page, `${PROMPT}MKDIR W5\n${PROMPT}`);
  await page.keyboard.type("DIR");
  await page.keyboard.press("Enter");
  await onScreen(page, "W5/");
  await openSettings(page);
  await expect(page.getByTestId("sd-meta")).toContainText("changed since loaded", { timeout: 20_000 });
  const saving = page.waitForEvent("download");
  await page.getByTestId("sd-save").click();
  const saved = await saving;
  expect(saved.suggestedFilename()).toBe(CARD_NAME);
  const bytes = readFileSync((await saved.path())!);
  const card = oodosCard();
  expect(bytes.length).toBe(card.length); // the whole card
  expect(bytes.equals(card)).toBe(false); // with the folder made
  await expect(page.getByTestId("sd-meta")).not.toContainText("changed");
});

test("a card that isn't the one pinned stays out: the row says why, and power-on is the ROM's monitor", async ({ page }) => {
  test.setTimeout(60_000);
  // Served in place of the card: a gzip, but not the card's bytes (as a stale or tampered copy would be).
  await page.route(CARD.url, (r) =>
    r.fulfill({ body: gzipSync(Buffer.alloc(1 << 20)), contentType: "application/gzip", headers: { "access-control-allow-origin": "*" } }),
  );
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-note")).toHaveText(
    "OODOS's card didn't load, so power-on is the ROM's monitor: what came isn't the card published (its sha256 doesn't match)",
    { timeout: 15_000 },
  );
  await expect(page.getByTestId("sd-meta")).toHaveText("empty");
  await powerOn(page);
  await expect(said(page)).toContainText("SD: no card", { timeout: BOOT_BOUND });
  await expect(said(page)).toHaveText(/\*$/, { timeout: BOOT_BOUND });
});

// The CPU card section (ooe-6502 issue 114), on kit oo2/0.17's dual-816 card: it shows in Settings, and its CPU 1
// switch, On, fits the second CPU at the next power on, where OODOS starts it and its boot says so.
test("settings: the CPU card section shows, and its CPU 1 switch starts two CPUs", async ({ page }) => {
  test.setTimeout(90_000);
  await page.goto("./");
  await cardIn(page);
  await openSettings(page);
  await expect(page.getByTestId("settings-cpu")).toBeVisible();
  const on = page.getByTestId("cpu1-row").getByRole("button", { name: "On", exact: true });
  await on.click();
  await expect(on).toHaveAttribute("aria-pressed", "true");
  await powerOn(page);
  await expect(said(page)).toContainText(PROMPT, { timeout: 60_000 });
  await onScreen(page, /2 CPUs/);
});
