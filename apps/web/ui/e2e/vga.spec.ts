import { expect, test, type Page } from "@playwright/test";
import { cyclesPass, framesPass, keysTaken, onTerminal, openDebugger, pastSplash, phosphor, powerOn } from "./ui";
import { inKeyLoop, loadBiosLabels } from "./bios-labels";

// Display: the video card's frames (the VGA scene), as the BIOS draws its screen.

async function booted(page: Page) {
  await page.goto("./?sd=empty");
  await powerOn(page);
  await expect(page.getByTestId("crt-text")).toContainText("BACKPLANE BIOS 0.26", { timeout: 15_000 });
}

/** A VGA pixel (x, y in 640x480) off the canvas, which holds k x k canvas pixels for each. */
function pixel(page: Page, x: number, y: number) {
  return page.evaluate(
    ([x, y]) => {
      const c = document.querySelector<HTMLCanvasElement>("[data-testid=crt] canvas")!;
      const k = c.width / 640;
      const d = c.getContext("2d")!.getImageData(x * k + Math.floor(k / 2), y * k + Math.floor(k / 2), 1, 1).data;
      return [d[0], d[1], d[2]];
    },
    [x, y],
  );
}

/** Lit VGA pixels in a text row (16 lines of 640), sampled every other pixel. */
function litInRow(page: Page, row: number) {
  return page.evaluate((row) => {
    const c = document.querySelector<HTMLCanvasElement>("[data-testid=crt] canvas")!;
    const k = c.width / 640;
    const d = c.getContext("2d")!.getImageData(0, row * 16 * k, 640 * k, 16 * k).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 4 * k) if (d[i] + d[i + 1] + d[i + 2] > 150) n++;
    return n;
  }, row);
}

test("VGA shows the BIOS's screen pixel for pixel, in the phosphor's colour", { tag: "@smoke" }, async ({ page }) => {
  await booted(page);
  await pastSplash(page);
  await page.getByRole("button", { name: "Display" }).click();
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga");
  // The B of BACKPLANE (row 1): glyph row 2 is 11111100. P3 amber, at light grey's brightness.
  await expect.poll(() => pixel(page, 0, 18)).toEqual([169, 116, 0]);
  expect(await pixel(page, 6, 18)).toEqual([0, 0, 0]);
  await phosphor(page, "Colour");
  await expect.poll(() => pixel(page, 0, 18)).toEqual([170, 170, 170]); // the CGA's light grey, as the card made it
  await page.screenshot({ path: `test-results/vga-${test.info().project.name}.png` });
});

test("typing shows on VGA too, and a reload opens on VGA again", async ({ page }) => {
  await booted(page);
  await pastSplash(page);
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga"); // where it boots to
  await expect.poll(() => pixel(page, 0, 18)).not.toEqual([0, 0, 0]);
  expect(await litInRow(page, 4)).toBe(0);
  await page.getByTestId("crt").click();
  await page.keyboard.type("C680.C684");
  await page.keyboard.press("Enter");
  await expect(page.getByTestId("crt-text")).toContainText("C680: 00 01 02 7F 7F");
  await expect.poll(() => litInRow(page, 3)).toBeGreaterThan(40); // the command, under the prompt
  await expect.poll(() => litInRow(page, 5)).toBeGreaterThan(40); // the answer
  await page.reload();
  await powerOn(page);
  await expect(page.getByTestId("crt-text")).toContainText("BACKPLANE BIOS 0.26", { timeout: 15_000 });
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga"); // opens on VGA again...
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  await expect(page.getByTestId("dev-video").locator('[data-reg="Splash"]')).toContainText("playing"); // ...the splash on it
});

test("the Devices tab decodes the video card's registers", async ({ page }) => {
  await booted(page);
  await pastSplash(page);
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const dev = page.getByTestId("dev-video");
  await expect(dev.locator('[data-reg="CTRL"]')).toHaveText("$03  display · layer 0");
  await expect(dev.locator('[data-reg="Layer 0"]')).toHaveText("text 80×30 · text $002000 · font $000400 · blink");
  await expect(dev.locator('[data-reg="Beam"]')).toContainText("line ");
  // The sound card (revision 3), as the boot sound leaves it: the firmware up, nothing playing, no tune on its
  // 6510, its SIDs untouched.
  const sound = page.getByTestId("dev-sound");
  await expect(sound.locator('[data-reg="STATUS"]')).toContainText("READY");
  await expect(sound.locator('[data-reg="Tune"]')).toHaveText("stopped");
  await expect(sound.locator('[data-reg="Store"]')).not.toContainText("boot sound");
  await expect(sound.locator('[data-reg="A1"]')).toHaveText("$0000 · no waveform · ADSR 0 0 0 0 · env $00 held at 0");
  await expect(sound.locator('[data-reg="6510"]')).toContainText("· held");
});

test("Card memory: vram shows the card's own memory, and a write shows on VGA", async ({ page }) => {
  await booted(page);
  await pastSplash(page);
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const box = page.getByTestId("dev-vram");
  await expect(box).toBeVisible();
  // The console's text at card $002000, first; row 1 is the banner, "B" in grey ($07).
  await expect(box.getByTestId("vram-dump")).toContainText("002000  20 07 20 07 20 07 20 07   . . . .");
  await box.getByTestId("vram-input").fill("20A0 16");
  await box.getByTestId("vram-go").click();
  await expect(box.getByTestId("vram-dump")).toHaveText("0020A0  42 07 41 07 43 07 4B 07  B.A.C.K.\n0020A8  50 07 4C 07 41 07 4E 07  P.L.A.N.");
  expect(await litInRow(page, 8)).toBe(0);
  await box.getByTestId("vram-input").fill("2500 = 48 0F 49 0F"); // row 8, column 0: "HI" in white
  await box.getByTestId("vram-go").click();
  await expect(box.getByTestId("vram-dump")).toContainText("002500  48 0F 49 0F");
  await expect.poll(() => litInRow(page, 8)).toBeGreaterThan(10);
  await box.getByTestId("vram-input").fill("2500 = 1G");
  await box.getByTestId("vram-go").click();
  await expect(box.getByTestId("vram-error")).toHaveText("bad byte '1G'");
});

test("a direct 640 layer: the Devices tab names it and VGA shows its word's colour", async ({ page }) => {
  // Revision 2's layer type 7 (hw/video640.md): layer 0 set to direct 640 at the monitor, over the
  // text screen's card memory; then its first word, $0F00 (bytes 00 0F), is red at (0, 0).
  await booted(page);
  await pastSplash(page);
  await page.getByTestId("crt").click();
  await page.keyboard.type("C490"); // the colon as Shift+; (the USB card takes key codes)
  await page.keyboard.press("Shift+Semicolon");
  await page.keyboard.type(" 07");
  await page.keyboard.press("Enter");
  await expect(page.getByTestId("crt-text")).toContainText("C490: 80"); // the store: CONFIG was text 80, blinking
  await phosphor(page, "Colour");
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  await expect(page.getByTestId("dev-video").locator('[data-reg="Layer 0"]')).toHaveText(/^direct 640 · image \$002000/);
  const box = page.getByTestId("dev-vram");
  await box.getByTestId("vram-input").fill("2000 = 00 0F");
  await box.getByTestId("vram-go").click();
  await expect(box.getByTestId("vram-dump")).toContainText("002000  00 0F");
  await expect.poll(() => pixel(page, 0, 0)).toEqual([255, 0, 0]);
});

test("the page credits its fonts and its code, in Settings' About: three MIT notices, their text in licenses.txt", async ({ page, request }) => {
  await booted(page);
  await page.getByTestId("about-link").click(); // under the panel
  await expect(page.getByTestId("settings")).toBeVisible();
  await expect(page.locator("#set-about")).toBeFocused();
  const credits = page.getByTestId("credits");
  await expect(credits).toBeVisible();
  for (const font of ["Inter", "JetBrains Mono", "VT323"]) await expect(credits.getByRole("link", { name: font, exact: true })).toBeVisible();
  await expect(credits.getByRole("link", { name: "SIL Open Font License 1.1" })).toHaveAttribute("href", "https://openfontlicense.org/");
  await expect(credits).toContainText("IBM VGA 8×16");
  await expect(credits.getByRole("link", { name: "VileR's Ultimate Oldschool PC Font Pack" })).toHaveAttribute(
    "href",
    "https://int10h.org/oldschool-pc-fonts/",
  );
  await expect(credits.getByRole("link", { name: "CC BY-SA 4.0" })).toBeVisible();
  // The code: the OO-1's, GW-BASIC's (Microsoft's) and the CPU core's (mos6502), each MIT, each linking the texts
  const code = page.getByTestId("credits-code");
  await expect(code).toContainText("© Jefferson J. Hunt");
  await expect(code).toContainText("GW-BASIC on the demo card: © Microsoft Corporation");
  await expect(code).toContainText("gianlucag/mos6502, © 2017 Gianluca Ghettini");
  const mit = code.getByRole("link", { name: "MIT License" });
  await expect(mit).toHaveCount(3);
  for (const l of await mit.all()) await expect(l).toHaveAttribute("href", "licenses.txt");
  const text = await (await request.get("licenses.txt")).text();
  for (const notice of ["Copyright (c) 2024 Jefferson J. Hunt", "Copyright (c) Microsoft Corporation.", "Copyright (c) 2017 Gianluca Ghettini", "Attribution-ShareAlike 4.0", "CC0 1.0 Universal", "The Inter Project Authors", "The JetBrains Mono Project Authors", "The VT323 Project Authors"])
    expect(text).toContain(notice);
  expect(text.split("SIL OPEN FONT LICENSE Version 1.1").length - 1).toBe(3); // the OFL's text, once for each page font
  await expect(credits.getByTestId("credits-woz")).toHaveText("Woz Monitor by Steve Wozniak (1976), as adapted by Ben Eater.");
});

/** Distinct colours across the canvas, sampled on a coarse grid. */
function colours(page: Page) {
  return page.evaluate(() => {
    const c = document.querySelector<HTMLCanvasElement>("[data-testid=crt] canvas")!;
    const d = c.getContext("2d")!.getImageData(0, 0, c.width, c.height).data;
    const seen = new Set<number>();
    for (let y = 0; y < c.height; y += 9) for (let x = 0; x < c.width; x += 7) {
      const i = (y * c.width + x) * 4;
      seen.add((d[i] << 16) | (d[i + 1] << 8) | d[i + 2]);
    }
    return seen.size;
  });
}

test("C803R runs the video demo on VGA, and a key goes back to the monitor", async ({ page }) => {
  await booted(page);
  await pastSplash(page);
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga");
  await phosphor(page, "Colour");
  await expect.poll(() => pixel(page, 0, 18)).toEqual([170, 170, 170]);
  expect(await colours(page)).toBeLessThan(5); // the text screen: grey on black
  await page.getByTestId("crt").click();
  await page.keyboard.type("C803R");
  await page.keyboard.press("Enter");
  await expect.poll(() => colours(page), { timeout: 10_000 }).toBeGreaterThan(12); // sky, hills, balls, caption
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  await expect(page.getByTestId("dev-video").locator('[data-reg="Sprites"]')).toContainText("on · table $045100");
  await page.screenshot({ path: `test-results/vga-demo-${test.info().project.name}.png` });
  await page.getByTestId("crt").click();
  await page.keyboard.press("x");
  // The demo over, the machine's on the BIOS's screen again, and the monitor stays on Display.
  await expect.poll(() => pixel(page, 0, 18), { timeout: 10_000 }).toEqual([170, 170, 170]); // the screen as it was
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga");
  await expect.poll(() => colours(page)).toBeLessThan(5);
  await expect(page.getByTestId("crt-text")).toContainText("C803: 4C\\");
});

test("SPRCTL's full-resolution bit shows on the Devices tab's Sprites row", async ({ page }) => {
  // hw/sprites640.md: $C48E on the video card, written at the monitor.
  await booted(page);
  await pastSplash(page);
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const sprites = page.getByTestId("dev-video").locator('[data-reg="Sprites"]');
  await expect(sprites).toHaveText(/^off · table \$000000$/);
  await page.getByTestId("crt").click();
  await page.keyboard.type("C48E"); // the colon as Shift+; (the USB card takes key codes)
  await page.keyboard.press("Shift+Semicolon");
  await page.keyboard.type(" 01");
  await page.keyboard.press("Enter");
  await expect(sprites).toHaveText("off · table $000000 · full");
  await page.keyboard.type("C48E");
  await page.keyboard.press("Shift+Semicolon");
  await page.keyboard.type(" 00");
  await page.keyboard.press("Enter");
  await expect(sprites).toHaveText("off · table $000000");
});

test("on VGA the keyboard is the USB card's; on Terminal it is the serial line's", async ({ page }) => {
  await booted(page);
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const key = page.getByTestId("dev-usb").locator('[data-reg="KEY"]');
  await expect(page.getByTestId("crt")).toHaveAttribute("data-scene", "vga"); // it boots to Display...
  await onTerminal(page);
  await page.keyboard.type("C680");
  await page.keyboard.press("Enter");
  await expect(page.getByTestId("crt-text")).toContainText("C680: 00");
  await expect(key).toHaveText("$00 ^@");                      // serial: the USB card saw nothing
  await page.getByRole("button", { name: "Display" }).click();
  await page.getByTestId("crt").click();
  await page.keyboard.type("C684");                            // as typed: the page keeps no Caps Lock
  await page.keyboard.press("Enter");
  await expect(page.getByTestId("crt-text")).toContainText("C684: 7F");
  await expect(key).toHaveText("$0D CR");                      // the last key, taken by the BIOS
});

test("on VGA the mouse is the USB card's: the monitor reads its position", async ({ page }) => {
  await booted(page);
  await page.getByRole("button", { name: "Display" }).click();
  await page.getByTestId("crt").click();
  // MCTRL: absolute. The colon is pressed as Shift+; because the USB card takes key codes, and WebKit's typed ":"
  // is the ; key without Shift.
  await page.keyboard.type("C590");
  await page.keyboard.press("Shift+Semicolon");
  await page.keyboard.type(" 1");
  await page.keyboard.press("Enter");
  await expect(page.getByTestId("crt-text")).toContainText("C590: 1");
  const box = (await page.locator("[data-testid=crt] canvas").boundingBox())!;
  // About the middle, on whole CSS pixels as WebKit rounds the pointer to them; a VGA pixel can be less than one
  // here, so which one is under it depends on where the layout puts the canvas.
  const at = { x: Math.round(box.x + box.width / 2), y: Math.round(box.y + box.height / 2) };
  const vga = { x: Math.floor(((at.x - box.x) / box.width) * 640), y: Math.floor(((at.y - box.y) / box.height) * 480) };
  expect(Math.abs(vga.x - 320) + Math.abs(vga.y - 240)).toBeLessThan(4);
  await page.mouse.move(at.x, at.y);
  await page.keyboard.type("C592.C595");                       // reading MX latches MX and MY
  await page.keyboard.press("Enter");
  const hex = (v: number) => v.toString(16).toUpperCase().padStart(2, "0");
  await expect(page.getByTestId("crt-text")).toContainText(`C592: ${hex(vga.x & 0xff)} ${hex(vga.x >> 8)} ${hex(vga.y & 0xff)} ${hex(vga.y >> 8)}`);
});

test("the OO-1's pointer is under the host's: a position scaled to the card's limits, the host's hidden", async ({ page }) => {
  // OOUI (hw/ooui.md, "The pointer and hit-testing") puts the mouse in absolute mode with limits 319 and 239, the
  // sprites' 320x240, which the screen shows at twice the size. A host pointer at the picture's middle must be
  // the card's middle too, (160, 120), not (320, 240) clamped to the corner; and the host's own pointer is
  // hidden over the screen, so one pointer shows. With the mouse relative again, the host's shows.
  await booted(page);
  await page.getByRole("button", { name: "Display" }).click();
  await page.getByTestId("crt").click();
  const type = async (line: string) => {
    const [addr, rest] = line.split(":");
    await page.keyboard.type(addr);
    await page.keyboard.press("Shift+Semicolon");
    await page.keyboard.type(rest);
    await page.keyboard.press("Enter");
  };
  await type("C597: 3F 01 EF 00"); // MAXX 319, MAXY 239 (low bytes first)
  await type("C590: 1"); // MCTRL: absolute (the monitor shows what was there, 00, as it stores)
  await expect(page.getByTestId("crt-text")).toContainText("C590: 00");
  const box = (await page.locator("[data-testid=crt] canvas").boundingBox())!;
  const at = { x: Math.round(box.x + box.width / 2), y: Math.round(box.y + box.height / 2) };
  const vga = { x: Math.floor(((at.x - box.x) / box.width) * 640), y: Math.floor(((at.y - box.y) / box.height) * 480) };
  const card = { x: Math.floor((vga.x * 320) / 640), y: Math.floor((vga.y * 240) / 480) };
  expect(Math.abs(card.x - 160) + Math.abs(card.y - 120)).toBeLessThan(3);
  await page.mouse.move(at.x - 20, at.y - 20);
  await page.mouse.move(at.x, at.y);
  await page.keyboard.type("C592.C595"); // reading MX latches MX and MY
  await page.keyboard.press("Enter");
  const hex = (v: number) => v.toString(16).toUpperCase().padStart(2, "0");
  await expect(page.getByTestId("crt-text")).toContainText(`C592: ${hex(card.x & 0xff)} ${hex(card.x >> 8)} ${hex(card.y & 0xff)} ${hex(card.y >> 8)}`);
  const cursor = () => page.getByTestId("crt").evaluate((g) => getComputedStyle(g).cursor);
  expect(await cursor()).toBe("none");
  await type("C590: 0"); // relative: no program's pointer, so the host's
  await expect(page.getByTestId("crt-text")).toContainText("C590: 01"); // the monitor says what was there: absolute
  await page.mouse.move(at.x + 10, at.y + 10);
  expect(await cursor()).not.toBe("none");
});

test("Cmd shortcuts are the browser's, and a key held when focus goes is let go", async ({ page }) => {
  await booted(page);
  await page.getByRole("button", { name: "Display" }).click();
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  await page.getByTestId("crt").click();
  await page.keyboard.down("Shift");
  await expect(page.getByTestId("dev-usb").locator('[data-reg="Modifiers"]')).toHaveText("L-Shift");
  await page.getByRole("button", { name: "Terminal" }).click(); // focus leaves the screen
  await expect(page.getByTestId("dev-usb").locator('[data-reg="Modifiers"]')).toHaveText("none");
  await page.keyboard.up("Shift");
});

test("a long paste on the USB keyboard can be stopped: Stop typing drops the rest", async ({ page }) => {
  await booted(page);
  await page.getByRole("button", { name: "Display" }).click();
  const stop = page.getByTestId("stop-typing");
  await expect(stop).toBeHidden();
  await page.getByTestId("crt").evaluate((glass, text) => {
    const data = new DataTransfer();
    data.setData("text/plain", text);
    glass.dispatchEvent(new ClipboardEvent("paste", { clipboardData: data, bubbles: true, cancelable: true }));
  }, "C680\n".repeat(200)); // a minute of typing
  await expect(page.getByTestId("crt-text")).toContainText("C680: 00");
  await expect(stop).toBeVisible();
  await stop.click();
  await expect(stop).toBeHidden();
  await expect(page.getByTestId("crt")).toBeFocused();
  // What the machine had taken already, answered: the card's queue dropped, the last character taken, and the monitor
  // back in its key loop with nothing more to read; then frames to bring its output to the page.
  await keysTaken(page);
  await loadBiosLabels(page);
  await openDebugger(page);
  await page.locator('[data-tab="cpu"]').click();
  await expect.poll(async () => inKeyLoop(parseInt((await page.getByTestId("reg-pc").textContent()) ?? "", 16))).toBe(true);
  await framesPass(page, 2);
  const count = async () => ((await page.getByTestId("crt-text").textContent()) ?? "").split("C680: 00").length;
  const typed = await count();
  // Nothing to wait for when nothing more is typed: a second of the machine's time at Native (8.18 MHz), in which a key
  // still held back would have come (the card types one every 8 ms).
  await cyclesPass(page, 8_181_818);
  await keysTaken(page);
  expect(await count()).toBe(typed);
  expect(typed).toBeLessThan(100);
});
