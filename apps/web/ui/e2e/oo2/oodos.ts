import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { gunzipSync } from "node:zlib";
import { expect, type Page } from "@playwright/test";
import { powerOn } from "../ui";

// The OO-2 page's helpers for OODOS 2.0 (docs/plans/oo2-web.md, W3): the card in the slot, the splash waited out,
// and the shell's prompt. The card is the published one, fetched once into build/cards/ by tools/fetch_oo2_card.py
// (which checks its sha256s): no test fetches it from the page, and none is committed. W5 gives the page the card
// itself; until then a test puts it in the slot as a visitor's card.

const repo = fileURLToPath(new URL("../../../../../", import.meta.url));

/** The OODOS 2.0 card's image, unzipped: fetched (once) and checked by the tool, which prints its path. */
let image: Buffer | null = null;
export function oodosCard(): Buffer {
  if (!image) {
    const path = execFileSync("python3", ["-I", `${repo}tools/fetch_oo2_card.py`], { encoding: "utf8" }).trim();
    image = gunzipSync(readFileSync(path));
  }
  return image;
}

/** OODOS 2.x's shell prompt at the system volume's root (the User's Guide, chapter 1). */
export const PROMPT = "SYSTEM:/> ";

/** The screen as text: COM1's, on Terminal (OODOS says everything on COM1 and the screen alike). */
export const said = (page: Page) => page.getByTestId("crt-text");

/** The OODOS 2.0 card into the empty slot, the machine still off. */
export async function insertOodos(page: Page): Promise<void> {
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await page.getByTestId("sd-file").setInputFiles({ name: "oodos2-2.0.img", mimeType: "application/octet-stream", buffer: oodosCard() });
  await expect(page.getByTestId("sd-name")).toHaveText("oodos2-2.0.img");
}

/**
 * The video card's splash: on at power-on, covering Display, then off, the BIOS's screen under it (the page's
 * data-splash, from SPLASH bit 0). The OO-2's prompt comes on COM1 long before: about frame 17, under a 5 s splash.
 */
export async function pastSplash(page: Page): Promise<void> {
  const glass = page.getByTestId("crt");
  await expect(glass).toHaveAttribute("data-splash", "on", { timeout: 15_000 });
  await expect(glass).toHaveAttribute("data-splash", "off", { timeout: 30_000 });
}

/** Power on with the card in, wait out the splash, and OODOS's prompt; the screen on Display, keyed. */
export async function bootOodos(page: Page): Promise<void> {
  await page.goto("./");
  await insertOodos(page);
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
