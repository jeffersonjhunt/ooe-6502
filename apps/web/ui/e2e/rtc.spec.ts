import { expect, test, type Page } from "@playwright/test";
import { openDebugger, powerOn } from "./ui";

// The north bridge's real-time clock on the Devices tab: set from this
// computer's clock when the page opened, and counting. This computer's clock
// is a fixed one here (the test time the gate uses, 2026-12-04 12:00:00, a
// Friday), the page's time zone UTC: the clock shown is then exactly known.

test.use({ timezoneId: "UTC" });
const FIXED = Date.UTC(2026, 11, 4, 12, 0, 0);

async function booted(page: Page) {
  await page.goto("./?sd=empty");
  await powerOn(page);
  await expect(page.getByTestId("crt-text")).toContainText("BACKPLANE BIOS 0.26", { timeout: 15_000 });
}

test("the Devices tab shows the clock, set from this computer's (a fixed clock, 2026-12-04 12:00 UTC), and it ticks", async ({ page }) => {
  test.setTimeout(45_000); // the boot's 15 s and the tick's 15 s
  await page.clock.setFixedTime(FIXED); // Date only: the page's frames and timers run as ever
  await booted(page);
  await openDebugger(page);
  await page.locator('[data-tab="dev"]').click();
  const rtc = page.getByTestId("dev-rtc");
  const time = rtc.locator('[data-reg="Time"]');
  await expect(time).toHaveText(/^2026-12-04 12:00:\d\d · Friday$/); // set from it, and counting the CPU's time since
  const first = await time.textContent();
  await expect(time).not.toHaveText(first!, { timeout: 15_000 }); // a second on, of emulated time: a slow browser takes longer
  await expect(rtc.locator('[data-reg="RTCCTL"]')).toContainText("TICK");
  await expect(rtc.locator('[data-reg="Control"]')).toHaveText("$00  square wave 1 Hz"); // as the bridge sets it up
  await expect(rtc.locator('[data-reg="Aging"]')).toHaveText("$00 · 25.00 °C");
});
