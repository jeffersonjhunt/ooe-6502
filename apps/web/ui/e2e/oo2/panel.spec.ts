import { expect, type Page } from "@playwright/test";
import { BOOT_BOUND, framesPass, machineTime } from "../ui";
import { test } from "./oodos";
import { atMonitor, BANNER, lamp, said, typeLine } from "./ui";

// The OO-2's front panel (docs/plans/oo2-web.md, W6): the Console card's revision 2, 24 address switches and lamps.
// HALT and CONT, LOAD ADRS, EXAM and DEP at addresses above the OO-1's 20 bits, and the keyswitch with START. The
// 24 switches, A23 and TOPRAM drawn are boot.spec.ts's; the OO-1's panel is e2e/panel.spec.ts's. (EXAM in the ROM's
// bank reads $FF: the ROM is the CPU card's own, not on the backplane the panel's cycles take; console_card.h.)

const sw = (page: Page, bit: number) => page.locator(`.sr[data-bit="${bit}"]`);
const ctl = (page: Page, id: string) => page.locator(`[data-ctl="${id}"]`);
const hex6 = (n: number) => n.toString(16).toUpperCase().padStart(6, "0");

/** Set the switch register to `value` by clicking the switches that differ. */
async function setSwitches(page: Page, value: number) {
  for (let bit = 0; bit < 24; bit++) {
    const up = (await sw(page, bit).getAttribute("aria-pressed")) === "true";
    if (up !== (((value >> bit) & 1) === 1)) await sw(page, bit).click();
  }
  await expect(page.getByTestId("readout-swr")).toHaveText(hex6(value));
}

test("HALT stops the CPU: the address latched is 24 bits; CONT steps through the ROM's code, A23 lit; HALT up runs again", async ({ page }) => {
  await atMonitor(page);
  // MONSEL 1 first ($F8D04D, the north bridge's), as a program on the real card would: on the dual-816 card (kit
  // oo2/0.17) CPU 0's RAM and flash cycles reach the backplane, where the panel sees them, only as MONSEL's copies.
  await typeLine(page, "F8D04D: 01");
  await expect(said(page)).toHaveText(/F8D04D: 01\nF8D04D: [0-9A-F]{2}\n\*$/, { timeout: 10_000 }); // the byte it held
  await ctl(page, "halt").click();
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  await expect.poll(() => lamp(page, "HALT")).toBe(1);
  expect(await lamp(page, "RUN")).toBe(0);
  await expect(page.getByTestId("readout-addr")).toHaveText(/^[0-9A-F]{6}$/); // the latched cycle: six digits
  const seen = new Set<string>();
  for (let i = 0; i < 16; i++) {
    await ctl(page, "cont").click();
    await framesPass(page, 2); // the readout drawn since, with the cycle CONT latched
    const at = (await page.getByTestId("readout-addr").textContent())!;
    seen.add(at);
    if (parseInt(at, 16) >= 0x800000) expect(await lamp(page, "A23"), at).toBe(1); // held, as latched: not a glow
  }
  expect(seen.size).toBeGreaterThan(1); // the latched address moves as it steps
  // Among the cycles, the ROM's code (the top of the address space, $FC0000-$FFFFFF): A23 set.
  expect([...seen].some((a) => parseInt(a, 16) >= 0x800000), [...seen].join(" ")).toBe(true);
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  await ctl(page, "halt").click(); // ENABLE
  await ctl(page, "cont").click();
  await expect(page.getByTestId("status")).toContainText("RUNNING");
  await typeLine(page, "");
  await expect(said(page)).toHaveText(/\*\n\*$/, { timeout: 10_000 }); // the monitor answers again
});

test("LOAD ADRS, DEP and EXAM above the first megabyte (A20 set), and the monitor sees the deposit", async ({ page }) => {
  await atMonitor(page);
  await ctl(page, "halt").click();
  await expect(page.getByTestId("status")).toHaveText(/HALTED/);
  // $123456: A20 set, past the OO-1's 20 bits.
  await setSwitches(page, 0x123456);
  await ctl(page, "load").click();
  await setSwitches(page, 0x0000a5); // DEP takes bits 7-0
  await ctl(page, "dep").click();
  await expect(page.getByTestId("readout-addr")).toHaveText("123456");
  await expect(page.getByTestId("readout-data")).toHaveText("A5");
  await ctl(page, "dep").click(); // a second DEP steps on
  await expect(page.getByTestId("readout-addr")).toHaveText("123457");
  await setSwitches(page, 0x123456);
  await ctl(page, "load").click();
  await ctl(page, "exam").click();
  await expect(page.getByTestId("readout-data")).toHaveText("A5");
  await page.getByTestId("tb-run").click();
  await expect(page.getByTestId("status")).toContainText("RUNNING");
  await typeLine(page, "123456.123457");
  await expect(said(page)).toContainText("123456: A5 A5", { timeout: 10_000 });
});

test("keyswitch: LOCK ignores HALT and START, OFF powers down, RUN is a cold start; START at RUN restarts the BIOS", { tag: "@smoke" }, async ({ page }) => {
  await atMonitor(page);
  const key = page.getByTestId("keyswitch");
  const banners = async () => ((await said(page).textContent()) ?? "").split(BANNER).length - 1;
  await key.click(); // LOCK
  await expect(key).toHaveAttribute("data-pos", "lock");
  await ctl(page, "halt").click();
  await ctl(page, "start").click();
  // Nothing to wait for when nothing happens: half a second of the machine's own time, in which a START taken would
  // have restarted the BIOS and its banner come again.
  await machineTime(page, 0.5);
  await expect(page.getByTestId("status")).toContainText("RUNNING"); // both ignored
  expect(await banners()).toBe(1); // START too: no restart
  await expect(page.getByTestId("tb-halt")).toBeDisabled();
  await key.click(); // OFF
  await expect(page.getByTestId("status")).toHaveText("POWER OFF");
  await expect.poll(() => lamp(page, "POWER")).toBe(0);
  for (const dark of ["A23", "A20", "TOPRAM"]) expect(await lamp(page, dark), dark).toBe(0);
  await key.click(); // RUN
  await expect(page.getByTestId("status")).toContainText("RUNNING");
  await expect(said(page)).toContainText(BANNER, { timeout: BOOT_BOUND });
  await expect(said(page)).toHaveText(/\*$/, { timeout: BOOT_BOUND });
  expect(await banners()).toBe(1); // a fresh screen
  await expect(page.getByTestId("tb-halt")).toBeEnabled();
  await ctl(page, "start").click(); // a hard reset through the bridge
  await expect.poll(banners, { timeout: BOOT_BOUND }).toBe(2);
  await expect(said(page)).toHaveText(/\*$/, { timeout: BOOT_BOUND });
});
