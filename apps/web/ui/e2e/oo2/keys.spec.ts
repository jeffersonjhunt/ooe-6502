import { expect, type Page } from "@playwright/test";
import { cyclesPass, keysTaken } from "../ui";
import { bootOodos, litRows, onScreen, PROMPT, said, test, VER_ANSWER, VER_LINE } from "./oodos";

// The OO-2's keyboard on Display: the USB card's (revision 2 with firmware 1.2, in the page's kit), into its OODOS's
// shell; and the key strip's Break, OODOS 2.x's, which a Mac's keyboard has no key for (docs/plans/oo2-web.md, W3).

test("typed on Display, OODOS's shell answers: letters come as typed", { tag: "@smoke" }, async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  await page.keyboard.type("VER");
  await page.keyboard.press("Enter");
  await onScreen(page, VER_ANSWER);
  // Capitals and small letters as typed: the page and the card keep no Caps Lock.
  await page.keyboard.type("ECHO hi");
  await page.keyboard.press("Enter");
  await onScreen(page, `${PROMPT}ECHO hi\nhi`);
});

test("Break under the screen ends the running shell, which starts again; twice within a second is the ROM's monitor", async ({ page }) => {
  test.setTimeout(90_000);
  await bootOodos(page);
  const brk = page.getByTestId("key-Pause");
  await expect(brk).toBeVisible(); // on Display's VGA picture, after Ins
  await expect(brk).toHaveText("Break");
  // A line half typed, then Break: the shell (SYSTEM:/System/SHELL.816, the program running) is ended, OODOS says
  // so and starts it again, the keys typed ahead thrown away (the User's Guide, chapter 1, "Break").
  await page.keyboard.type("DIR");
  await onScreen(page, `${PROMPT}DIR`, { timeout: 10_000 });
  await brk.click();
  await onScreen(page, `${PROMPT}DIR\nOODOS: Break (another within a second: the ROM's monitor)\n${PROMPT}`);
  await expect(page.getByTestId("crt")).toBeFocused(); // the strip doesn't take the keyboard
  // The shell answers again, so the line was dropped.
  await page.keyboard.type("VER");
  await page.keyboard.press("Enter");
  await onScreen(page, VER_LINE);
  // Twice within a second: the volumes synced, then the ROM's monitor.
  await brk.click();
  await brk.click();
  await expect(said(page)).toContainText("OODOS: Break twice: to the ROM's monitor", { timeout: 20_000 });
  await expect(said(page)).toHaveText(/\*$/, { timeout: 20_000 });
});

// A Mac's Command- and Option-arrows in EDIT (crt/usb-keyboard.ts, arrowPress), as the Mac app sends them: ⌘→ is End,
// ⌘← Home, ⌥→ and ⌥← a word right and left (Ctrl+→ and Ctrl+←). Only on a Mac: the platform is given to the page
// before it loads (navigator.platform, which it reads once). The cursor's place is read from EDIT's status line
// ("Line: 1 Col: 44"), the last row; its clock, at the right end, is left out. The screen is read as the video card
// holds it (main.ts's test hook): each cell's character and colours, with no cursor's blink, which is the card's drawing.

/** A text row's cells, columns `from` to `to` (negative: from the right), a string a cell: its character and attribute. */
async function cells(page: Page, row: number, from = 0, to = -1): Promise<string[]> {
  const all = await page.evaluate(() => (window as unknown as { ooeTest: { cells(): number[] } }).ooeTest.cells());
  const [cols, rows] = all;
  const r = row < 0 ? rows + row : row;
  const out: string[] = [];
  for (let c = from < 0 ? cols + from : from; c <= (to < 0 ? cols + to : to); ++c) out.push(`${all[2 + (r * cols + c) * 2]}.${all[3 + (r * cols + c) * 2]}`);
  return out;
}
/** The rows of the screen (37 at 800 x 600). */
const rows = async (page: Page) => (await page.evaluate(() => (window as unknown as { ooeTest: { cells(): number[] } }).ooeTest.cells()))[1];

/** The program's span to finish with a key it has taken: a tenth of a second of the machine's time at Native (10.23 MHz). */
const SETTLE = 1_023_000;

/**
 * The status line without its clock (its last 20 columns), at rest: every key taken (keysTaken), then read until two
 * reads a SETTLE of the machine's time apart agree, so EDIT has finished with them.
 */
async function status(page: Page): Promise<string[]> {
  await keysTaken(page, { fifo: true });
  let last = await cells(page, -1, 0, -21);
  for (;;) {
    await cyclesPass(page, SETTLE);
    const now = await cells(page, -1, 0, -21);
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
 * A chord as a person makes it: the modifier down and taken by the machine first, then the arrow, taken by EDIT while
 * the modifier is still down (pressed together, Alt's press and release could both fall between two of EDIT's looks),
 * then the modifier let go.
 */
async function chord(page: Page, modifier: "Meta" | "Alt", key: string): Promise<void> {
  await page.keyboard.down(modifier);
  await keysTaken(page, { fifo: true });
  await page.keyboard.press(key);
  await keysTaken(page, { fifo: true });
  await page.keyboard.up(modifier);
}
const taken = (page: Page) => page.evaluate(() => (window as unknown as { taken: string[] }).taken);

/** EDIT on a new file, a line typed, the cursor at its start. @returns the status line there (Col: 1, and modified) */
async function editLine(page: Page): Promise<string[]> {
  await bootOodos(page);
  await page.keyboard.type("EDIT ARROWS.TXT");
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
  const menuBar = await cells(page, 1);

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
  expect((await cells(page, 1)).join(), "⌥→ lit EDIT's menu bar: Alt reached it as a tap").toBe(menuBar.join());
  await chord(page, "Alt", "ArrowLeft");
  await expect.poll(async () => (await status(page)).join(), { timeout: 10_000 }).toBe(start.join());
  expect((await cells(page, 1)).join()).toBe(menuBar.join());

  // The page took every one of them from the browser.
  expect((await taken(page)).filter((t) => t.includes("+"))).toEqual([
    "Meta+ArrowRight:true", "Meta+ArrowLeft:true", "Alt+ArrowRight:true", "Alt+ArrowLeft:true",
  ]);
});

/** The text area's cells, row 2 to the row above the status line, at rest (status()). */
async function textArea(page: Page): Promise<string[]> {
  await status(page);
  const last = (await rows(page)) - 2;
  const out: string[] = [];
  for (let r = 2; r <= last; ++r) out.push(...(await cells(page, r)));
  return out;
}
/** The text area's cells that differ between two reads. */
const differ = (a: string[], b: string[]) => a.flatMap((c, i) => (c !== b[i] ? [i] : []));
/** A chord of several modifiers, each down and taken in order first (as chord()), then the arrow, then let go. */
async function chordOf(page: Page, modifiers: string[], key: string): Promise<void> {
  for (const m of modifiers) {
    await page.keyboard.down(m);
    await keysTaken(page, { fifo: true });
  }
  await page.keyboard.press(key);
  await keysTaken(page, { fifo: true });
  for (const m of [...modifiers].reverse()) await page.keyboard.up(m);
}

// ⌥⇧→ arrives as Alt+Shift+→ on a Mac, as on Linux: what a PC keyboard sends, and what EDIT's Compare copies a
// difference across with (OODOS 2.8 on; the page's is 2.13), as the Mac app sends it by default. Outside Compare, as here,
// EDIT has no use for it: it leaves the line as it was. (2.7's D-Flat also took the Alt let go as a tap and lit the
// menu bar, which the Escape below shuts; 2.8's and later don't, so the Escape changes nothing there.) Were it Ctrl+Shift+→, a
// word would be selected and the cursor past it. A real Ctrl+Shift+→ then does select the word, so the check could
// see one.
for (const [platform, where] of [["MacIntel", "on a Mac"], ["Linux x86_64", "not on a Mac"]]) {
  test(`${where}, in EDIT, ⌥⇧→ (Alt+Shift+→) goes as Alt+Shift+→, not as Ctrl+Shift+→: no word selected`, async ({ page }) => {
    test.setTimeout(150_000);
    await onPlatform(page, platform);
    const start = await editLine(page);
    const menuBar = await cells(page, 1);
    const before = await textArea(page);

    await chordOf(page, ["Alt", "Shift"], "ArrowRight");
    await status(page); // the arrow taken and EDIT done with it: had it gone as Ctrl+Shift+→, it shows now
    await page.keyboard.press("Escape"); // the menu bar shut, had a D-Flat lit it (2.7's did)
    await expect.poll(async () => (await cells(page, 1)).join(), { timeout: 10_000 }).toBe(menuBar.join());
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
  await status(page); // every key that reached the machine taken, and EDIT done with them: one gone there shows now
  expect((await status(page)).join()).toBe(start.join());
  expect((await taken(page)).filter((t) => t.includes("+"))).toEqual(["Meta+ArrowRight:false", "Meta+ArrowDown:false"]);
});
