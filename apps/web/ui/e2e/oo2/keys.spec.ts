import { expect, type Page } from "@playwright/test";
import { bootOodos, litRows, PROMPT, said, test } from "./oodos";

// The OO-2's keyboard on Display: the USB card's (revision 2 with firmware 1.1, in kit oo2/0.12), into OODOS 2.11's
// shell; and the key strip's Break, OODOS 2.x's, which a Mac's keyboard has no key for (docs/plans/oo2-web.md, W3).

test("typed on Display, OODOS's shell answers: Caps Lock is on from power-up, so ver comes as VER", { tag: "@smoke" }, async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  await page.keyboard.type("ver"); // no Shift: capitals, as the card's Caps Lock has them
  await page.keyboard.press("Enter");
  await expect(said(page)).toContainText(`${PROMPT}VER\nOODOS 2.11 build 69\nROM BIOS 0.12\nOOShell 14`, { timeout: 20_000 });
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
  await expect(said(page)).toContainText("OODOS 2.11 build 69", { timeout: 20_000 });
  // Twice within a second: the volumes synced, then the ROM's monitor.
  await brk.click();
  await brk.click();
  await expect(said(page)).toContainText("OODOS: Break twice: to the ROM's monitor", { timeout: 20_000 });
  await expect(said(page)).toHaveText(/\*$/, { timeout: 20_000 });
});

// A Mac's Command- and Option-arrows in EDIT (crt/usb-keyboard.ts, arrowPress), as the Mac app sends them: ⌘→ is End,
// ⌘← Home, ⌥→ and ⌥← a word right and left (Ctrl+→ and Ctrl+←). Only on a Mac: the platform is given to the page
// before it loads (navigator.platform, which it reads once). The cursor's place is read from EDIT's status line
// ("Line: 1 Col: 44"), row 29, as each cell's pixels off the canvas; its clock, at the right end, is left out.

/** Each cell's pixels in a text row, columns `from` to `to`, hashed, a string a cell: the same text and colours, the same strings. */
function cells(page: Page, row: number, from: number, to: number): Promise<string[]> {
  return page.evaluate(
    ([row, from, to]) => {
      const c = document.querySelector<HTMLCanvasElement>("[data-testid=crt] canvas")!;
      const k = c.width / 640;
      const d = c.getContext("2d")!.getImageData(0, row * 16 * k, 640 * k, 16 * k).data;
      const out: string[] = [];
      for (let col = from; col <= to; ++col) {
        let h = 5381;
        for (let y = 0; y < 16; ++y)
          for (let x = 0; x < 8; ++x) {
            const i = ((y * k + (k >> 1)) * 640 * k + (col * 8 + x) * k + (k >> 1)) * 4;
            h = (h * 33 + ((d[i] >> 5) << 6 | (d[i + 1] >> 5) << 3 | d[i + 2] >> 5)) >>> 0;
          }
        out.push(h.toString(36));
      }
      return out;
    },
    [row, from, to],
  );
}

/** The status line without its clock, once two reads a quarter second apart agree. */
async function status(page: Page): Promise<string[]> {
  let last = await cells(page, 29, 0, 69);
  for (;;) {
    await page.waitForTimeout(250);
    const now = await cells(page, 29, 0, 69);
    if (now.join() === last.join()) return now;
    last = now;
  }
}

/** The page on a given platform, and whether the page took each key (preventDefault), in order. */
async function onPlatform(page: Page, platform: string): Promise<void> {
  await page.addInitScript((p) => {
    Object.defineProperty(Navigator.prototype, "platform", { get: () => p });
    const taken: string[] = [];
    (window as unknown as { taken: string[] }).taken = taken;
    window.addEventListener("keydown", (e) => {
      if (!e.key.startsWith("Arrow")) return;
      taken.push(`${e.metaKey ? "Meta+" : ""}${e.altKey ? "Alt+" : ""}${e.key}:${e.defaultPrevented}`);
    });
  }, platform);
}
/**
 * A chord as a person makes it: the modifier held a while first, as EDIT has polled the keyboard by then (pressed
 * together, Alt's press and release could both fall between two of EDIT's looks), then the arrow, then the modifier
 * let go.
 */
async function chord(page: Page, modifier: "Meta" | "Alt", key: string): Promise<void> {
  await page.keyboard.down(modifier);
  await page.waitForTimeout(300);
  await page.keyboard.press(key);
  await page.waitForTimeout(300);
  await page.keyboard.up(modifier);
}
const taken = (page: Page) => page.evaluate(() => (window as unknown as { taken: string[] }).taken);

/** EDIT on a new file, a line typed, the cursor at its start. @returns the status line there (Col: 1, and modified) */
async function editLine(page: Page): Promise<string[]> {
  await bootOodos(page);
  await page.keyboard.type("edit arrows.txt");
  await page.keyboard.press("Enter");
  await expect.poll(async () => (await litRows(page))[29], { timeout: 30_000 }).toBeGreaterThan(0); // the status line
  const empty = await status(page);
  await page.keyboard.type("the quick brown fox jumps over the lazy dog");
  await expect.poll(async () => (await status(page)).join(), { timeout: 20_000 }).not.toBe(empty.join()); // Col moved
  const typed = await status(page);
  await page.keyboard.press("Home");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).not.toBe(typed.join()); // Col: 1
  return status(page);
}

test("on a Mac, in EDIT, ⌘→ lands where End does and ⌘← where Home does; ⌥→ and ⌥← move a word, the menu bar shut", async ({ page }) => {
  test.setTimeout(150_000);
  await onPlatform(page, "MacIntel");
  const start = await editLine(page);
  const menuBar = await cells(page, 1, 0, 79);

  await chord(page, "Meta", "ArrowRight");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).not.toBe(start.join());
  const cmdRight = await status(page);
  await chord(page, "Meta", "ArrowLeft");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).toBe(start.join());
  await page.keyboard.press("End");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).toBe(cmdRight.join());
  await page.keyboard.press("Home");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).toBe(start.join());

  // Option's own Alt, let go with nothing between, would be a tap: D-Flat's F10, which lights the menu bar.
  await chord(page, "Alt", "ArrowRight");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).not.toBe(start.join());
  const word = await status(page);
  expect(word.join(), "⌥→ went to the line's end, not a word right").not.toBe(cmdRight.join());
  expect((await cells(page, 1, 0, 79)).join(), "⌥→ lit EDIT's menu bar: Alt reached it as a tap").toBe(menuBar.join());
  await chord(page, "Alt", "ArrowLeft");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).toBe(start.join());
  expect((await cells(page, 1, 0, 79)).join()).toBe(menuBar.join());

  // The page took every one of them from the browser.
  expect((await taken(page)).filter((t) => t.includes("+"))).toEqual([
    "Meta+ArrowRight:true", "Meta+ArrowLeft:true", "Alt+ArrowRight:true", "Alt+ArrowLeft:true",
  ]);
});

/** The text area's cells, rows 2 to 28, at rest; and which of them changed over about 1.5 s (the cursor's blink). */
async function textArea(page: Page): Promise<{ cells: string[]; blink: Set<number> }> {
  const read = async () => (await Promise.all([...Array(27).keys()].map((i) => cells(page, 2 + i, 0, 79)))).flat();
  const first = await read();
  const blink = new Set<number>();
  for (let n = 0; n < 6; ++n) {
    await page.waitForTimeout(250);
    (await read()).forEach((c, i) => c !== first[i] && blink.add(i));
  }
  return { cells: first, blink };
}
/** The text area's cells that differ between two reads, but those that blink in either. */
const differ = (a: { cells: string[]; blink: Set<number> }, b: { cells: string[]; blink: Set<number> }) =>
  a.cells.flatMap((c, i) => (c !== b.cells[i] && !a.blink.has(i) && !b.blink.has(i) ? [i] : []));
/** A chord of several modifiers, held in order a while first (as chord()), then the arrow, then let go. */
async function chordOf(page: Page, modifiers: string[], key: string): Promise<void> {
  for (const m of modifiers) {
    await page.keyboard.down(m);
    await page.waitForTimeout(150);
  }
  await page.waitForTimeout(150);
  await page.keyboard.press(key);
  await page.waitForTimeout(300);
  for (const m of [...modifiers].reverse()) await page.keyboard.up(m);
}

// ⌥⇧→ arrives as Alt+Shift+→ on a Mac, as on Linux: what a PC keyboard sends, and what EDIT's Compare copies a
// difference across with (OODOS 2.8 on; the page's is 2.11), as the Mac app sends it by default. Outside Compare, as here,
// EDIT has no use for it: it leaves the line as it was. (2.7's D-Flat also took the Alt let go as a tap and lit the
// menu bar, which the Escape below shuts; 2.8's and later don't, so the Escape changes nothing there.) Were it Ctrl+Shift+→, a
// word would be selected and the cursor past it. A real Ctrl+Shift+→ then does select the word, so the check could
// see one.
for (const [platform, where] of [["MacIntel", "on a Mac"], ["Linux x86_64", "not on a Mac"]]) {
  test(`${where}, in EDIT, ⌥⇧→ (Alt+Shift+→) goes as Alt+Shift+→, not as Ctrl+Shift+→: no word selected`, async ({ page }) => {
    test.setTimeout(150_000);
    await onPlatform(page, platform);
    const start = await editLine(page);
    const menuBar = await cells(page, 1, 0, 79);
    const before = await textArea(page);

    await chordOf(page, ["Alt", "Shift"], "ArrowRight");
    await page.waitForTimeout(1_000); // time for a key to show, had it gone as Ctrl+Shift+→ (well under a second)
    await page.keyboard.press("Escape"); // the menu bar shut, had a D-Flat lit it (2.7's did)
    await expect.poll(async () => (await cells(page, 1, 0, 79)).join(), { timeout: 10_000 }).toBe(menuBar.join());
    expect((await status(page)).join(), "⌥⇧→ moved the cursor: it went as Ctrl+Shift+→").toBe(start.join());
    expect(differ(before, await textArea(page)), "⌥⇧→ changed the text's cells: a word selected").toEqual([]);

    await chordOf(page, ["Control", "Shift"], "ArrowRight");
    await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).not.toBe(start.join());
    expect(differ(before, await textArea(page)).length, "Ctrl+Shift+→ selected nothing").toBeGreaterThanOrEqual(3);

    // The page took ⌥⇧→ from the browser (it went to the machine).
    expect((await taken(page)).filter((t) => t.includes("+"))).toEqual(["Alt+ArrowRight:true"]);
  });
}

test("not on a Mac, ⌘→ (Win+→) stays the browser's and the system's: EDIT's cursor doesn't move", async ({ page }) => {
  test.setTimeout(150_000);
  await onPlatform(page, "Linux x86_64");
  const start = await editLine(page);
  await chord(page, "Meta", "ArrowRight");
  await chord(page, "Meta", "ArrowDown");
  await page.waitForTimeout(1_000); // time for a key to show, had it gone (well under a second)
  expect((await status(page)).join()).toBe(start.join());
  expect((await taken(page)).filter((t) => t.includes("+"))).toEqual(["Meta+ArrowRight:false", "Meta+ArrowDown:false"]);
});
