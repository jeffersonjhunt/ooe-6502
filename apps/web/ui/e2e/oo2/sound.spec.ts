import { expect } from "@playwright/test";
import { fakeSid } from "../../src/port/fake-sid";
import { openSettings, powerOn } from "../ui";
import { pastSplash, test } from "./oodos";

// The OO-2's sound: its protocol sound card's engine (DpSound) feeds the same speaker and Sound button as the OO-1's
// card does (docs/plans/oo2-web.md, W3): the splash's sound heard at power-on, and a .sid played.

const peak = async (page: import("@playwright/test").Page) => Number(await page.getByTestId("tb-sound").getAttribute("data-peak"));

test("Sound on, then the key to RUN: the splash's sound is heard", { tag: "@smoke" }, async ({ page }) => {
  test.setTimeout(60_000);
  await page.goto("./?sd=empty"); // the slot empty, as before the page had its card: the BIOS's monitor
  await expect(page.getByTestId("status")).toHaveText("POWER OFF", { timeout: 15_000 });
  const sound = page.getByTestId("tb-sound");
  await sound.click(); // the gesture a browser waits for
  await expect(sound).toHaveAttribute("aria-pressed", "true");
  await powerOn(page);
  await expect.poll(() => peak(page), { timeout: 15_000 }).toBeGreaterThan(0.05); // the boot sound, while the splash shows
  await pastSplash(page);
  await expect.poll(() => peak(page), { timeout: 15_000 }).toBeLessThan(0.01); // over by itself
});

test("Play .sid: a tune of our own on the OO-2's sound card, heard, then stopped", async ({ page }) => {
  test.setTimeout(60_000);
  await page.goto("./?sd=empty"); // the slot empty, as before the page had its card: the BIOS's monitor
  await powerOn(page);
  await pastSplash(page); // the boot sound over, so the tune is all that plays
  await expect(page.getByTestId("tb-sound")).toHaveAttribute("aria-pressed", "false");
  await openSettings(page);
  const chooser = page.waitForEvent("filechooser");
  await page.getByTestId("sid-play").click(); // Sound goes on in this click
  await (await chooser).setFiles({ name: "tone.sid", mimeType: "application/octet-stream", buffer: Buffer.from(fakeSid({ songs: 2 })) });
  await expect(page.getByTestId("sid-song")).toHaveText("1/2");
  await expect(page.getByTestId("tb-sound")).toHaveAttribute("aria-pressed", "true");
  await expect.poll(() => peak(page), { timeout: 10_000 }).toBeGreaterThan(0.1);
  await page.getByTestId("sid-stop").click();
  await expect(page.getByTestId("sid-pill")).toBeHidden();
  await expect.poll(() => peak(page), { timeout: 10_000 }).toBeLessThan(0.01);
});
