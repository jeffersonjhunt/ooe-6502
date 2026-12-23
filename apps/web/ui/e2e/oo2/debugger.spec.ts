import { expect, type Page } from "@playwright/test";
import { BOOT_BOUND, framesPass, onTerminal, openDebugger, powerOn } from "../ui";
import { test } from "./oodos";
import { BANNER } from "./ui";

// The OO-2's debugger (docs/plans/oo2-web.md, W4): the 65C816's registers, 24-bit breakpoints on the Console card's
// revision 2, the trace's bank and the Devices tab over the OO-2's cards. The OO-1's is e2e/debugger.spec.ts's.
// With the slot left empty (?sd=empty) the BIOS goes to its monitor on COM1, the Terminal.

/** Boot to the monitor's `*`, the debugger open. */
async function atMonitor(page: Page): Promise<void> {
  await page.goto("./?sd=empty");
  await page.evaluate(() => localStorage.clear());
  await page.reload();
  await powerOn(page);
  await expect(page.getByTestId("crt-text")).toContainText(BANNER, { timeout: BOOT_BOUND });
  await expect(page.getByTestId("crt-text")).toHaveText(/\*$/, { timeout: BOOT_BOUND });
  await openDebugger(page);
}

const pc = (page: Page) => page.getByTestId("reg-pc").textContent();

// The ROM's banks as the CPU sees them (oo-2's backplane/bios/bios.cfg and backplane.inc; kit oo2/0.14's labels):
// page 0, the core, fixed at $FF; slot 0 ($FC) the monitor; slot 1 ($FD) the driver pages; slot 2 ($FE). At the `*`
// the monitor isn't always in $FF: while the boot splash still plays, its key loop (key, $FC008A) polls keyhit ($FF)
// and between keys far-calls the cards page's splash_poll ($FD0340) to ask whether the splash is over; only after it
// does the monitor wait in getc, in $FF. So the PC is in any of $FC, $FD and $FF, depending on when it's read.
const IN_ROM = /^F[C-F]:[0-9A-F]{4}$/;

test("CPU tab: PBR:PC in the ROM's bank, native mode; halted, Step goes one instruction", { tag: "@smoke" }, async ({ page }) => {
  await atMonitor(page);
  await page.locator('[data-tab="cpu"]').click();
  await expect(page.getByTestId("reg-pc")).toHaveText(IN_ROM); // live, in a ROM bank
  await expect(page.getByTestId("flag-e")).not.toHaveClass(/\bon\b/); // native mode
  await expect(page.getByTestId("reg-dbr")).toHaveText(/^[0-9A-F]{2}$/);
  await expect(page.getByTestId("reg-d")).toHaveText(/^[0-9A-F]{4}$/);
  await page.getByTestId("tb-halt").click();
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  const at = await pc(page);
  expect(at).toMatch(IN_ROM);
  await framesPass(page, 2); // the CPU tab refreshed since
  expect(await pc(page)).toBe(at); // halted: still
  await page.getByTestId("tb-step").click();
  await expect.poll(() => pc(page)).not.toBe(at);
  expect(await pc(page)).toMatch(IN_ROM);
  await expect(page.getByTestId("status")).toHaveText(/HALTED/); // one instruction, then held again
  const stepped = await pc(page);
  await framesPass(page, 2);
  expect(await pc(page)).toBe(stepped);
  await page.screenshot({ path: `test-results/oo2-debugger-cpu-${test.info().project.name}.png` });
});

test("a fetch breakpoint at a 24-bit ROM address halts there; the hit, PC and the panel's lamps agree; Run goes on", async ({ page }) => {
  await atMonitor(page);
  await page.locator('[data-tab="bps"]').click();
  await page.getByTestId("bp-input").fill("putc"); // the monitor's, at $FF0790 (kit oo2/0.14's labels)
  await page.getByTestId("bp-add").click();
  const row = page.getByTestId("bp-row");
  await expect(row).toContainText("putc $FF0790");
  await expect(row).toHaveAttribute("data-armed", "true");
  await onTerminal(page);
  await page.keyboard.type("A"); // the monitor echoes it through putc
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  await expect(page.getByTestId("bp-hit-text")).toHaveText(/^hit: FF0790 {2}data [0-9A-F]{2} {2}fetch$/);
  await expect(page.getByTestId("readout-addr")).toHaveText("FF0790"); // A0-A23 lit as the card latched it
  await page.locator('[data-tab="cpu"]').click();
  await expect(page.getByTestId("reg-pc")).toHaveText("FF:0790");
  await page.screenshot({ path: `test-results/oo2-debugger-bp-${test.info().project.name}.png` });
  await page.locator('[data-tab="bps"]').click();
  await page.getByRole("radio", { name: "None armed" }).check(); // disarm, or it stops at the next character
  await page.getByTestId("tb-run").click();
  await expect(page.getByTestId("status")).toContainText("RUNNING");
  await expect(page.getByTestId("crt-text")).toHaveText(/\*A$/);
});

// The trace is the newest 64 cycles, live, so what it holds depends on when it's read. At the `*` the monitor touches
// I/O only while the splash plays (its key loop asks the video card, by splash_poll, whether the splash is over);
// after it, getc polls the key ring in RAM, which the interrupts fill, and a read finds no I/O cycle at all. So the
// trace is read halted, at a write breakpoint on COM1's THR ($F86000, oo-2's backplane.inc): the echo of a typed key
// stops in com1_putc ($FF0612) on its store to the serial card, those cycles the trace's newest, splash or not.
test("Bus trace: the monitor's fetches as FF:xxxx, and the serial card's block in bank $F8 as I/O", async ({ page }) => {
  await atMonitor(page);
  await page.locator('[data-tab="bps"]').click();
  await page.getByTestId("bp-input").fill("F86000");
  await page.getByTestId("bp-add").click();
  const bp = page.getByTestId("bp-row");
  await bp.locator('[data-flag="write"]').check(); // before unticking fetch: a comparator must match something
  await bp.locator('[data-flag="fetch"]').uncheck();
  await expect(bp).toHaveAttribute("data-armed", "true");
  await page.locator('[data-tab="trace"]').click(); // recorded only while the tab is open
  await onTerminal(page);
  await page.keyboard.type("A"); // the monitor echoes it on COM1
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  const rows = page.getByTestId("trace-rows").locator("tr");
  await expect.poll(() => rows.count()).toBeGreaterThan(30);
  const fetch = page.getByTestId("trace-rows").locator("tr.f").last(); // com1_putc's store
  await expect(fetch.locator("td").nth(2)).toHaveText(/^FF:[0-9A-F]{4}$/);
  await expect(fetch.locator("td").nth(1)).toHaveText(/^FF[0-9A-F]{4}$/); // six digits
  const io = page.getByTestId("trace-rows").locator("tr.io").last(); // the store itself: "A" to the serial card
  await expect(io.locator("td").nth(2)).toHaveText("F8:6000");
  await expect(io.locator("td").nth(3)).toHaveText("41");
  await expect(io.locator("td").nth(4)).toHaveText("W");
  await expect(io.locator("td").nth(5)).toContainText("I/O m6");
});

test("the Devices tab names both protocol cards, the video card's 8 MB, the SD slot, the USB card and the clock", async ({ page }) => {
  await atMonitor(page);
  await page.locator('[data-tab="dev"]').click();
  const video = page.getByTestId("dev-video");
  const sound = page.getByTestId("dev-sound");
  await expect(video.locator('[data-reg="Protocol"]')).toContainText('"DP" version 1 · video');
  await expect(sound.locator('[data-reg="Protocol"]')).toContainText('"DP" version 1 · sound');
  await expect(video.locator('[data-reg="Memory"]')).toContainText("8 MB");
  await expect(video.locator('[data-reg="DP_STATUS"]')).toContainText("READY");
  await expect(page.getByTestId("dev-vram")).toBeVisible();
  await expect(page.getByTestId("dev-vram")).toContainText("8 MB");
  await expect(page.getByTestId("dev-sd").locator('[data-reg="Card"]')).toHaveText("empty");
  await expect(page.getByTestId("debugger")).toContainText("USB card ID $B2");
  await expect(page.getByTestId("dev-rtc").locator('[data-reg="Time"]')).toHaveText(/^20\d\d-/);
  await page.screenshot({ path: `test-results/oo2-debugger-dev-${test.info().project.name}.png` });
});
