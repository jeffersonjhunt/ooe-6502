import { expect } from "@playwright/test";
import { BOOT_BOUND, openSettings } from "../ui";
import { CARD, CARD_NAME, test } from "./oodos";
import { atMonitor, BANNER, powerOn, said } from "./ui";

// What publishing the OO-2's page depends on (docs/plans/oo2-web.md, W6; S1 vendors it to /projects/oo-2/emulator/):
// its own core fetched with the build's version, the back link to its own project page, no catalog, About saying
// where its card comes from, and, published (OO2_BASE_URL), version.txt naming the kit and the card. The OO-1's is
// e2e/publish.spec.ts's.

test("the OO-2's core and its wasm are fetched with the build's version, and nothing of the OO-1's core", { tag: "@smoke" }, async ({ page }) => {
  const core: string[] = [];
  page.on("request", (r) => {
    if (r.url().includes("/core/")) core.push(r.url());
  });
  await atMonitor(page, { clear: false });
  const mjs = core.find((u) => u.includes("oo2.mjs"));
  const wasm = core.find((u) => u.includes("oo2.wasm"));
  expect(mjs).toMatch(/\/core\/oo2\.mjs\?v=[0-9a-f]{12}$/);
  expect(wasm).toMatch(/\/core\/oo2\.wasm\?v=[0-9a-f]{12}$/);
  expect(new URL(mjs!).searchParams.get("v")).toBe(new URL(wasm!).searchParams.get("v"));
  expect(core.filter((u) => /oo1\.|demo-card/.test(u))).toEqual([]);
});

test("the back link goes to the OO-2's project page; no Catalog…, and nothing asked of the OO-1's catalogs", async ({ page }) => {
  const catalogs: string[] = [];
  page.on("request", (r) => {
    if (r.url().includes("/catalogs/")) catalogs.push(r.url());
  });
  await atMonitor(page, { clear: false });
  const home = page.getByTestId("tb-home");
  await expect(home).toHaveAttribute("href", "/projects/oo-2/");
  await expect(home).toHaveAttribute("title", "The OO-2 project page");
  await openSettings(page);
  await expect(page.getByRole("button", { name: /Catalog/ })).toHaveCount(0);
  expect(catalogs).toEqual([]);
});

test("About says where OODOS's card comes from, and that it is checked", async ({ page }) => {
  await page.goto("./?sd=empty");
  await page.getByTestId("about-link").click();
  await expect(page.getByTestId("credits-card")).toHaveText(
    `OODOS's card is fetched from ${new URL(CARD.url).host}, and its sha256 is checked before it goes in the slot.`,
  );
  await expect(page.getByTestId("credits-card")).toBeInViewport();
});

test("served without the trailing slash, it goes to the slash and boots", async ({ page, baseURL }) => {
  // Published (OO2_BASE_URL), the page is a directory and its server answers it without the slash. vite preview
  // serves dist-oo2/ at /, which has no slash to leave off, so routes stand in for a directory URL: /emulator is the
  // page itself, and /emulator/... is dist-oo2/.
  let dir = new URL(baseURL!).pathname.replace(/\/$/, "");
  if (!dir) {
    dir = "/emulator";
    await page.route("**/emulator", async (route) => route.fulfill({ response: await page.request.get("./") }));
    await page.route("**/emulator/**", async (route) => {
      const url = new URL(route.request().url());
      url.pathname = url.pathname.replace("/emulator/", "/");
      route.fulfill({ response: await page.request.get(url.href) });
    });
  }
  await page.goto(`${dir}?from=site&sd=empty`);
  await expect(page).toHaveURL(new URL(`${dir}/?from=site&sd=empty`, baseURL).href);
  await powerOn(page);
  await expect(said(page)).toContainText(BANNER, { timeout: BOOT_BOUND });
});

// version.txt is written when the website publishes the page (S1), so only a published page has it: this case is
// defined only with OO2_BASE_URL, so a local run neither runs nor skips it (the gate counts skips).
if (process.env.OO2_BASE_URL) {
  test("version.txt names the ooe-6502 commit, the kit and the card with its sha256", { tag: "@smoke" }, async ({ request }) => {
    const res = await request.get("version.txt");
    expect(res.ok()).toBe(true);
    const text = await res.text();
    expect(text).toMatch(/^ooe-6502 [0-9a-f]{40}$/m);
    expect(text).toMatch(/\boo2\/\d+\.\d+\b/); // the kit, as its directory names it
    expect(text).toContain(`${CARD_NAME}.gz`);
    expect(text).toContain(CARD.gzipSha256);
  });
}
