/**
 * The machine this page is built for: one WebUI source, one build per machine (docs/plans/oo2-web.md, "How the
 * machine is chosen"). `VITE_MACHINE` (oo1, the default, or oo2) picks it at build time, vite.config.ts checks it,
 * and MACHINE below is a constant of the build: the page loads that machine's core and shows only its panels.
 *
 * The OO-1's profile is the page as it was before there was a choice, written as data: nothing in it may change
 * what the OO-1's page does (its e2e specs, unedited, are the guard).
 */

import oo2Card from "./oo2-card.json";

export type MachineId = "oo1" | "oo2";

/**
 * A card published beside the site (assets.oneoffendeavors.com), which the page fetches at each visit and puts in the
 * slot only if its sha256 is the one pinned here: the gzip's as sent, then the image's. Which card is
 * src/oo2-card.json's, the one place it is named (tools/fetch_oo2_card.py, the tests' copy, reads it too).
 */
export interface PublishedCard {
  /** Where it is published: a .img.gz. */
  url: string;
  /** Its name in the slot: the file's, without .gz. */
  name: string;
  /** The .img.gz's sha256, as published. */
  gzipSha256: string;
  /** The image's, unzipped: what is checked when a server sends it unzipped. */
  imageSha256: string;
}

/** The OO-2's card: OODOS 2.x's, from src/oo2-card.json. */
export const OO2_CARD: PublishedCard = {
  url: oo2Card.url,
  name: oo2Card.url.slice(oo2Card.url.lastIndexOf("/") + 1).replace(/\.gz$/, ""),
  gzipSha256: oo2Card.gzipSha256,
  imageSha256: oo2Card.imageSha256,
};

/** Settings' rows, and the bars and pills that go with them. */
export interface MachineRows {
  /** The BIOS row: a BIOS of your own, kept in localStorage. */
  bios: boolean;
  /** Apple II mode: the IIe ROM rows, the Apple bar's Start and the strip's Reset and Reboot. */
  appleRoms: boolean;
  /** The Disk II's two drives. */
  disk: boolean;
  /** The SD card's slot. */
  sd: boolean;
  /** Play .sid… */
  sid: boolean;
  /** The serial card's joysticks (shown once the machine says it has the ports). */
  joysticks: boolean;
  /** Catalog…, when the build names a catalog (VITE_CATALOG_BASE). */
  catalog: boolean;
}

export interface MachineProfile {
  id: MachineId;
  /** "OO-1": the toolbar, the strip, the panel's badge, the power hint. */
  name: string;
  /** "One Off One": the toolbar's subtitle and the panel's. */
  longName: string;
  /** The core's files beside the page: core/<core>.mjs and core/<core>.wasm. */
  core: string;
  /** The machine file built into the core. */
  machineFile: string;
  /** localStorage's prefix (`<storage>.swr`) and IndexedDB's database: nothing is shared between machines. */
  storage: string;
  /** The CPU's addresses: 16 bits (a 6502's), or 24 (a 65C816's, read with peekLong). */
  cpuBits: 16 | 24;
  /** I/O space as the port reads it (peekIo): $000-$FFF on the OO-1, $0000-$FFFF ($F80000 up) on the OO-2. */
  ioSize: number;
  /** The USB card's block in I/O space, as peekIo reads it: $580 ($C580) on the OO-1, $B000 ($F8B000) on the OO-2. */
  usbIo: number;
  /** The key strip's Break (HID Pause): OODOS 2.x's Break, which a Mac keyboard has no key for. */
  breakKey: boolean;
  /** Display's keyboard, in a word: what the monitor's label says of it when the visitor points at it. */
  keyboardNote: string;
  /** The front panel's switch register and address lamps: A0-A19, or A0-A23 (the Console card's revision 2). */
  panelBits: 20 | 24;
  /** The panel's TOPRAM lamp (the OO-2's: the cycle is for the RAM under the top megabyte). */
  topram: boolean;
  rows: MachineRows;
  /** The card the page puts in the SD slot at each visit: the core's demo card, a published one checked by its sums, or none. */
  card: "demo" | PublishedCard | null;
  /** Whether the page starts the machine on. Off: the visitor's turn of the key is the cold start. */
  startOn: boolean;
  /** The SD row's hint: what the ROM's monitor does with a card. */
  sdHint: string;
  /** The line under the panel, before "About and credits". */
  note: string;
}

const OO1: MachineProfile = {
  id: "oo1",
  name: "OO-1",
  longName: "One Off One",
  core: "oo1",
  machineFile: "/machines/backplane.machine",
  storage: "oo1",
  cpuBits: 16,
  ioSize: 0x1000,
  usbIo: 0x580,
  breakKey: false,
  keyboardNote: "The USB card's keyboard is a US layout; on another layout, Terminal types yours",
  panelBits: 20,
  topram: false,
  rows: { bios: true, appleRoms: true, disk: true, sd: true, sid: true, joysticks: true, catalog: true },
  card: "demo",
  startOn: false,
  sdHint: "C809R lists the card; C80CR boots its /BOOT.BIN",
  note: "Your ROMs, disks and card images stay in this browser. ",
};

const OO2: MachineProfile = {
  id: "oo2",
  name: "OO-2",
  longName: "One Off Two",
  core: "oo2",
  machineFile: "/machines/oo-2.machine",
  storage: "oo2",
  cpuBits: 24,
  ioSize: 0x10000,
  usbIo: 0xb000,
  breakKey: true,
  // The card's revision 2 starts with Caps Lock on, as OODOS 2.x's User's Guide says (chapter 1).
  keyboardNote:
    "The USB card's keyboard is a US layout, with Caps Lock on from power-up: letters come as capitals unless Shift is held. On another layout, Terminal types yours",
  panelBits: 24,
  topram: true,
  // Apple IIe mode, the BIOS row and the catalog are deferred on the OO-2 (the plan's "Deferred").
  rows: { bios: false, appleRoms: false, disk: false, sd: true, sid: true, joysticks: true, catalog: false },
  card: OO2_CARD, // OODOS's card, from the site, checked (docs/plans/oo2-web.md, W5)
  startOn: false,
  sdHint: "At the monitor, B reads the card's boot sector; S boots its /BOOT.BIN",
  note: "Your card images and tunes stay in this page. ",
};

export const PROFILES: Readonly<Record<MachineId, MachineProfile>> = { oo1: OO1, oo2: OO2 };

/** The profile for a build's VITE_MACHINE: unset or empty is the OO-1; a name that is no machine throws. */
export function profileFor(id: string | undefined): MachineProfile {
  if (!id) return OO1;
  if (id === "oo1" || id === "oo2") return PROFILES[id];
  throw new Error(`VITE_MACHINE=${id}: not a machine (oo1, oo2)`);
}

/**
 * This build's machine: a constant of the build, so the other machine's profile and branches fold away. vite.config.ts
 * has already refused a VITE_MACHINE that is no machine.
 */
export const MACHINE: MachineProfile = import.meta.env.VITE_MACHINE === "oo2" ? OO2 : OO1;
