import { expect, type Page } from "@playwright/test";

// The drawer's two panels, and the controls that live in them: the
// debugger's tabs, and Settings' media rows and phosphor. And the keyswitch,
// which the page starts at OFF.

/**
 * Turn the key to RUN, once the core is open (the strip says POWER OFF): the page starts the machine off, and a
 * cold start is the visitor's turn of the key. Then the splash on the screen, unless `splash: false` (a BIOS
 * that shows none).
 */
export async function powerOn(page: Page, { splash = true }: { splash?: boolean } = {}): Promise<void> {
  const key = page.getByTestId("keyswitch");
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await expect(key).toHaveAttribute("data-pos", "off");
  await key.click();
  await expect(key).toHaveAttribute("data-pos", "run");
  // The splash on the screen: the machine's switch to Display at power-on is behind us, so a screen picked next
  // (onTerminal) holds. Picked before the splash's first frame, the splash would take it back (ui/screen.ts).
  if (splash) await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga", { timeout: 15_000 });
}

/** Show the debugger (it starts closed on a first visit). */
export async function openDebugger(page: Page): Promise<void> {
  const button = page.getByTestId("tb-debugger");
  if ((await button.getAttribute("aria-pressed")) !== "true") await button.click();
  await expect(page.getByTestId("debugger")).toBeVisible();
}

/** Show Settings. */
export async function openSettings(page: Page): Promise<void> {
  const button = page.getByTestId("tb-settings");
  if ((await button.getAttribute("aria-pressed")) !== "true") await button.click();
  await expect(page.getByTestId("settings")).toBeVisible();
}

/** Pick a phosphor in Settings, Display, and close it again. */
export async function phosphor(page: Page, name: "Colour" | "P1" | "P3" | "P4"): Promise<void> {
  await openSettings(page);
  await page.getByTestId("settings").getByRole("button", { name, exact: true }).click();
  await page.getByTestId("settings-close").click();
}

/**
 * Wait out the boot splash and its sound: at power-on the BIOS (splash.s) has the video card cover the screen for
 * 5 s and the sound card's firmware play its boot sound (BOOTSOUND), which ends by itself. Right after the greeting,
 * the Devices tab shows both going, then both over, as test_bios waits for them; the drawer is left as it was.
 */
export async function pastSplash(page: Page): Promise<void> {
  const wasOpen = (await page.getByTestId("tb-debugger").getAttribute("aria-pressed")) === "true";
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const splash = page.getByTestId("dev-video").locator('[data-reg="Splash"]');
  const sound = page.getByTestId("dev-sound").locator('[data-reg="Store"]');
  await expect(splash).toContainText("playing"); // the splash covers the screen...
  await expect(sound).toContainText("boot sound"); // ...and the boot sound plays
  await expect(splash).toHaveText("$00  off", { timeout: 20_000 });
  await expect(sound).not.toContainText("boot sound", { timeout: 20_000 });
  if (!wasOpen) await page.getByTestId("tb-debugger").click();
  await expect(page.getByTestId("debugger")).toBeVisible({ visible: wasOpen });
}

/**
 * Pick Terminal by hand, for a test that types at the monitor or reads the serial line's screen. The page boots to
 * Display, where the keys are the USB card's: it makes characters from the keys pressed and Shift, so Playwright's
 * ":" (the ; key without Shift) arrives as ";". A pick holds until the machine next switches, and the BIOS's screen
 * doesn't switch it.
 */
export async function onTerminal(page: Page): Promise<void> {
  await page.getByRole("button", { name: "Terminal" }).click();
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "text");
  await expect(page.getByTestId("crt")).toBeFocused();
}

/** Bytes of the video card's own memory, by the Devices tab's Card memory (the debugger open on it). */
async function cardBytes(page: Page, addr: number, count: number): Promise<number[]> {
  const box = page.getByTestId("dev-vram");
  await box.getByTestId("vram-input").fill(`${addr.toString(16)} ${count}`);
  await box.getByTestId("vram-go").click();
  await expect(box.getByTestId("vram-dump")).toContainText(addr.toString(16).toUpperCase().padStart(6, "0"));
  const bytes: number[] = [];
  for (const line of ((await box.getByTestId("vram-dump").textContent()) ?? "").split("\n")) {
    const m = line.match(/^[0-9A-F]{6} {2}((?:[0-9A-F]{2} ?)+)/);
    if (m) for (const b of m[1].trim().split(/\s+/)) bytes.push(parseInt(b, 16));
  }
  return bytes.slice(0, count);
}

/**
 * The VGA text screen as OODOS and GW-BASIC write it, read from card memory: layer 0's text at the base the Devices
 * tab names, 80 x 30 cells of a character and its attribute; each row as text, its trailing blanks cut.
 */
export async function vgaText(page: Page): Promise<string> {
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const layer = (await page.getByTestId("dev-video").locator('[data-reg="Layer 0"]').textContent()) ?? "";
  const base = parseInt(layer.match(/text \$([0-9A-F]{6})/)?.[1] ?? "002000", 16);
  const half = 80 * 30;
  const cells = [...(await cardBytes(page, base, half)), ...(await cardBytes(page, base + half, half))];
  const rows: string[] = [];
  for (let r = 0; r < 30; r++) {
    let s = "";
    for (let c = 0; c < 80; c++) {
      const ch = cells[(r * 80 + c) * 2];
      s += ch >= 0x20 && ch < 0x7f ? String.fromCharCode(ch) : ch === 0 ? " " : "~";
    }
    rows.push(s.replace(/\s+$/, ""));
  }
  return rows.join("\n");
}

/** Wait until the VGA text screen matches `re`. @returns the screen */
export async function untilVga(page: Page, re: RegExp, timeout = 60_000): Promise<string> {
  let last = "";
  await expect
    .poll(async () => re.test((last = await vgaText(page))), { timeout, intervals: [500, 700] })
    .toBe(true)
    .catch(() => {
      throw new Error(`the VGA screen never matched ${re}:\n${last}`);
    });
  return last;
}

/** Type on the screen's keyboard (the USB card's on Display) by a paste, as a visitor's paste is typed. */
export async function pasteOnScreen(page: Page, text: string): Promise<void> {
  await page.getByTestId("crt").evaluate((glass, t) => {
    const data = new DataTransfer();
    data.setData("text/plain", t);
    glass.dispatchEvent(new ClipboardEvent("paste", { clipboardData: data, bubbles: true, cancelable: true }));
  }, text);
}
