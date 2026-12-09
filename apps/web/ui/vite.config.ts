import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, readFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { defineConfig, type Plugin } from "vitest/config";

// base "./": the built page works from any directory (dist/ as plain files).
// The emulator core is not bundled: scripts/copy-core.mjs puts oo1.mjs and
// oo1.wasm in public/core, and the page imports them at run time.
//
// Those two keep their names, and the demo card (demo-card.img.gz) its, so the
// page asks for them with ?v=<hash of their bytes>: a new core is a new URL, never a stale copy from a cache.
// VITE_HOME_URL, if set, makes the badge a link back to where the page is
// published from (the OO-1 project page on oneoffendeavors.com).
//
// One page per machine (src/machine.ts): VITE_MACHINE=oo1 (the default) builds the OO-1's, as it always was, from
// public/ into dist/; VITE_MACHINE=oo2 the OO-2's, from public-oo2/ (copy-core.mjs puts oo2.mjs and oo2.wasm in its
// core/) into dist-oo2/, so both can be served side by side. The OO-2's back link defaults to its project page
// (.env.production's is the OO-1's), and its title and description name it.
const MACHINES = ["oo1", "oo2"];
const machine = process.env.VITE_MACHINE || "oo1";
if (!MACHINES.includes(machine)) throw new Error(`VITE_MACHINE=${machine}: not a machine (${MACHINES.join(", ")})`);
process.env.VITE_MACHINE = machine; // the page's import.meta.env.VITE_MACHINE: set ones win over .env files
const oo2 = machine === "oo2";
if (oo2) process.env.VITE_HOME_URL ??= "/projects/oo-2/";
const publicDir = oo2 ? "public-oo2" : "public";

function coreVersion(): string {
  const files = [`${publicDir}/core/${machine}.mjs`, `${publicDir}/core/${machine}.wasm`];
  if (!files.every((f) => existsSync(f))) return "none";
  if (existsSync(`${publicDir}/core/demo-card.img.gz`)) files.push(`${publicDir}/core/demo-card.img.gz`); // the demo card too
  const hash = createHash("sha256");
  for (const f of files) hash.update(readFileSync(f));
  return hash.digest("hex").slice(0, 12);
}

/** The OO-2's page names itself in its title and description (the OO-1's index.html is left as it is). */
function oo2Html(): Plugin {
  return {
    name: "oo2-html",
    transformIndexHtml: (html) =>
      html
        .replaceAll("OO-1 Workbench", "OO-2 Workbench")
        .replace(
          "The OO-1 (One Off One), a homebrew W65C02S computer, emulated in the browser: CRT terminal, front panel and debugger",
          "The OO-2 (One Off Two), a homebrew W65C816S computer, emulated in the browser: CRT terminal, front panel and debugger",
        )
        .replace(
          "A homebrew W65C02S computer, emulated in the browser: Woz Monitor, front panel and debugger",
          "A homebrew W65C816S computer, emulated in the browser: its ROM's monitor, front panel and debugger",
        ),
  };
}

/**
 * Every page build is scanned for the owner's protected ROMs, disks and tunes where it's made, so the site only ever
 * copies a scanned build (tools/release/web-romscan.sh, after Vite has written the build). The control is the kit ROM
 * the page's core embeds: the OO-1 kit's, or EMU_OO2_KIT's (apps/web/CMakeLists.txt, copy-core.mjs's OO2_KIT). A
 * match, or no fixtures to scan against, fails the build. OOE_ROMSCAN=off builds without the scan, saying so: such a
 * build isn't for publishing.
 */
function romScan(): Plugin {
  const repo = resolve(dirname(fileURLToPath(import.meta.url)), "../../..");
  const control = join(repo, oo2 ? "oo2/0.12/bios.rom" : "oo1/1.0/bios.rom");
  let outDir = "";
  return {
    name: "romscan",
    apply: "build",
    configResolved: (config) => {
      outDir = resolve(config.root, config.build.outDir);
    },
    closeBundle: () => {
      if (process.env.OOE_ROMSCAN === "off") {
        console.warn(`romscan: OOE_ROMSCAN=off: ${outDir} is NOT scanned for protected material; don't publish it`);
        return;
      }
      const fixtures = process.env.OOE_FIXTURES || join(repo, "test/host/fixtures");
      const r = spawnSync(join(repo, "tools/release/web-romscan.sh"), [outDir, fixtures, control], { stdio: "inherit" });
      if (r.status !== 0)
        throw new Error(
          r.status === 2
            ? "romscan: the build can't be scanned (above); fetch the fixtures, or OOE_ROMSCAN=off for a build not to publish"
            : "romscan: the build holds protected material (above)",
        );
    },
  };
}

export default defineConfig({
  base: "./",
  publicDir,
  plugins: oo2 ? [oo2Html(), romScan()] : [romScan()],
  define: { "import.meta.env.VITE_CORE_VERSION": JSON.stringify(coreVersion()) },
  build: { target: "es2022", ...(oo2 ? { outDir: "dist-oo2" } : {}) },
  preview: oo2 ? { port: 4174 } : {},
  test: {
    include: ["src/**/*.test.ts"],
    environment: "node",
  },
});
