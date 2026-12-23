import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { gunzipSync } from "node:zlib";
import { expect, test as base, type Page } from "@playwright/test";
import { BOOT_BOUND, powerOn } from "../ui";

// The OO-2 page's helpers for OODOS (docs/plans/oo2-web.md, W3 and W5): the page's own card, the splash waited out,
// and the shell's prompt. The page fetches OODOS's card from the site and checks its sha256s (W5); which card is
// src/oo2-card.json's. Here the page is given the published card from build/cards/, fetched there once and checked
// by tools/fetch_oo2_card.py: no test reaches the site (or needs its CORS), and no card is committed. Against a
// published page (OO2_BASE_URL) the page fetches the real one.

const repo = fileURLToPath(new URL("../../../../../", import.meta.url));

/** The card the page loads: src/oo2-card.json, the one place it is named. */
export const CARD: { url: string; gzipSha256: string; imageSha256: string } = JSON.parse(readFileSync(new URL("../../src/oo2-card.json", import.meta.url), "utf8"));
/** Its name in the slot: the published file's, without .gz (as src/machine.ts names it). */
export const CARD_NAME = CARD.url.slice(CARD.url.lastIndexOf("/") + 1).replace(/\.gz$/, "");
/** Its OODOS version, from the folder its URL names (".../oodos/<version>/..."): not typed again here. */
export const OODOS_VERSION = CARD.url.split("/").at(-2) ?? "";

/** The card as published (.img.gz), fetched (once) and checked by the tool, which prints its path. */
let zipped: Buffer | null = null;
export function oodosCardGz(): Buffer {
  zipped ??= readFileSync(execFileSync("python3", ["-I", `${repo}tools/fetch_oo2_card.py`], { encoding: "utf8" }).trim());
  return zipped;
}
/** The card's image, unzipped. */
export const oodosCard = (): Buffer => gunzipSync(oodosCardGz());

/**
 * The OO-2's specs' `test`: on a page served from this computer, its requests to the assets site are answered here,
 * the card's by the local copy and any other refused, so nothing leaves this computer. A published page (staging, or
 * the site) fetches the real card, its CORS and all. `cardFetches()` counts the page's requests for the card.
 */
export const test = base.extend<{ cardFetches: () => number }>({
  cardFetches: [
    async ({ page, baseURL }, use) => {
      if (/^http:\/\/(127\.0\.0\.1|localhost)[:/]/.test(baseURL ?? "")) {
        await page.route("https://assets.oneoffendeavors.com/**", (r) => r.abort());
        await page.route(CARD.url, (r) =>
          r.fulfill({ body: oodosCardGz(), contentType: "application/gzip", headers: { "access-control-allow-origin": "*" } }),
        );
      }
      let n = 0;
      page.on("request", (r) => void (r.url() === CARD.url && ++n));
      await use(() => n);
    },
    { auto: true },
  ],
});

/** OODOS 2.x's shell prompt at the system volume's root (the User's Guide, chapter 1). */
export const PROMPT = "SYSTEM:/> ";

const escaped = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
/** VER's answer after the prompt and VER typed: the card's OODOS at any build, then the ROM's BIOS and the shell. */
export const VER_ANSWER = new RegExp(
  `${escaped(PROMPT)}VER\nOODOS ${escaped(OODOS_VERSION)} build \\d+\nROM BIOS \\d+\\.\\d+\nOOShell \\d+`,
);
/** VER's first line: the card's OODOS, any build. */
export const VER_LINE = new RegExp(`OODOS ${escaped(OODOS_VERSION)} build \\d+`);

/** The screen as text: COM1's, on Terminal (OODOS says everything on COM1 and the screen alike). */
export const said = (page: Page) => page.getByTestId("crt-text");

/** The screen's text, read from the video card (the page's read-only hook, main.ts): its rows, '\n' after each. */
export const screenText = (page: Page): Promise<string> =>
  page.evaluate(() => (window as unknown as { ooeScreenText: () => string }).ooeScreenText());

/**
 * What the screen shows, as toContainText() checks an element's text: a string with its runs of white space taken
 * as one (as Playwright does), or a pattern as it is. Since OODOS 2.13 COM1 is a terminal of its own and no longer
 * shows the screen's text, so what is typed on Display is answered here, not on COM1 (said()).
 */
export async function onScreen(page: Page, expected: string | RegExp, { timeout = 20_000 } = {}): Promise<void> {
  const flat = (s: string) => s.replace(/\s+/g, " ").trim();
  await expect
    .poll(async () => {
      const text = await screenText(page);
      return typeof expected === "string" ? flat(text).includes(flat(expected)) : expected.test(text);
    }, { message: `the screen shows ${expected}`, timeout })
    .toBe(true);
}

/** The page's own card in the slot, the machine still off: fetched and checked by the page. */
export async function cardIn(page: Page): Promise<void> {
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await expect(page.getByTestId("sd-name")).toHaveText(CARD_NAME, { timeout: 15_000 });
}

/**
 * The video card's splash: on at power-on, covering Display, then off, the BIOS's screen under it (the page's
 * data-splash, from SPLASH bit 0). The OO-2's prompt comes on COM1 long before: about frame 17, under a 5 s splash.
 */
export async function pastSplash(page: Page): Promise<void> {
  const glass = page.getByTestId("crt");
  await expect(glass).toHaveAttribute("data-splash", "on", { timeout: 15_000 });
  await expect(glass).toHaveAttribute("data-splash", "off", { timeout: BOOT_BOUND });
}

/** Power on with the page's card in, wait out the splash, and OODOS's prompt; the screen on Display, keyed. */
export async function bootOodos(page: Page): Promise<void> {
  await page.goto("./");
  await cardIn(page);
  await powerOn(page);
  await pastSplash(page);
  await expect(said(page)).toContainText(PROMPT, { timeout: 60_000 });
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga");
  await page.getByTestId("crt").click();
}

/** Lit VGA pixels in each of the 30 text rows (16 lines of 640), sampled every other pixel, off the canvas. */
export function litRows(page: Page): Promise<number[]> {
  return page.evaluate(() => {
    const c = document.querySelector<HTMLCanvasElement>("[data-testid=crt] canvas")!;
    const k = c.width / 640;
    const rows: number[] = [];
    for (let row = 0; row < 30; ++row) {
      const d = c.getContext("2d")!.getImageData(0, row * 16 * k, 640 * k, 16 * k).data;
      let n = 0;
      for (let i = 0; i < d.length; i += 4 * k) if (d[i] + d[i + 1] + d[i + 2] > 150) n++;
      rows.push(n);
    }
    return rows;
  });
}
