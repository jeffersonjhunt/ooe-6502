import { expect, test, type Page } from "@playwright/test";
import { BOOT_BOUND, onTerminal, openDebugger, openSettings, pasteOnScreen, powerOn, untilVga } from "./ui";
import { inKeyLoop, loadBiosLabels } from "./bios-labels";

// The demo card: the page puts it in the SD slot at every visit, so a power-on boots OODOS from it after the
// splash. A key during the splash is the Woz Monitor instead, and so is a power-on once it's ejected. The other
// specs open the page with ?sd=empty, for the monitor.

const GREETING = "BACKPLANE BIOS 0.26";
const BOOTING = "BOOTING THE SD CARD: A KEY FOR THE MONITOR";

async function command(page: Page, line: string) {
  await page.keyboard.type(line);
  await page.keyboard.press("Enter");
}

/**
 * Past the splash, and the BIOS's monitor waiting for a key: the splash over (the glass's data-splash, SPLASH bit 0),
 * then PC in the monitor's key loop (GETKEY to TAKE), where the BIOS goes only once it has given up on booting the
 * card (its wait for the splash's end is in AUTOBOOT, not there). The debugger is left open on the CPU tab.
 */
async function monitorWaiting(page: Page) {
  await expect(page.getByTestId("crt")).toHaveAttribute("data-splash", "off", { timeout: 15_000 });
  await loadBiosLabels(page);
  await openDebugger(page);
  await page.locator('[data-tab="cpu"]').click();
  await expect
    .poll(async () => inKeyLoop(parseInt((await page.getByTestId("reg-pc").textContent()) ?? "", 16)), { timeout: 15_000 })
    .toBe(true);
  await page.getByTestId("crt").click(); // the keyboard back on the screen
}

/** Off, then on again: a cold start, the card left in. */
async function powerCycle(page: Page) {
  const key = page.getByTestId("keyswitch");
  await key.click(); // RUN to LOCK
  await key.click(); // LOCK to OFF
  await expect(key).toHaveAttribute("data-pos", "off");
  await expect(page.getByTestId("status")).toHaveText("POWER OFF");
  await key.click();
  await expect(key).toHaveAttribute("data-pos", "run");
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga", { timeout: 15_000 }); // as powerOn: the splash first
}

test("the demo card is in at every visit, and power-on boots OODOS from it to A>", { tag: "@smoke" }, async ({ page }) => {
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
  await expect(page.getByTestId("sd-meta")).toHaveText("32 MB");
  await expect(page.getByTestId("sd-note")).toContainText("power-on boots OODOS");
  await expect(page.getByTestId("sd-insert")).toBeVisible(); // a card of your own takes its place
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  await onTerminal(page);
  const crt = page.getByTestId("crt-text");
  await expect(crt).toContainText(BOOTING, { timeout: 15_000 });
  await expect(crt).toContainText("A>", { timeout: BOOT_BOUND }); // the splash's 5 s, then OOLDR and OODOS
  await command(page, "TYPE README.TXT");
  await expect(crt).toContainText("This is the OO-1's demo card");
  // longer than a page since OODOS 1.0 (GW-BASIC's lines): TYPE stops, and a key goes on
  await expect(crt).toContainText("Press a key for more");
  await page.keyboard.press("Space");
  await expect(crt).toContainText("GW-BASIC: at A>, type GWBASIC");
  await expect(crt).toContainText(/with no card\.\s*A>$/); // the prompt again: a key typed while OODOS writes waits, only one
  await command(page, "HELLO");
  await expect(crt).toContainText("Hello from OODOS, a character at a time by C_WRITE");
  await page.screenshot({ path: `test-results/demo-${test.info().project.name}.png` });
});

test("a key during the splash is the Woz Monitor, the demo card still in", async ({ page }) => {
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  const crt = page.getByTestId("crt-text");
  await expect(crt).toContainText(BOOTING, { timeout: 15_000 });
  await onTerminal(page);
  await page.keyboard.press("Space");
  await expect(crt).toContainText("\\", { timeout: 10_000 });
  await monitorWaiting(page); // past the splash: still the monitor
  await expect(crt).not.toContainText("A>");
  await command(page, "C683");
  await expect(crt).toContainText("C683: 7F"); // the monitor answers
});

test("ejected, the next power-on is the Woz Monitor; a reload puts the demo card back", async ({ page }) => {
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
  await page.getByTestId("sd-eject").click();
  await expect(page.getByTestId("sd-meta")).toHaveText("empty");
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  await onTerminal(page);
  const crt = page.getByTestId("crt-text");
  await expect(crt).toContainText(GREETING, { timeout: 15_000 });
  await monitorWaiting(page); // past the splash
  await expect(crt).not.toContainText(BOOTING); // no card: it says nothing of one
  await command(page, "C683");
  await expect(crt).toContainText("C683: 7F");
  await page.reload();
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
});

test("WOZMON leaves OODOS for the monitor, and a power cycle boots the demo card again", async ({ page }) => {
  test.setTimeout(90_000); // two boots
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  await onTerminal(page);
  const crt = page.getByTestId("crt-text");
  await expect(crt).toContainText("A>", { timeout: BOOT_BOUND });
  await command(page, "WOZMON");
  await expect(crt).toHaveText(/^\s*\\\s*$/); // the screen cleared, then the monitor's prompt alone
  await command(page, "C683");
  await expect(crt).toContainText("C683: 7F");
  await powerCycle(page);
  await onTerminal(page);
  await expect(crt).not.toContainText("C683", { timeout: 15_000 }); // the terminal starts afresh at power-on
  await expect(crt).toContainText(BOOTING, { timeout: 15_000 });
  await expect(crt).toContainText("A>", { timeout: BOOT_BOUND }); // booted again
});

test("a demo card that never arrives doesn't hold the page up: power-on is the Woz Monitor", async ({ page }) => {
  await page.route("**/demo-card.img.gz*", () => {}); // never answered
  await page.goto("./");
  await expect(page.getByTestId("crt")).toBeFocused({ timeout: 15_000 }); // the last of the start-up
  await openSettings(page);
  await expect(page.getByTestId("sd-meta")).toHaveText("empty");
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  await onTerminal(page);
  const crt = page.getByTestId("crt-text");
  await expect(crt).toContainText(GREETING, { timeout: 15_000 });
  await monitorWaiting(page); // past the splash
  await expect(crt).not.toContainText(BOOTING);
  await command(page, "C683");
  await expect(crt).toContainText("C683: 7F");
});

test("CLEAR clears the Terminal, and CLS clears it and lists the files", { tag: "@smoke" }, async ({ page }) => {
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  await onTerminal(page);
  const crt = page.getByTestId("crt-text");
  await expect(crt).toContainText("A>", { timeout: BOOT_BOUND });
  await command(page, "CLEAR");
  await expect(crt).toHaveText(/^\s*A>$/); // only the prompt, and no stray [ or E
  await command(page, "CLS");
  await expect(crt).toContainText("SYSTEM FILE(S) EXIST");
  // from the top; OOUI.BNK, OOUI's banked library, and UIDEMO.COM, its demo, are on the demo card's A: and not SYS
  // (hw/ooui.md, U3a; oodos/demo/uidemo.s), and since OODOS 1.0 GW-BASIC, its licence and its programs
  await expect(crt).toHaveText(
    new RegExp(
      "^\\s*A: README\\s+TXT : OODOS\\s+SYS : OOUI\\s+BNK : UIDEMO\\s+COM : GWBASIC\\s+COM\\s+" +
        "A: GWBASIC\\s+OVL : LICENSE\\s+TXT : ADDBIG\\s+BAS : CPI\\s+BAS : FIB\\s+BAS\\s+" +
        "A: FRACTAL\\s+BAS : FRACTALG\\s+BAS : INTEREST\\s+BAS : LIFE\\s+BAS : LIFEGFX\\s+BAS\\s+" +
        "A: MONTEPI\\s+BAS : PI\\s+BAS : SUNSET13\\s+BAS : SUPERFIB\\s+BAS : TUNE\\s+BAS\\s+" +
        "SYSTEM FILE\\(S\\) EXIST\\s*A>$",
    ),
  );
});

test("?sd=empty leaves the slot empty", async ({ page }) => {
  await page.goto("./?sd=empty");
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  await openSettings(page);
  await expect(page.getByTestId("sd-bar")).toBeVisible();
  await expect(page.getByTestId("sd-meta")).toHaveText("empty");
  await expect(page.getByTestId("sd-insert")).toBeVisible();
});

/** The demo card in at power-on, booted on Display to A> (read from the VGA screen). */
async function atPrompt(page: Page) {
  await page.goto("./");
  await openSettings(page);
  await expect(page.getByTestId("sd-name")).toHaveText("oodos-demo.img", { timeout: 15_000 });
  await page.getByTestId("settings-close").click();
  await powerOn(page);
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga");
  await untilVga(page, /^A>$/m, 90_000);
}

// OODOS 1.0's demo card holds GW-BASIC: at A>, GWBASIC; its banner and Ok; RUN "FIB" for 10 terms; SYSTEM back to
// A>. On Display, as a visitor has it: the keys typed on the USB card, the screen read from the video card's memory.
test("GW-BASIC on the demo card: GWBASIC, RUN \"FIB\", SYSTEM", { tag: "@smoke" }, async ({ page }) => {
  test.setTimeout(240_000);
  await atPrompt(page);
  await pasteOnScreen(page, "GWBASIC\n");
  await untilVga(page, /GW-BASIC for the OO-1[\s\S]*Bytes free[\s\S]*^Ok/m);
  await pasteOnScreen(page, 'RUN "FIB"\n');
  await untilVga(page, /Number of terms \(2-255\):\?/);
  await pasteOnScreen(page, "10\n");
  await untilVga(page, / 10 : 55\s*\nOk/);
  await pasteOnScreen(page, "SYSTEM\n");
  // OODOS's screen as it was before GW-BASIC, and the prompt after its GWBASIC line
  await untilVga(page, /^A>GWBASIC\s*\n(?:\s*\n)*A>\s*$/m);
});

// The key strip under the screen (crt/key-strip.ts), on Display only: its buttons reach the machine's USB keyboard
// without taking the keyboard off the screen. In GW-BASIC: the strip's F6 runs a soft key defined by KEY 6, the
// real F6 too (on Display it is the machine's; Ctrl+F6 leaves the screen), Ins turns on the editor's insert mode, F1
// types LIST.
test("the key strip on Display: F1-F10 and Ins reach GW-BASIC, the screen keeps the keyboard; Ctrl+F6 leaves", async ({ page }) => {
  test.setTimeout(240_000);
  await atPrompt(page);
  const strip = page.getByTestId("key-strip");
  const crt = page.getByTestId("crt");
  await expect(strip).toBeVisible();
  await expect(strip.getByRole("button")).toHaveText(["F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Ins", "Leave"]);
  await page.getByRole("button", { name: "Terminal" }).click();
  await expect(strip).toBeHidden(); // the serial terminal has no USB keyboard
  await page.getByRole("button", { name: "Display" }).click();
  await expect(strip).toBeVisible();
  await pasteOnScreen(page, "GWBASIC\n");
  await untilVga(page, /Bytes free[\s\S]*^Ok/m);
  await pasteOnScreen(page, 'KEY 6,"PRINT 6*7"+CHR$(13)\n');
  await untilVga(page, /^KEY 6,"PRINT 6\*7"\+CHR\$\(13\)\s*\nOk/m, 15_000);
  await crt.click();
  await page.getByTestId("key-F6").click();
  await expect(crt).toBeFocused(); // the button took no focus
  await untilVga(page, /^PRINT 6\*7\s*\n 42 *\nOk/m, 15_000); // (reading the screen takes the focus to the debugger)
  await crt.click();
  await page.keyboard.press("F6"); // the real F6, on Display: GW-BASIC's, not the page's
  await expect(crt).toBeFocused();
  await untilVga(page, /^PRINT 6\*7\s*\n 42 *\nOk[\s\S]*^PRINT 6\*7\s*\n 42 *\nOk/m, 15_000);
  // Ins: PRINT 13, a step left, insert mode, 2: PRINT 123 (without it, 2 would write over the 3)
  await pasteOnScreen(page, "PRINT 13");
  await untilVga(page, /^PRINT 13$/m, 15_000);
  await crt.click();
  await page.keyboard.press("ArrowLeft");
  await page.getByTestId("key-Insert").click();
  await expect(crt).toBeFocused();
  await pasteOnScreen(page, "2\n");
  await untilVga(page, /^PRINT 123\s*\n 123 *\nOk/m, 15_000);
  await page.getByTestId("key-F1").click(); // LIST; the keyboard back on the screen, from the debugger
  await expect(crt).toBeFocused();
  await page.keyboard.press("Enter");
  await untilVga(page, /^LIST\s*\nOk/m, 15_000);
  await crt.click();
  await page.keyboard.press("Control+F6");
  await expect(crt).not.toBeFocused();
  // Leave, the strip's way off the screen (a Mac's system may keep Ctrl+F6): it takes no focus itself
  await crt.click();
  await page.getByTestId("key-leave").click();
  await expect(crt).not.toBeFocused();
  await expect(page.getByTestId("key-leave")).not.toBeFocused();
});
