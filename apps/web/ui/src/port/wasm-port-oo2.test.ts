/**
 * WasmPort on the OO-2's real core (public-oo2/core, copied by `npm test`) under node, with the profile's widths:
 * the core and machine file it opens, 24-bit "cpu" reads, I/O at $F80000-$F8FFFF, A0-A23 on the lamps, and the
 * video card's CTRL and SPLASH from the core, not the OO-1's addresses.
 */
import { existsSync } from "node:fs";
import { fileURLToPath, pathToFileURL } from "node:url";
import { afterEach, beforeEach, describe, expect, test, vi } from "vitest";
import { PROFILES } from "../machine";
import { PAD, type FrameState } from "./machine-port";
import { WasmPort, type CoreModule, type Scheduler } from "./wasm-port";

describe("WasmPort on the OO-2's core", () => {
  // The port sets the machine's clock from this computer's as it runs: a set one here, the gate's test time.
  beforeEach(() => {
    vi.useFakeTimers({ toFake: ["Date"] });
    vi.setSystemTime(new Date(2026, 11, 4, 12, 0, 0));
  });
  afterEach(() => vi.useRealTimers());
  const core = fileURLToPath(new URL("../../public-oo2/core/oo2.mjs", import.meta.url));
  let t = 0;
  const clock: Scheduler = { now: () => t, request: () => 1, cancel: () => {} };

  test("it opens the OO-2's machine; cpu reads are 24 bits, I/O is $F80000-$F8FFFF, the lamps A0-A23, Display follows its card", async () => {
    // No core is a failure, not a skip.
    expect(existsSync(core), `${core}: run npm test (copies it; needs tools/web_build.sh)`).toBe(true);
    const load = async () => ((await import(pathToFileURL(core).href)) as { default: () => Promise<CoreModule> }).default();
    const p = PROFILES.oo2;
    const port = new WasmPort({ load, scheduler: clock, core: p.core, machine: p.machineFile, cpuBits: p.cpuBits, ioSize: p.ioSize, caps: { cartridge: false, disk: false } });
    const opened = await port.connect();
    try {
      expect(opened.machine).toBe("/machines/oo-2.machine");
      expect(Math.round(opened.hz / 1e4)).toBe(1023); // 10.23 MHz
      expect(opened.speeds).toEqual([1_020_484, "native", "max"]); // no speeds line: the default (the owner, 2026-12-07)
      expect(port.caps.cartridge || port.caps.disk).toBe(false);
      expect(port.caps.joysticks).toBe(true); // the OO-2 has the ports
      // The cards' IDs at $F8907F (video, $93) and $F8A07F (sound, $A3): I/O past $FFF.
      expect(Array.from(await port.readMemory(0x907f, 1, "io"))).toEqual([0x93]);
      expect(Array.from(await port.readMemory(0xa07f, 1, "io"))).toEqual([0xa3]);
      // Run a while: the splash shows (SPLASH by the core, not the OO-1's $C489), the lamps carry A20-A23.
      port.setLights(true);
      let splash = false;
      let top = 0;
      const widths = new Set<number>();
      port.onFrame((f) => {
        splash ||= !!f.videoCard && (f.videoCard.splash & 1) === 1;
        if (f.lights) {
          widths.add(f.lights.addr.length);
          top = Math.max(top, f.lights.addr[23]);
        }
      });
      // Frames until the splash has shown and the ROM runs in bank $FF (A20-A23 lit); 400 is a limit, not a wait.
      for (let i = 0; i < 400 && !(splash && top > 0); ++i) {
        t += 50; // 50 ms a frame: the port runs that much of the machine's time
        port.frame();
      }
      expect(splash).toBe(true);
      // The ROM's bank, as the CPU reads it: a 16-bit mask would read bank 0's RAM instead (the boot shadow over
      // bank 0 is gone once the ROM runs from bank $FF).
      const rom = Array.from(await port.readMemory(0xff0000, 4, "cpu"));
      expect(rom).not.toEqual(Array.from(await port.readMemory(0x000000, 4, "cpu")));
      expect([...widths]).toEqual([24]);
      expect(top).toBeGreaterThan(0); // the ROM runs in bank $FF
    } finally {
      port.close();
    }
  }, 60_000);

  test("the USB mouse is the OO-2's card's, at $F8B000: absolute mode and its limits read there, not at the OO-1's $C590", async () => {
    expect(existsSync(core), `${core}: run npm test (copies it; needs tools/web_build.sh)`).toBe(true);
    const load = async () => ((await import(pathToFileURL(core).href)) as { default: () => Promise<CoreModule> }).default();
    const p = PROFILES.oo2;
    t = 0;
    const port = new WasmPort({ load, scheduler: clock, core: p.core, machine: p.machineFile, cpuBits: p.cpuBits, ioSize: p.ioSize, usbIo: p.usbIo, caps: { cartridge: false, disk: false } });
    await port.connect();
    let out = "";
    port.onFrame((f) => (out += String.fromCharCode(...f.serialOut)));
    const until = (want: string, frames = 400) => {
      for (let i = 0; i < frames && !out.includes(want); ++i) {
        t += 50;
        port.frame();
      }
      return out.includes(want);
    };
    const line = (s: string) => port.sendSerial(new TextEncoder().encode(`${s}\r`)); // the monitor on COM1
    try {
      expect(until("? for its commands\r\n*"), out).toBe(true); // the monitor, no card
      expect(port.mouseAbsolute()).toBe(false);
      // MCTRL (+$10) absolute, and MAXX (+$17-$18) 1599: a point on the 640-wide picture is scaled to it.
      line("F8B017: 3F 06");
      line("F8B010: 1");
      expect(until("F8B010: 1")).toBe(true);
      for (let i = 0; i < 100 && !port.mouseAbsolute(); ++i) (t += 50), port.frame(); // until the card takes MCTRL; a limit
      expect(port.mouseAbsolute()).toBe(true);
      port.sendMouse({ x: 320, y: 240, buttons: 1 });
      out = "";
      line("F8B012.F8B015"); // MX, MY: 800 (320 of 640 on 0-1599), 240
      expect(until("F8B012: 20 03 F0 00"), out).toBe(true);
    } finally {
      port.close();
    }
  }, 60_000);
  test("the USB card's gamepads: PAD0-PAD3 at $F8B040 and PADS at $F8B048 read what the port is given", async () => {
    expect(existsSync(core), `${core}: run npm test (copies it; needs tools/web_build.sh)`).toBe(true);
    const load = async () => ((await import(pathToFileURL(core).href)) as { default: () => Promise<CoreModule> }).default();
    const p = PROFILES.oo2;
    const port = new WasmPort({ load, scheduler: clock, core: p.core, machine: p.machineFile, cpuBits: p.cpuBits, ioSize: p.ioSize, caps: { cartridge: false, disk: false } });
    expect(port.caps.pads).toBe(false); // not open: nothing to say yet
    await port.connect();
    const card = async () => Array.from(await port.readMemory(0xb040, 9, "io"));
    try {
      expect(port.caps.pads).toBe(true);
      expect(await card()).toEqual([0, 0, 0, 0, 0, 0, 0, 0, 0]);
      port.setPad(0, PAD.LEFT | PAD.A); // the low bytes: a high one is latched by a program's read, which this isn't
      port.setPad(3, PAD.B);
      expect(await card()).toEqual([0x14, 0, 0, 0, 0, 0, 0x20, 0, 0x09]);
      port.unplugPad(0);
      expect(await card()).toEqual([0, 0, 0, 0, 0, 0, 0x20, 0, 0x08]);
    } finally {
      port.close();
    }
  }, 60_000);

  test("the debugger's (W4): PBR:PC in regs816, the trace's bank, 24-bit physical() and resolve(), the TOPRAM lamp", async () => {
    expect(existsSync(core), `${core}: run npm test (copies it; needs tools/web_build.sh)`).toBe(true);
    const load = async () => ((await import(pathToFileURL(core).href)) as { default: () => Promise<CoreModule> }).default();
    const p = PROFILES.oo2;
    t = 0;
    const port = new WasmPort({ load, scheduler: clock, core: p.core, machine: p.machineFile, cpuBits: p.cpuBits, ioSize: p.ioSize, usbIo: p.usbIo, caps: { cartridge: false, disk: false } });
    await port.connect();
    let last: FrameState | null = null;
    port.onFrame((f) => (last = f));
    try {
      port.watchRegisters(true);
      port.setLights(true);
      port.setTrace(true, 256);
      // Frames until the ROM runs in bank $FF and the trace holds 64 rows; 400 is a limit, not a wait.
      const pbr = () => (last as FrameState | null)?.regs816?.pbr;
      for (let i = 0; i < 400 && !(pbr() === 0xff && (await port.readTrace(64)).length === 64); ++i) {
        t += 50;
        port.frame();
      }
      const f = last as FrameState | null;
      expect(f?.regs816?.pbr).toBe(0xff); // the ROM runs in bank $FF
      expect(f?.regs816?.e).toBe(false); // in native mode
      expect(f?.lights?.topram).toBe(0); // nothing reaches the RAM under the top megabyte
      const rows = await port.readTrace(64);
      expect(rows.length).toBe(64);
      expect(rows.some((r) => r.sync && r.bank === 0xff)).toBe(true);
      expect(await port.resolve("monitor_entry")).toBe(0xff04b8); // kit oo2/0.14's label (as 0.11's)
      expect(await port.resolve("FF:4B5")).toBe(0xff04b5);
      expect(await port.resolve("NO_SUCH_LABEL")).toBeNull();
      expect(await port.physical(0xf8b07f)).toBe(0xf8b07f);
    } finally {
      port.close();
    }
  }, 60_000);
});
