import { readFileSync } from "node:fs";
import { gzipSync } from "node:zlib";
import { expect } from "@playwright/test";
import { openSettings, powerOn } from "../ui";
import { bootOodos, CARD, CARD_NAME, cardIn, oodosCard, PROMPT, said, test } from "./oodos";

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
  await page.keyboard.type("ver"); // Caps Lock is on from power-up: VER
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText(`${PROMPT}VER\nOODOS 2.`, { timeout: 20_000 });
  await page.keyboard.type("dir");
  await page.keyboard.press("Enter");
  // The system volume's root: its System folder, then the count.
  await expect(said(page)).toContainText(`${PROMPT}DIR\n`, { timeout: 20_000 });
  await expect(said(page)).toHaveText(/DIR\n(.*\n)*SYSTEM\/.*\n(.*\n)*\d+ files?, \d+ bytes; \d+ folders?\n/i, { timeout: 20_000 });
});

test("Save gives the card back with the machine's writes", async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  await page.keyboard.type("mkdir w5");
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText(`${PROMPT}MKDIR W5\n${PROMPT}`, { timeout: 20_000 });
  await page.keyboard.type("dir");
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText("W5/", { timeout: 20_000 });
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
  await expect(said(page)).toContainText("SD: no card", { timeout: 20_000 });
  await expect(said(page)).toHaveText(/\*$/, { timeout: 20_000 });
});
