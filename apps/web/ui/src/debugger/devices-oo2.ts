/**
 * The Devices tab on the OO-2 (docs/plans/oo2-web.md, W4): its cards' 4 KB I/O blocks at $F8n000, read in I/O space
 * with readMemory, which takes no bus cycle and changes nothing.
 *
 * - The video card (module 9, $F89000, ID $93) and the sound card (module A, $F8A000, ID $A3) speak the device
 *   protocol (oo-2's hw/design.md, "The device protocol"): each shows the protocol's header ($080-$0BF of its
 *   block): DP_MAGIC, the class, vendor and device, the firmware running and its slot, the card's memory, DP_STATUS
 *   and DP_ERROR, the interrupts, the open transfer and the rings' heads and tails. The video card's CTRL and SPLASH
 *   too, and its 8 MB of card memory (vram.ts, over the core's DpVideo memory); the sound card's firmware's objects
 *   when the port has them (readSound).
 * - The SD card (module 7, $F87000, ID $72), the USB card (module B, $F8B000) and the north bridge's clock, its
 *   timebase and its random source ($F8D000), in the OO-1's words (devices.ts).
 *
 * The rings' records (commands and events, decoded), the handles and the surfaces are deferred (the plan's
 * "Deferred"). A ring's tail (the command ring's) and head (the event ring's) have their high byte latched by the
 * CPU's read of the low one, so it shows as the CPU last read it.
 */

import type { MachinePort } from "../port/machine-port";
import { h } from "../ui/dom";
import { hex } from "./breakpoints";
import { clockStateRows, devRow, SOUND_V3, sdCardRows, tuneRuns, usbCardRows } from "./devices";
import { vramView } from "./vram";

/** The OO-2's I/O blocks, as I/O-space offsets ($F80000 up). */
export const OO2_VIDEO = 0x9000;
export const OO2_SOUND = 0xa000;
export const OO2_SD = 0x7000;
export const OO2_USB = 0xb000;
const VIDEO_ID = 0x93;
const SD_ID = 0x72;
/** The USB card's: $B2 (revision 2, the kit's) or a later revision of the same card. */
const isUsb = (id: number) => id >> 4 === 0xb && (id & 0x0f) >= 2;

const DP_CLASSES: Record<number, string> = { 1: "video", 2: "sound", 3: "network", 4: "math" };
const bits = (v: number, names: [number, string][]) => names.filter(([b]) => v & b).map(([, n]) => n).join(" · ") || "none";
const word = (r: Uint8Array, at: number) => r[at] | (r[at + 1] << 8);

/** DP_STATUS in words. */
export function dpStatusText(v: number): string {
  return bits(v, [[0x01, "READY"], [0x02, "EVT"], [0x04, "XFER"], [0x08, "DATA"], [0x10, "EVLOST"], [0x20, "CMDERR"], [0x40, "FWBUSY"], [0x80, "IRQ"]]);
}

/** DP_ISR's bits in words. */
export function dpIsrText(v: number): string {
  return bits(v, [[0x01, "EVT"], [0x02, "XDONE"], [0x04, "CMDROOM"], [0x08, "READY"], [0x10, "CMDERR"], [0x80, "OWN"]]);
}

/** Whether a block holds the device protocol's registers: "DP" at +$080. */
export function isDp(r: Uint8Array): boolean {
  return r[0x80] === 0x44 && r[0x81] === 0x50;
}

/** The protocol's header ($080-$0BF of a block's first $100 bytes) in words. */
export function dpHeaderRows(r: Uint8Array): HTMLElement[] {
  const cls = r[0x83];
  const slot = r[0x8e];
  const xleft = r[0xa8] | (r[0xa9] << 8) | (r[0xaa] << 16);
  const xdir = ["none", "to the card", "from the card"][r[0xa5]] ?? `$${hex(r[0xa5], 2)}`;
  return [
    ...devRow("Protocol", `"DP" version ${r[0x82]} · ${DP_CLASSES[cls] ?? `class ${cls}`} · vendor $${hex(word(r, 0x84), 4)} · device $${hex(word(r, 0x86), 4)} · hardware ${r[0x88]}`),
    ...devRow("Firmware", `${r[0x8a]}.${r[0x8b]} build ${word(r, 0x8c)} · slot ${slot & 1 ? "B" : "A"}${slot & 0x40 ? " · trial pending" : ""}${slot & 0x80 ? " · fell back" : ""}`),
    ...devRow("Memory", `${(word(r, 0x90) * 64) / 1024} MB · features ${Array.from(r.subarray(0x98, 0xa0), (b) => hex(b, 2)).join(" ")}`),
    ...devRow("DP_STATUS", `$${hex(r[0xa1], 2)}  ${dpStatusText(r[0xa1])}${r[0xa2] ? ` · DP_ERROR ${r[0xa2]}` : ""}`),
    ...devRow("IEN / ISR", `$${hex(r[0xa3], 2)} / $${hex(r[0xa4], 2)}  ${dpIsrText(r[0xa4])}`),
    ...devRow("Transfer", r[0xa1] & 0x04 ? `${xdir} · tag $${hex(r[0xa6], 2)} · ${xleft} bytes to go${r[0xa0] & 1 ? " · DRQ" : ""}` : "none"),
    ...devRow("Rings", `commands head $${hex(word(r, 0xb0), 3)} tail $${hex(word(r, 0xb2), 3)} · events head $${hex(word(r, 0xb4), 3)} tail $${hex(word(r, 0xb6), 3)}`),
  ];
}

export function oo2DevicesView(port: MachinePort) {
  const section = (testid: string) => ({ rows: h("dl", { class: "devs", "data-testid": testid }), status: h("em", {}, "") });
  const video = section("dev-video");
  const sound = section("dev-sound");
  const sd = section("dev-sd");
  const usb = section("dev-usb");
  const clock = section("dev-rtc");
  const vram = vramView(port);
  const vramBox = h(
    "div",
    { class: "sec", "data-testid": "dev-vram", hidden: true },
    h("h4", {}, "Card memory"),
    h("p", { class: "hint" }, "The video card's own 8 MB, as vram shows it at the terminal's debug> prompt: no bus cycles, the protocol untouched. ADDR [N] shows N bytes, ADDR = BYTE... writes them."),
    vram.element,
  );
  const element = h(
    "div",
    { class: "sec" },
    h("h4", {}, "Video card ", video.status),
    video.rows,
    h("p", { class: "hint" }, "Module 9 at $F89000: the device protocol. Its own registers at +$000, the protocol's at +$080, the command ring at +$400 and the event ring at +$800."),
    vramBox,
    h("h4", {}, "Sound card ", sound.status),
    sound.rows,
    h("p", { class: "hint" }, "Module A at $F8A000: the device protocol, the same blocks as the video card's."),
    h("h4", {}, "SD card ", sd.status),
    sd.rows,
    h("p", { class: "hint" }, "Module 7 at $F87000: an SD card behind an RP2350, sectors through DATA (or DATAW, a word at a time) by CPU or DMA."),
    h("h4", {}, "USB card ", usb.status),
    usb.rows,
    h("p", { class: "hint" }, "Module B at $F8B000: the keyboard, the mouse and four gamepads."),
    h("h4", {}, "Real-time clock ", clock.status),
    clock.rows,
    h("p", { class: "hint" }, "The north bridge's DS3231, its timebase and its random source, at $F8D000 (ID $D5): RTCCTL +$07, SEC-YEAR +$10-$16, RTCREG and RTCDATA +$17-$18, RNGST, RNGCNT and RNGDATA +$19-$1B, MSS +$1C-$1D, TBCTL and MS0-MS3 +$28-$2C."),
  );

  const none = (s: { rows: HTMLElement; status: HTMLElement }, what: string) => {
    s.status.textContent = "none";
    s.rows.replaceChildren(h("dd", {}, `No ${what} on this machine.`));
  };

  const refreshVideo = async () => {
    const r = await port.readMemory(OO2_VIDEO, 0x100, "io");
    vramBox.hidden = r[0x7f] !== VIDEO_ID;
    if (r[0x7f] !== VIDEO_ID || !isDp(r)) return none(video, "video card");
    video.status.textContent = `ID $${hex(r[0x7f], 2)} · the device protocol`;
    video.rows.replaceChildren(
      ...devRow("CTRL", `$${hex(r[0x00], 2)}  ${r[0x00] & 1 ? "display on" : "display off"}`),
      ...devRow("Splash", `$${hex(r[0x09], 2)}  ${r[0x09] & 1 ? "playing (the card's ROM covers the screen)" : "off"}`),
      ...dpHeaderRows(r),
    );
    await vram.refresh();
  };

  const refreshSound = async () => {
    const r = await port.readMemory(OO2_SOUND, 0x100, "io");
    if (r[0x7f] !== SOUND_V3 || !isDp(r)) return none(sound, "sound card");
    const d = (await port.readSound())?.device;
    sound.status.textContent = d && tuneRuns(d.tune) ? "tune playing" : `ID $${hex(r[0x7f], 2)} · the device protocol`;
    sound.rows.replaceChildren(
      ...dpHeaderRows(r),
      ...(d
        ? [
            ...devRow("Store", `${Math.round(d.storeFree / 1024)} of ${Math.round(d.store / 1024)} KB free · image ${d.image ? "B" : "A"}${d.boot ? " · boot sound" : ""}${d.beep ? " · beep" : ""}`),
            ...devRow("Voices", `SIDs ${d.voices.slice(0, 6)} · ES5503 ${d.voices.slice(6)}`),
          ]
        : []),
    );
  };

  const refreshSd = async () => {
    const r = await port.readMemory(OO2_SD, 0x80, "io");
    if (r[0x7f] !== SD_ID) return none(sd, "SD card slot");
    const st = r[0x01];
    sd.status.textContent = st & 0x20 ? (st & 0x80 ? "busy" : "card in") : "empty";
    sd.rows.replaceChildren(...sdCardRows(r, await port.readSdInfo()));
  };

  const refreshUsb = async () => {
    const u = await port.readMemory(OO2_USB, 0x80, "io");
    if (!isUsb(u[0x7f])) return none(usb, "USB card");
    usb.status.textContent = `ID $${hex(u[0x7f], 2)}`;
    const pads = [0, 1, 2, 3].map((n) => `$${hex(word(u, 0x40 + 2 * n), 4)}`).join(" ");
    usb.rows.replaceChildren(...usbCardRows(u), ...devRow("Pads", `${pads} · plugged in $${hex(u[0x48], 2)}`));
  };

  const refreshClock = async () => {
    const c = await port.readClock();
    if (!c) return none(clock, "real-time clock");
    clock.status.textContent = c.rtcctl & 0x04 ? "lost" : "running";
    clock.rows.replaceChildren(...clockStateRows(c));
  };

  const refresh = async () => {
    await refreshVideo();
    await refreshSound();
    await refreshSd();
    await refreshUsb();
    await refreshClock();
  };
  return { element, refresh };
}
