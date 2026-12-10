// Put the emulator core (oo1.mjs + oo1.wasm, built by tools/web_build.sh)
// in public/core, where the page loads it. OO1_CORE_DIR overrides where to find it.
// A missing core is an error, never a page that silently has no machine.
//
// And licenses.txt, beside the page (public/, so dist/), which Settings' About links: the notices of what the page
// and its demo card carry, each file's text as it is in the repository: the OO-1's MIT License, TRADEMARKS.md, GW-BASIC's
// (Microsoft's MIT License), mos6502's (the CPU core's, MIT), the screen font's (CC BY-SA 4.0), minimp3's (CC0),
// and the three page fonts' SIL Open Font License, each package's LICENSE from node_modules/@fontsource.
//
// And the demo card the page puts in the SD slot (test/host/sd/demo.sparse,
// OODOS 1.0.1's, made by oodos/tools/make_card.sh, frozen in the OO-1 kit's MANIFEST): there as demo-card.img.gz, the card's 32 MB
// whole, gzipped, for the page to unzip (DecompressionStream).
//
// That is the OO-1's page. VITE_MACHINE=oo2 (src/machine.ts) does the OO-2's instead, into public-oo2/ (its
// publicDir, vite.config.ts): oo2.mjs and oo2.wasm in its core/, and its licences.txt: the MIT License, TRADEMARKS.md, the screen
// font's CC BY-SA from the OO-2 kit the core embeds (OO2_KIT, apps/web/CMakeLists.txt's EMU_OO2_KIT), mos6502's
// (the 6502 core is linked too), minimp3's and the page fonts'. No GW-BASIC and no demo card: its card is fetched.
import { copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { gzipSync } from "node:zlib";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const ui = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const machine = process.env.VITE_MACHINE || "oo1";
if (machine !== "oo1" && machine !== "oo2") {
  console.error(`copy-core: VITE_MACHINE=${machine}: not a machine (oo1, oo2)`);
  process.exit(1);
}
const oo2 = machine === "oo2";
const publicDir = join(ui, oo2 ? "public-oo2" : "public");
const OO2_KIT = "oo2/0.12"; // apps/web/CMakeLists.txt's EMU_OO2_KIT: the font in oo2.wasm's BIOS is this kit's
const from = resolve(process.env.OO1_CORE_DIR ?? join(ui, "../../../build/web/apps/web"));
const to = join(publicDir, "core");
const files = [`${machine}.mjs`, `${machine}.wasm`];
const missing = files.filter((f) => !existsSync(join(from, f)));
if (missing.length) {
  console.error(`copy-core: ${missing.join(", ")} not in ${from}; build it with tools/web_build.sh`);
  process.exit(1);
}
mkdirSync(to, { recursive: true });
for (const f of files) copyFileSync(join(from, f), join(to, f));
console.log(`copy-core: ${from} -> ${oo2 ? "public-oo2" : "public"}/core`);

/** A card from its sparse dump: "oo1-sparse 1", "sectors N", then "LBA hex" for each sector that isn't zeros. */
export function fromSparse(text) {
  const lines = text.split("\n");
  if (lines[0] !== "oo1-sparse 1" || !lines[1]?.startsWith("sectors ")) throw new Error("not an oo1-sparse 1 dump");
  const card = Buffer.alloc(Number(lines[1].slice(8)) * 512);
  for (const line of lines.slice(2)) {
    if (!line) continue;
    const [lba, hex] = line.split(" ");
    const sector = Buffer.from(hex, "hex");
    if (sector.length !== 512 || Number(lba) * 512 >= card.length) throw new Error(`a bad sector line: ${lba}`);
    sector.copy(card, Number(lba) * 512);
  }
  return card;
}

const repo = resolve(ui, "../../..");
const fonts = ["inter", "jetbrains-mono", "vt323"].map((f) => [`A page font bundled with the page: @fontsource/${f}`, `apps/web/ui/node_modules/@fontsource/${f}/LICENSE`]);
const oo1Notices = [
  ["The OO-1: OODOS, the BIOS, the emulator and this page", "LICENSE"],
  ["The names and logos: trademarks of One Off Endeavors, LLC", "TRADEMARKS.md"],
  ["GW-BASIC, on the demo card (its LICENSE.TXT there)", "oo1/1.0/LICENSE-gwbasic.txt"],
  ["The emulator's CPU core, derived from gianlucag/mos6502", "licenses/mos6502_LICENSE"],
  ["The screen font, IBM VGA 8x16 from VileR's Ultimate Oldschool PC Font Pack", "oo1/1.0/LICENSE-CC-BY-SA-4.0.txt"],
  ["The sound card's MP3 decoder, minimp3", "licenses/minimp3_LICENSE"],
  ["The OO-AP's MBF arithmetic, derived from Microsoft GW-BASIC", "licenses/gwbasic_LICENSE"],
  ...fonts,
];
const oo2Notices = [
  ["The OO-2: the BIOS, the emulator and this page", "LICENSE"],
  ["The names and logos: trademarks of One Off Endeavors, LLC", "TRADEMARKS.md"],
  ["The emulator's 6502 core, derived from gianlucag/mos6502", "licenses/mos6502_LICENSE"],
  ["The screen font, IBM VGA 8x16 from VileR's Ultimate Oldschool PC Font Pack", `${OO2_KIT}/LICENSE-CC-BY-SA-4.0.txt`],
  ["The sound card's MP3 decoder, minimp3", "licenses/minimp3_LICENSE"],
  ["The OO-AP's MBF arithmetic, derived from Microsoft GW-BASIC", "licenses/gwbasic_LICENSE"],
  ...fonts,
];
const notices = oo2 ? oo2Notices : oo1Notices;
const rule = "=".repeat(78);
const text = notices.map(([what, path]) => `${rule}\n${what}\n(${path})\n${rule}\n\n${readFileSync(join(repo, path), "utf8").replace(/\s+$/, "")}\n`);
const name = oo2 ? "OO-2" : "OO-1";
writeFileSync(join(publicDir, "licenses.txt"), `The ${name} emulator's page: the licences of what it carries.\n\n${text.join("\n")}`);
console.log(`copy-core: the licences -> ${oo2 ? "public-oo2" : "public"}/licenses.txt`);

if (oo2) process.exit(0); // the OO-2's card isn't the build's: the page fetches it (docs/plans/oo2-web.md, W5)

const sparse = join(ui, "../../../test/host/sd/demo.sparse");
if (!existsSync(sparse)) {
  console.error(`copy-core: no ${sparse}; it is OODOS 1.0.1's demo card, committed (oo1/1.0/MANIFEST)`);
  process.exit(1);
}
writeFileSync(join(to, "demo-card.img.gz"), gzipSync(fromSparse(readFileSync(sparse, "utf8")), { level: 9 }));
console.log(`copy-core: ${sparse} -> public/core/demo-card.img.gz`);
