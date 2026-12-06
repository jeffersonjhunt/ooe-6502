/**
 * The SD card's row in Settings: the card's light (on while it works on a
 * command), its name and size, Protect (its write-protect switch), Save and
 * Eject; Insert… (an image of your own: whole 512-byte sectors, raw or FAT
 * as a PC formats it) while the slot is empty. And its pill in the status
 * strip (SD and the size, the light mirrored), which opens Settings at the
 * card. Shown when the machine has the card. C809R at the monitor lists
 * it, C80CR boots its /BOOT.BIN.
 *
 * The card stays in the page only: it is never uploaded, and not kept in
 * this browser either (a card is megabytes). Once the machine writes to it
 * the note says so, Save downloads it with the writes, and leaving the
 * page, Eject, or putting another card in asks first. A card over MAX_CARD
 * is refused before it is read: the core's memory stops at 2 GB.
 *
 * At each visit the page puts its demo card in (demo(): OODOS, its
 * utilities and a README, made afresh from the build's copy each time), so
 * power-on boots OODOS. Insert… stays while it's in: a card of your own
 * takes its place. Eject it and the next power-on is the Woz Monitor.
 * The OO-2's page puts in OODOS's card from the site instead
 * (fetchPublishedCard()), only if its sha256 is the one the page pins.
 */

import type { PublishedCard } from "../machine";
import type { FrameState, MachinePort, SdInfo } from "../port/machine-port";
import type { CatalogButtonMaker } from "./catalog";
import { h, passFocus } from "./dom";

/** The demo card's name in the slot. */
export const DEMO_NAME = "oodos-demo.img";

/**
 * The demo card from `url` (demo-card.img.gz, next to the core), unzipped. A server that sent it already unzipped
 * (Content-Encoding: gzip) is fine too: the gzip magic says which.
 */
export async function fetchDemoCard(url: string, get: typeof fetch = fetch): Promise<Uint8Array> {
  const r = await get(url);
  if (!r.ok) throw new Error(`${r.status} ${r.statusText}`.trim());
  return ungzip(new Uint8Array(await r.arrayBuffer()));
}

/** Bytes' SHA-256 in hex, by SubtleCrypto: there in a secure context (https, or localhost) only. */
export async function sha256(bytes: Uint8Array): Promise<string> {
  if (!globalThis.crypto?.subtle) throw new Error("the page can't check a card here (it needs https or localhost)");
  const sum = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes as Uint8Array<ArrayBuffer>));
  return Array.from(sum, (b) => b.toString(16).padStart(2, "0")).join("");
}

/**
 * A card published beside the site, unzipped, if it is the one the page pins (src/machine.ts): the gzip's sha256 is
 * checked before anything is unzipped, then the image's. A server that sent it already unzipped (Content-Encoding:
 * gzip) is checked by the image's alone. Anything else throws, saying why: a fetch that failed, or bytes that aren't
 * the card.
 */
export async function fetchPublishedCard(card: Pick<PublishedCard, "url" | "gzipSha256" | "imageSha256">, get: typeof fetch = fetch): Promise<Uint8Array> {
  let r: Response;
  try {
    r = await get(card.url);
  } catch {
    throw new Error(`${new URL(card.url).host} didn't answer`); // offline, or refused (CORS): the browser says no more
  }
  if (!r.ok) throw new Error(`${r.status} ${r.statusText}`.trim());
  const bytes = new Uint8Array(await r.arrayBuffer());
  const zipped = bytes[0] === 0x1f && bytes[1] === 0x8b;
  const wrong = "what came isn't the card published (its sha256 doesn't match)";
  if (zipped && (await sha256(bytes)) !== card.gzipSha256) throw new Error(wrong);
  const image = zipped ? await ungzip(bytes) : bytes;
  if ((await sha256(image)) !== card.imageSha256) throw new Error(wrong);
  return image;
}

/** Bytes unzipped if they start with gzip's magic, else as they are (the catalog's images too, ui/catalog.ts). */
export async function ungzip(bytes: Uint8Array): Promise<Uint8Array> {
  if (bytes[0] !== 0x1f || bytes[1] !== 0x8b) return bytes;
  const out = new Blob([bytes as Uint8Array<ArrayBuffer>]).stream().pipeThrough(new DecompressionStream("gzip"));
  return new Uint8Array(await new Response(out).arrayBuffer());
}

/** The biggest card the page takes: the core holds it, and its memory stops at 2 GB. */
export const MAX_CARD = 1024 * 1024 * 1024;

/** "32 MB", "1440 KB": a card's size from its sectors. */
export function cardSize(sectors: number): string {
  const kb = sectors / 2;
  return kb >= 1024 && kb % 1024 === 0 ? `${kb / 1024} MB` : kb >= 10240 ? `${Math.round(kb / 1024)} MB` : `${kb} KB`;
}

export function sdBar(
  port: MachinePort,
  download: (name: string, bytes: Uint8Array) => void,
  win: Pick<Window, "addEventListener" | "confirm"> = window,
  hooks: { open?: (from: HTMLElement) => void; catalog?: CatalogButtonMaker; hint?: string } = {},
) {
  const picker = h("input", { type: "file", hidden: true, "data-testid": "sd-file" });
  const light = h("span", { class: "led disk-led", title: "The SD card's light: on while it works", "data-testid": "sd-light" });
  const name = h("div", { class: "name", "data-testid": "sd-name" }, "The slot");
  const meta = h("div", { class: "meta", "data-testid": "sd-meta" }, "empty");
  const insert = h("button", { class: "tbtn", type: "button", "aria-label": "Insert an SD card", title: "A card image of your own (raw, or FAT as a PC formats it): it stays in this page", "data-testid": "sd-insert" }, "Insert…");
  const protect = h("button", { class: "tbtn", type: "button", "aria-pressed": "false", "aria-label": "Protect the SD card", title: "The card's write-protect switch", "data-testid": "sd-protect" }, "Protect");
  const save = h("button", { class: "tbtn", type: "button", "aria-label": "Save the SD card", title: "Download the card as it is now, with the machine's writes", "data-testid": "sd-save" }, "Save");
  const eject = h("button", { class: "tbtn", type: "button", "aria-label": "Eject the SD card", title: "Take the card out", "data-testid": "sd-eject" }, "Eject");
  const note = h("p", { class: "row-note", role: "status", "data-testid": "sd-note" });
  const catalog = hooks.catalog?.("sd", (n, size, read, how) => putCard(n, size, read, how.protect), "sd-catalog");
  const element = h(
    "div",
    { class: "row-wrap", hidden: true, "data-testid": "sd-bar" },
    h("div", { class: "row" }, picker, light, h("div", { class: "what" }, name, meta), protect, save, eject, insert, ...(catalog ? [catalog.button] : [])),
    note,
  );
  const pillLight = h("span", { class: "led disk-led" });
  const pillText = h("span", {});
  const pill = h("button", { class: "pill", type: "button", hidden: true, "data-testid": "pill-sd" }, pillLight, pillText);
  pill.addEventListener("click", () => hooks.open?.(pill));

  let info: SdInfo | null = null;
  let present = false;
  let demoIn = false; // the slot has the page's demo card, as it went in (a card of the visitor's replaces it)
  const HINT = hooks.hint ?? "C809R lists the card; C80CR boots its /BOOT.BIN"; // the machine's monitor's
  const DEMO_HINT = "The demo card: power-on boots OODOS from it. Eject it for the Woz Monitor, or Insert… a card of your own";
  const say = (text: string) => (note.textContent = text);
  /** Unsaved writes: may they go? */
  const letGo = (doing: string) => !info?.changed || win.confirm(`${doing}? The machine's writes to ${info.name} aren't saved: Save keeps them.`);
  const show = () => {
    name.textContent = info ? info.name : "The slot";
    meta.textContent = info ? `${cardSize(info.sectors)}${info.changed ? " · changed since loaded" : ""}` : "empty";
    insert.hidden = !!info && !demoIn;
    catalog?.follow(insert);
    protect.hidden = save.hidden = eject.hidden = !info;
    protect.setAttribute("aria-pressed", String(!!info?.writeProtected));
    protect.classList.toggle("on", !!info?.writeProtected);
    save.classList.toggle("on", !!info?.changed);
    pill.hidden = !present || !info;
    pillText.textContent = info ? `SD ${cardSize(info.sectors)}` : "";
    pill.title = info ? `The SD card: ${info.name}${info.changed ? ", written to" : ""}. Open in Settings` : "";
  };

  /** A card of the visitor's in: Insert…'s file, or the catalog's (protect: write-protected). @returns null, or why not. */
  const putCard = async (cardName: string, size: number, read: () => Promise<Uint8Array>, protect = false): Promise<string | null> => {
    const tooBig = `${cardName}: over 1 GB, more than this page can hold`;
    if (size > MAX_CARD) return say(tooBig);
    if (!letGo(`Put ${cardName} in`)) return "";
    let why: string | null = null;
    try {
      const bytes = await read();
      if (bytes.length > MAX_CARD) throw new Error(tooBig);
      info = await port.insertSd(bytes, cardName);
      demoIn = false;
      if (protect) {
        port.setSdWriteProtect(true);
        info = { ...info, writeProtected: true };
      }
      say(HINT);
    } catch (err) {
      why = say(String(err instanceof Error ? err.message : err));
    }
    show();
    if (info) passFocus(insert, eject);
    return why;
  };
  insert.addEventListener("click", () => picker.click());
  picker.addEventListener("change", async () => {
    const f = picker.files?.[0];
    picker.value = "";
    if (!f) return;
    await putCard(f.name, f.size, async () => new Uint8Array(await f.arrayBuffer()));
  });
  protect.addEventListener("click", () => {
    if (!info) return;
    const on = !info.writeProtected;
    port.setSdWriteProtect(on);
    info = { ...info, writeProtected: on };
    show();
  });
  save.addEventListener("click", async () => {
    if (!info) return;
    try {
      download(info.name, await port.saveSd());
      info = { ...info, changed: false };
      say("");
    } catch (err) {
      say(String(err instanceof Error ? err.message : err));
    }
    show();
  });
  eject.addEventListener("click", () => {
    if (!letGo("Eject the card")) return;
    port.ejectSd();
    info = null;
    demoIn = false;
    say("");
    show();
    passFocus(eject, insert); // Eject is gone: the keyboard stays on the row
  });
  // Unsaved writes: ask before the page goes, and the card with it; unless the page asked already (waive).
  let waived = false;
  win.addEventListener("beforeunload", (e: Event) => {
    if (info?.changed && !waived) e.preventDefault();
  });
  show();

  const update = (f: FrameState) => {
    const has = port.caps.sd && (f.powered ? !!f.sd : present); // off, the frame has no card to say: as it was
    if (has !== present) {
      present = has;
      element.hidden = !present;
      show();
    }
    const busy = !!f.sd?.busy;
    light.classList.toggle("on", busy);
    pillLight.classList.toggle("on", busy);
    if (info && f.sd && f.sd.changed !== info.changed) {
      info = { ...info, changed: f.sd.changed };
      say(info.changed ? "Written to: Save to keep it, as the page forgets it" : "");
      show();
    }
  };
  /** Once connected: whether the machine has the slot, asked now, as the page starts it off. */
  const connected = async () => {
    if (!port.caps.sd || present || !(await port.hasSd())) return;
    present = true;
    element.hidden = false;
    show();
  };
  /**
   * The page's card in the slot, if it's empty: `load` fetches it. A card that won't load leaves the slot empty and
   * says why (power-on is then the monitor, as with no card). `words` name it: the OO-1's demo card unless said.
   */
  const demo = async (load: () => Promise<Uint8Array>, words: { name: string; hint: string; failed: string } = { name: DEMO_NAME, hint: DEMO_HINT, failed: "The demo card didn't load" }) => {
    if (!port.caps.sd || info) return;
    try {
      const bytes = await load();
      if (info) return; // a card of the visitor's went in meanwhile
      info = await port.insertSd(bytes, words.name);
      demoIn = true;
      say(words.hint);
    } catch (err) {
      say(`${words.failed}: ${String(err instanceof Error ? err.message : err)}`);
    }
    show();
  };
  return {
    element,
    pill,
    update,
    connected,
    demo,
    loaded: () => !!info,
    /** The card's name while it has writes not saved, else null. */
    unsaved: () => (info?.changed ? info.name : null),
    /** The page is going with the user's say-so: leaving doesn't ask again. */
    waive: () => (waived = true),
  };
}
