import { existsSync } from "node:fs";
import { defineConfig, devices } from "@playwright/test";

// The built page (npm run build) served by `vite preview`, in headless Chromium and WebKit; or, with
// OO1_BASE_URL (the page's URL), the page where it is published, and no server of our own. It is a
// directory: the specs go to "./".
//
// The OO-2's page (VITE_MACHINE=oo2 npm run build, into dist-oo2/) has its own projects, oo2-chromium and oo2-webkit,
// over e2e/oo2/, served on a second port, or OO2_BASE_URL for the published page. They are there once that page is
// built (or OO2_BASE_URL is set), so a run of the OO-1's alone needs nothing of the OO-2's. The OO-1's projects
// leave e2e/oo2/ out. OO2_BASE_URL alone is a run of the published OO-2's page alone: no OO-1 projects, and no server
// of ours to start (a checkout with no OO-1 build would wait on it and time out).
const published = process.env.OO1_BASE_URL?.replace(/\/?$/, "/");
const published2 = process.env.OO2_BASE_URL?.replace(/\/?$/, "/");
const oo2 = !!published2 || existsSync("dist-oo2/index.html");
const oo1 = !!published || !published2;
const OO2_LOCAL = "http://127.0.0.1:4174/";

const chrome = { ...devices["Desktop Chrome"], viewport: { width: 1280, height: 860 } };
const safari = { ...devices["Desktop Safari"], viewport: { width: 1440, height: 800 }, deviceScaleFactor: 2 }; // a Retina Mac

export default defineConfig({
  testDir: "e2e",
  timeout: 180_000, // bounds a failure, not a wait: room for a boot path's BOOT_BOUND (e2e/ui.ts) on a loaded machine
  fullyParallel: true,
  // No retries: every wait is on the machine or the page, never on the clock (ooe-6502 issue 85), so a test that
  // fails once has found something.
  retries: 0,
  reporter: [["list"]],
  use: { baseURL: published ?? "http://127.0.0.1:4173/", viewport: { width: 1280, height: 860 } },
  // Chromium, and WebKit for Safari on the Mac: they lay out the CRT differently enough to matter.
  projects: [
    ...(oo1
      ? [
          { name: "chromium", testIgnore: "oo2/**", use: chrome },
          { name: "webkit", testIgnore: "oo2/**", use: safari },
        ]
      : []),
    ...(oo2
      ? [
          { name: "oo2-chromium", testDir: "e2e/oo2", use: { ...chrome, baseURL: published2 ?? OO2_LOCAL } },
          { name: "oo2-webkit", testDir: "e2e/oo2", use: { ...safari, baseURL: published2 ?? OO2_LOCAL } },
        ]
      : []),
  ],
  webServer: [
    ...(published || !oo1 ? [] : [{ command: "npx vite preview --host 127.0.0.1 --port 4173 --strictPort", url: "http://127.0.0.1:4173/", reuseExistingServer: false }]),
    ...(oo2 && !published2
      ? [{ command: "VITE_MACHINE=oo2 npx vite preview --host 127.0.0.1 --port 4174 --strictPort", url: OO2_LOCAL, reuseExistingServer: false }]
      : []),
  ],
});
