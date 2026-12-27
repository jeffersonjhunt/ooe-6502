/**
 * The Settings drawer's content, in sections: ROMs (the BIOS, and Apple II
 * mode's ROMs), Disk II (the two drives), SD card, Sound (a .sid tune),
 * Joysticks (the serial card's two: gamepads, and the Keys switch),
 * Controllers (which gamepad is which, and its buttons: ui/controllers.ts),
 * Display (the phosphor) and About (the credits). The rows are the media's
 * own (ui/bios.ts, apple-bar.ts, disk-bar.ts, sd-bar.ts, sid-bar.ts, joysticks.ts); a
 * section with nothing to show on this machine (no SD card, say) hides.
 * Joysticks and Controllers, headings and all, are hidden until the machine
 * is open and has the ports (show(), from main.ts with caps.joysticks).
 *
 * The OO-2's page has a CPU card section too (ooe-6502 issue 114): CPU 1, the dual-816 card's second CPU, Off (the
 * default) or On, kept, taking effect at the next power on (cpu1Row()).
 */

import { BEST_IN } from "./browser";
import { PHOSPHORS, type Phosphor } from "../crt/crt";
import { MACHINE, type MachineProfile } from "../machine";
import type { MachinePort } from "../port/machine-port";
import { h, prefs, segmented } from "./dom";

export type SettingsSection = "roms" | "disk" | "sd" | "sound" | "joysticks" | "controllers" | "cpu" | "display" | "about";

/** Colour, P1, P3 or P4, remembered; `onPick` hears the kept one at once. */
export function phosphorPicker(onPick: (p: Phosphor) => void): HTMLElement {
  const saved = prefs.get("phosphor") as Phosphor | null;
  const phosphor: Phosphor = saved && saved in PHOSPHORS ? saved : "p3";
  const seg = segmented<Phosphor>(
    "Phosphor",
    [
      { value: "colour", text: "Colour", swatch: "linear-gradient(90deg,#e33,#3c3,#36f)" },
      { value: "p1", text: "P1", swatch: PHOSPHORS.p1.fg },
      { value: "p3", text: "P3", swatch: PHOSPHORS.p3.fg },
      { value: "p4", text: "P4", swatch: PHOSPHORS.p4.fg },
    ],
    phosphor,
    (p) => {
      onPick(p);
      prefs.set("phosphor", p);
    },
  );
  onPick(phosphor);
  return seg.element;
}

/**
 * The CPU card's row: CPU 1 Off or On, remembered (prefs "cpu1"), the port's switch set at once (before connect(): the
 * first power on's). It takes effect at the next power on. connected(socket) says, under it, whether this machine's file
 * has CPU 1's line: without one the socket stays empty whatever the switch says.
 */
export function cpu1Row(port: Pick<MachinePort, "setCpu1">) {
  const on = prefs.get("cpu1") === "on";
  port.setCpu1(on);
  const note = h("p", { class: "row-note", role: "status", "data-testid": "cpu1-note" }, "Takes effect at the next power on.");
  const seg = segmented<"off" | "on">(
    "CPU 1",
    [
      { value: "off", text: "Off", title: "One CPU, as the card ships (the default)" },
      { value: "on", text: "On", title: "The dual-816 card's second CPU fitted" },
    ],
    on ? "on" : "off",
    (v) => {
      prefs.set("cpu1", v);
      port.setCpu1(v === "on");
    },
  );
  let socketNote = "";
  const element = h("div", { class: "rows", "data-testid": "cpu1-row" }, h("div", { class: "row plain" }, h("span", { class: "name" }, "CPU 1"), seg.element), note);
  const connected = (socket: boolean) => {
    socketNote = socket ? "" : " This machine's file has no CPU 1 line, so the socket stays empty.";
    note.textContent = `The dual-816 card's second CPU. Takes effect at the next power on.${socketNote}`;
  };
  return { element, connected };
}

const link = (href: string, text: string) => h("a", { href, target: "_blank", rel: "noopener" }, text);

/** The products' statement (oocs docs/licensing.md), word for word: the owner's (2026-12-10). */
export const STATEMENT =
  "Third-party components are covered by their own licences, as stated in their source. All other code is Copyright (c) 2024–2026 Jefferson J. Hunt. Released under the MIT License. One Off Endeavors, OOCS, OO-1, OO-2, OODOS and One Off Emulator, and their logos, are trademarks of One Off Endeavors, LLC, used only with its written permission. Source: https://github.com/jeffersonjhunt";

/**
 * The page's credits: whose the code is that the page and its demo card carry, under the MIT License, each notice's
 * text in licenses.txt beside the page (scripts/copy-core.mjs); and the fonts it carries say whose they are. The
 * products' statement (STATEMENT) comes first. The OO-2's page carries no demo card, GW-BASIC or Woz Monitor (its
 * ROM's monitor is its own).
 */
export function credits(machine: MachineProfile = MACHINE): HTMLElement {
  const ofl = () => link("https://openfontlicense.org/", "SIL Open Font License 1.1");
  const mit = () => link("licenses.txt", "MIT License");
  const oo1 = machine.id === "oo1";
  const code = oo1
    ? [
        "OODOS, the BIOS and the emulator: © Jefferson J. Hunt, ",
        mit(),
        ". GW-BASIC on the demo card: © Microsoft Corporation, ",
        mit(),
        " (its LICENSE.TXT is on the card). The CPU core is derived from gianlucag/mos6502, © 2017 Gianluca Ghettini, ",
        mit(),
        ".",
      ]
    : [
        `The ${machine.name}'s BIOS and the emulator: © Jefferson J. Hunt, `,
        mit(),
        ". The emulator's 6502 core is derived from gianlucag/mos6502, © 2017 Gianluca Ghettini, ",
        mit(),
        ".",
      ];
  return h(
    "div",
    { class: "credits", "data-testid": "credits" },
    // The products' statement first, then the details: whose each part is, under which licence.
    h("p", { "data-testid": "credits-statement" }, STATEMENT),
    h("p", { "data-testid": "credits-code" }, ...code),
    // The ROM's Woz Monitor (backplane/bios/wozmon.s): attribution only, the owner's line (2026-11-30).
    ...(oo1 ? [h("p", { "data-testid": "credits-woz" }, "Woz Monitor by Steve Wozniak (1976), as adapted by Ben Eater.")] : []),
    // The BIOS's font is CC BY-SA 4.0 (backplane/bios/font): the page carries it, so it says whose it is.
    h(
      "p",
      {},
      "Screen font: IBM VGA 8×16 from ",
      link("https://int10h.org/oldschool-pc-fonts/", "VileR's Ultimate Oldschool PC Font Pack"),
      ", ",
      link("https://creativecommons.org/licenses/by-sa/4.0/", "CC BY-SA 4.0"),
      ". Page fonts: ",
      link("https://rsms.me/inter/", "Inter"),
      " (The Inter Project Authors), ",
      link("https://www.jetbrains.com/lp/mono/", "JetBrains Mono"),
      " (The JetBrains Mono Project Authors) and ",
      link("https://fonts.google.com/specimen/VT323", "VT323"),
      " (The VT323 Project Authors), under the ",
      ofl(),
      ", bundled with the page.",
    ),
    h("p", { "data-testid": "best-in" }, BEST_IN),
    h(
      "p",
      {},
      oo1
        ? "Apple II mode runs your own Apple IIe ROM and disks: they stay in this browser and are never uploaded. So does a BIOS of your own; an SD card image stays in this page."
        : "An SD card image or a tune of your own stays in this page: it is never uploaded.",
    ),
    // A card the page fetches from the site (the OO-2's, W5): where from, and that it is checked (the owner, 2026-12-05).
    ...(typeof machine.card === "object" && machine.card
      ? [h("p", { "data-testid": "credits-card" }, `OODOS's card is fetched from ${new URL(machine.card.url).host}, and its sha256 is checked before it goes in the slot.`)]
      : []),
  );
}

export interface SettingsParts {
  roms: HTMLElement[];
  drives: HTMLElement[];
  sd: HTMLElement;
  sound: HTMLElement;
  joysticks: HTMLElement;
  controllers: HTMLElement;
  phosphor: HTMLElement;
  /** The CPU card's row (cpu1Row()): the OO-2's; none, and the section hides. */
  cpu1?: HTMLElement;
}

export function settingsPanel(parts: SettingsParts) {
  const heads = {} as Record<SettingsSection, HTMLElement>;
  const sections = {} as Record<SettingsSection, HTMLElement>;
  const section = (id: SettingsSection, title: string, ...body: HTMLElement[]) => {
    heads[id] = h("h3", { class: "lbl", id: `set-${id}`, tabindex: "-1" }, title);
    sections[id] = h("section", { class: `set-sec set-${id}`, "aria-labelledby": `set-${id}`, "data-testid": `settings-${id}` }, heads[id], ...body);
    return sections[id];
  };
  const header = h("div", { class: "drawer-h" }, h("h2", {}, "Settings"));
  const element = h(
    "aside",
    { class: "settings", "aria-label": "Settings", "data-testid": "settings" },
    header,
    h(
      "div",
      { class: "settings-b" },
      section("roms", "ROMs", ...parts.roms),
      section("disk", "Disk II", ...parts.drives),
      section("sd", "SD card", parts.sd),
      section("sound", "Sound", parts.sound),
      section("joysticks", "Joysticks", parts.joysticks),
      section("controllers", "Controllers", parts.controllers),
      section("cpu", "CPU card", ...(parts.cpu1 ? [parts.cpu1] : [])),
      section("display", "Display", h("div", { class: "row plain" }, h("span", { class: "name" }, "Phosphor"), parts.phosphor)),
      section("about", "About", credits()),
    ),
  );
  sections.cpu.hidden = !parts.cpu1;
  sections.joysticks.hidden = true; // until the machine says it has them
  sections.controllers.hidden = true;
  /** The heading to show and focus for a section. */
  const at = (s: SettingsSection) => heads[s];
  /** Show or hide a whole section, its heading included. */
  const show = (s: SettingsSection, on: boolean) => {
    sections[s].hidden = !on;
  };
  return { element, header, at, show };
}
