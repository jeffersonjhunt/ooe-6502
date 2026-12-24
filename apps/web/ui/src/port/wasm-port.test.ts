/**
 * WasmPort against the real WebAssembly module (public/core, copied by
 * `npm run core`) under node, with the clock stepped by hand.
 */
import { existsSync } from "node:fs";
import { fileURLToPath, pathToFileURL } from "node:url";
import { afterEach, beforeAll, beforeEach, describe, expect, test, vi } from "vitest";
import { STICK, type FrameState } from "./machine-port";
import { typeText, usageFor } from "../crt/usb-keyboard";
import { startApple, typeReset } from "../ui/apple-bar";
import { fakeIIeRom } from "./fake-iie";
import { fakeSid } from "./fake-sid";
import { biosVersion, coreUrl, MAX_BIOS, MAX_FRAME_BUDGET_MS, MAX_SLICE, WasmPort, wallClock, type CoreMachine, type CoreModule, type Scheduler } from "./wasm-port";

const core = fileURLToPath(new URL("../../public/core/oo1.mjs", import.meta.url));
const GREETING = "\rBACKPLANE BIOS 0.26\r\\\r";
const FRAME_MS = 1000 / 60;
/** A limit, not a wait: the boot splash runs 5 s (300 frames) and its tune with it; twice that and it is stuck. */
const SPLASH_FRAMES = 600;
/** A limit, not a wait: frames for a condition the machine reaches in a few (a key taken, a program started). */
const LIMIT_FRAMES = 120;

class ManualClock implements Scheduler {
  t = 0;
  requests = 0;
  /** How far now() moves each time it is read (for the Max loop). */
  tick = 0;
  now(): number {
    const t = this.t;
    this.t += this.tick;
    return t;
  }
  request(): number {
    ++this.requests;
    return 1;
  }
  cancel(): void {}
}

// The port sets the DS3231 from this computer's clock as it runs (syncRtc each frame): every test here runs on a set
// one, the gate's test time, so no real date reaches the machine. A test of the clock sets its own.
beforeEach(() => {
  vi.useFakeTimers({ toFake: ["Date"] });
  vi.setSystemTime(new Date(2026, 11, 4, 12, 0, 0));
});
afterEach(() => vi.useRealTimers());

let load: () => Promise<CoreModule>;
beforeAll(() => {
  // No core is a failure, not a skip: the UI is nothing without it.
  expect(existsSync(core), `${core}: run npm run core (needs tools/web_build.sh)`).toBe(true);
  load = async () => ((await import(pathToFileURL(core).href)) as { default: () => Promise<CoreModule> }).default();
});

/** Where "0.26" is in "BACKPLANE BIOS 0.26" in a ROM. */
function biosVersionAt(rom: Uint8Array): number {
  const text = Array.from(rom, (b) => String.fromCharCode(b)).join("");
  const at = text.indexOf("BACKPLANE BIOS 0.26");
  expect(at).toBeGreaterThanOrEqual(0);
  return at + "BACKPLANE BIOS ".length;
}

const ascii = (s: string) => Uint8Array.from(s, (c) => c.charCodeAt(0));
const hex2 = (n: number) => n.toString(16).toUpperCase().padStart(2, "0");

/** A BIOS label's address, from the bios.rom.lbl embedded in the core (ld65's "al 00C9BA .ECHO"). */
async function biosLabel(name: string): Promise<number> {
  const core = (await load()) as unknown as { FS: { readFile(path: string, options: { encoding: "utf8" }): string } };
  const line = core.FS.readFile("/roms/bios.rom.lbl", { encoding: "utf8" })
    .split("\n")
    .map((l) => /^al ([0-9A-F]+) \.(\w+)$/i.exec(l.trim()))
    .find((r) => r?.[2] === name);
  expect(line, `no BIOS label ${name}`).toBeTruthy();
  return parseInt(line![1], 16);
}

async function open(bios?: Uint8Array) {
  const clock = new ManualClock();
  const port = new WasmPort({ load, scheduler: clock, bios });
  const frames: FrameState[] = [];
  port.onFrame((f) => frames.push(f));
  const connected = await port.connect();
  let out = "";
  const step = (ms = FRAME_MS) => {
    clock.t += ms;
    port.frame();
    const f = frames[frames.length - 1];
    out += String.fromCharCode(...f.serialOut);
    return f;
  };
  const until = (want: string, max = 60) => {
    for (let i = 0; i < max && !out.includes(want); ++i) step();
    return out.includes(want);
  };
  /** Frames until `done` holds of one: that frame. Not reached within `max` frames is a failure naming `what`. */
  const stepUntil = (done: (f: FrameState) => boolean, what: string, max = LIMIT_FRAMES) => {
    let f = step();
    for (let i = 1; i < max && !done(f); ++i) f = step();
    expect(done(f), `${what}, within ${max} frames`).toBe(true);
    return f;
  };
  /** The same, for what is read from the machine after each frame (its memory, the sound card's state). */
  const stepUntilRead = async (done: () => Promise<boolean>, what: string, max = LIMIT_FRAMES) => {
    let ok = false;
    for (let i = 0; i < max && !ok; ++i) {
      step();
      ok = await done();
    }
    expect(ok, `${what}, within ${max} frames`).toBe(true);
  };
  /** The BIOS starts the video card's splash and the sound card's boot sound (splash.s: BOOTSOUND, which the card's
   * firmware plays): wait both out, as test_bios does. */
  const splash = async () => (await port.readMemory(0x489, 1, "io"))[0]; // the video card's SPLASH ($C489)
  const bootSound = async () => (await port.readSound())?.device?.boot;
  const pastSplash = async () => {
    expect(await splash(), "the splash is on").toBe(1);
    expect(await bootSound(), "the boot sound is playing").toBe(true);
    await stepUntilRead(async () => (await splash()) === 0 && (await bootSound()) === false, "the splash and the boot sound over", SPLASH_FRAMES);
  };
  return { port, clock, step, until, stepUntil, stepUntilRead, pastSplash, connected, output: () => out, clear: () => (out = "") };
}

describe("the real-time clock", () => {
  afterEach(() => vi.useRealTimers());

  test("wallClock is the local time as milliseconds since 1970", () => {
    const d = new Date(2026, 9, 26, 13, 45, 7, 250); // local
    expect(wallClock(d)).toBe(Date.UTC(2026, 9, 26, 13, 45, 7, 250));
  });

  test("connect sets the DS3231 from this computer's clock (a fixed one, 2026-12-04 12:00:00), and it counts in the CPU's time", async () => {
    vi.useFakeTimers({ toFake: ["Date"] });
    const before = new Date(2026, 11, 4, 12, 0, 0); // local: the gate's test time, a Friday
    vi.setSystemTime(before);
    const { port, step } = await open();
    const c = (await port.readClock())!;
    const bcd = (v: number) => (v >> 4) * 10 + (v & 15);
    // The wall clock as epoch milliseconds, not a local Date: no DST hour to land in twice
    const at = Date.UTC(2000 + bcd(c.time[6]), bcd(c.time[5] & 0x1f) - 1, bcd(c.time[4]), bcd(c.time[2]), bcd(c.time[1]), bcd(c.time[0]));
    expect(at).toBe(wallClock(before)); // set from it, to the second
    expect(c.time[3]).toBe(new Date(at).getUTCDay() + 1); // 1 = Sunday
    expect(c.chip[0x11]).toBe(25);
    expect(c.rtcctl & 0x04).toBe(0); // not LOST
    expect(c.setPending).toBe(false); // the clock was set from outside, not by SET
    for (let i = 0; i < 61; ++i) step(); // a second of emulated time
    const later = (await port.readClock())!;
    expect(later.rtcctl & 0x80).toBe(0x80); // TICK
    expect(later.time.join()).not.toBe(c.time.join());
    port.close();
  });

  test("the DS3231 starts as far into its second as this computer's clock is", async () => {
    vi.useFakeTimers({ toFake: ["Date"] });
    vi.setSystemTime(new Date(2026, 9, 26, 13, 45, 7, 950)); // 50 ms to the next second
    const { port, step } = await open();
    expect((await port.readClock())!.time[0]).toBe(0x07);
    for (let i = 0; i < 6; ++i) step(); // 100 ms
    expect((await port.readClock())!.time[0]).toBe(0x08);
    port.close();
  });

  test("the DS3231 catches up with this computer's clock as the machine runs, but not at Max or while off", async () => {
    vi.useFakeTimers({ toFake: ["Date"] });
    const at = (s: number) => vi.setSystemTime(new Date(2026, 9, 26, 13, 45, s, 500));
    at(7);
    const { port, clock, step } = await open();
    const sec = async () => (await port.readClock())!.chip[0]; // the chip's own register, not the bridge's copy
    step();
    expect(await sec()).toBe(0x07);
    at(17); // ten seconds this frame: a slow page, or a background tab
    step();
    expect(await sec()).toBe(0x17);
    step();
    expect(await sec()).toBe(0x17); // within the second it was: no more

    clock.tick = 1; // Max runs until now() moves on
    port.setClock("max");
    at(27);
    step();
    clock.tick = 0;
    expect(await sec()).toBe(0x17); // Max isn't kept to this computer's clock
    port.setClock("native");
    step();
    expect(await sec()).toBe(0x27);

    port.setPower(false);
    at(37);
    step();
    expect(await sec()).toBe(0x27); // off, nothing runs: the next run catches up
    port.setPower(true);
    step();
    expect(await sec()).toBe(0x37);
    port.close();
  });
});

describe("the native clock", () => {
  // The page keeps no copy of the clock: connect() reports the machine's own, the core's nativeHz(), which is its
  // file's `clock cpu` line in the master tick. The speed menu, the status strip and these tests' budgets follow it.
  test("the page shows the core's rate, the machine file's clock cpu line", async () => {
    const m = await open();
    const core = (await load()) as unknown as CoreModule & {
      FS: { readFile(path: string, options: { encoding: "utf8" }): string };
    };
    const machine = new core.Machine();
    expect(machine.open("/machines/backplane.machine", "/roms/bios.rom", "/roms/bios.rom.lbl")).toBe(true);
    expect(m.connected.hz).toBe(machine.nativeHz());
    // The file's own figures: the master's rate, and the CPU's cycle in its ticks.
    const text = core.FS.readFile("/machines/backplane.machine", { encoding: "utf8" });
    const master = /^clock\s+master\s+hz=(\d+)\/(\d+)/m.exec(text);
    const cpu = /^clock\s+cpu\s+ticks=(\d+)/m.exec(text);
    expect(master && cpu, "the machine file's clock master and clock cpu lines").toBeTruthy();
    expect(m.connected.hz).toBe(Math.floor(Number(master![1]) / (Number(master![2]) * Number(cpu![1]))));
    m.port.close();
  });

  test("the toolbar's speeds are the machine's: the OO-1 kit has no speeds line, so 1.02 MHz, Native and Max", async () => {
    const m = await open();
    expect(m.connected.speeds).toEqual([1_020_484, "native", "max"]);
    m.port.close();
  });
});

describe("coreUrl", () => {
  test("next to the page, with the build's version", () => {
    expect(coreUrl("oo1.wasm", "https://x.test/projects/oo-1/emulator/", "abc123")).toBe(
      "https://x.test/projects/oo-1/emulator/core/oo1.wasm?v=abc123",
    );
  });
  test("no version: no query", () => {
    expect(coreUrl("oo1.mjs", "http://127.0.0.1:8000/index.html", undefined)).toBe("http://127.0.0.1:8000/core/oo1.mjs");
  });
});

describe("WasmPort", () => {
  test("boots in frame budgets: clock x frame time", async () => {
    const m = await open();
    const before = m.step().cycles;
    const after = m.step().cycles;
    const budget = Math.round((m.connected.hz * FRAME_MS) / 1000);
    expect(after - before).toBeGreaterThanOrEqual(budget);
    expect(after - before).toBeLessThan(budget + 16);
    expect(m.until(GREETING)).toBe(true);
    expect(m.output()).toBe(GREETING);
  });

  test("a long gap runs at most 100 ms", async () => {
    const m = await open();
    const before = m.step().cycles;
    const after = m.step(60_000).cycles; // a minute in a background tab
    expect(after - before).toBeGreaterThanOrEqual(Math.floor(m.connected.hz / 10)); // 100 ms
    expect(after - before).toBeLessThan(Math.floor(m.connected.hz / 10) + 16);
  });

  test("the clock setting scales the budget", async () => {
    const m = await open();
    m.port.setClock(1_020_484);
    const before = m.step().cycles;
    const after = m.step(100).cycles;
    expect(Math.abs(after - before - 102_048)).toBeLessThan(16);
  });

  test("Max runs slices until 10 ms of the frame are used", async () => {
    const m = await open();
    m.port.setClock("max");
    m.clock.tick = 1; // each read of the clock "takes" 1 ms
    const before = m.step().cycles;
    const after = m.step().cycles;
    const slices = Math.round((after - before) / MAX_SLICE);
    expect(slices).toBeGreaterThanOrEqual(MAX_FRAME_BUDGET_MS - 2);
    expect(slices).toBeLessThanOrEqual(MAX_FRAME_BUDGET_MS + 2);
  });

  test("a set clock the host can't keep up with gets 4/5 of the time, not the whole frame, and the status says how fast it really ran", async () => {
    const m = await open();
    const native = m.connected.hz; // the machine's own clock
    let f = m.step(100);
    for (let i = 0; i < 12; ++i) f = m.step(100); // over a second at full speed: the measured clock is the set one
    expect(Math.abs(f.hz - native) / native).toBeLessThan(0.01);
    // Each read of the clock "takes" 10 ms, so a 50,000-cycle slice runs at 5 MHz: too slow for 7.16.
    m.clock.tick = 10;
    // The page quick between frames: the machine stops at its share, behind the clock, rather than run the whole of each frame's time.
    for (let i = 0; i < 80; ++i) f = m.step(1); // long enough for the average page time to come down
    expect(f.hz).toBeGreaterThan(0);
    expect(f.hz).toBeLessThan(native * 0.6);
    // The page slow between frames (200 ms of drawing): 4/5 of the time is more than the machine needs,
    // once the average has caught up with it.
    for (let i = 0; i < 20; ++i) m.step(200);
    const before = m.step(200).cycles;
    const after = m.step(200).cycles;
    expect(after - before).toBeGreaterThanOrEqual(Math.floor(native / 10)); // 100 ms
    expect(after - before).toBeLessThan(Math.floor(native / 10) + 16);
  }, 20_000);

  test("a slow host behind vsync settles at one frame rate, not swinging between two", async () => {
    // Time moves only by the machine's work (a 6 MHz host: too slow for 7.16 MHz) and the page's (3 ms);
    // frames come on 60 Hz boundaries, as a browser's do. Each frame's own gap as the page's time, it went 3 4 3 4.
    const clock = new ManualClock();
    const VSYNC = 1000 / 60;
    const timed = async (): Promise<CoreModule> => {
      const core = await load();
      return {
        Machine: function () {
          const m = new core.Machine();
          return new Proxy(m, {
            get(target, key) {
              const v = Reflect.get(target, key) as unknown;
              if (key === "run")
                return (n: number) => {
                  const why = target.run(n);
                  clock.t += target.lastCycles() / 6_000; // 6,000 cycles a ms
                  return why;
                };
              return typeof v === "function" ? v.bind(target) : v;
            },
          });
        } as unknown as CoreModule["Machine"],
      };
    };
    const port = new WasmPort({ load: timed, scheduler: clock });
    port.onFrame(() => void (clock.t += 3)); // drawing
    await port.connect();
    const starts: number[] = [];
    for (let i = 0; i < 120; ++i) {
      clock.t = (Math.floor(clock.t / VSYNC) + 1) * VSYNC; // the next vsync
      starts.push(clock.t);
      port.frame();
    }
    const gaps = starts.slice(60).map((t, i) => Math.round((t - starts[59 + i]) / VSYNC));
    expect(new Set(gaps).size, `frames ${gaps.join(" ")} vsyncs apart`).toBe(1);
    port.close();
  }, 20_000); // its 120 frames of real emulation passed vitest's 5 s once under host load: the host's, not the port's speed

  test("the real speed leaves out a background tab's gap and time halted", async () => {
    const m = await open();
    const native = m.connected.hz; // the machine's own clock
    let f = m.step();
    for (let i = 0; i < 70; ++i) f = m.step(); // over a second
    expect(Math.abs(f.hz - native) / native).toBeLessThan(0.01);
    m.step(60_000); // a minute in the background: 100 ms run
    for (let i = 0; i < 70; ++i) f = m.step();
    expect(Math.abs(f.hz - native) / native).toBeLessThan(0.01);
    m.port.setPanel({ halt: true, busCycle: false });
    for (let i = 0; i < 120; ++i) f = m.step(); // two seconds halted
    m.port.setPanel({ halt: false, busCycle: false });
    m.port.press("cont");
    for (let i = 0; i < 70; ++i) f = m.step();
    expect(Math.abs(f.hz - native) / native).toBeLessThan(0.01);
  });

  test("a host under 10 fps still measures its speed: a long frame is not a background tab", async () => {
    const m = await open();
    const native = m.connected.hz; // the machine's own clock
    let f = m.step(250);
    for (let i = 0; i < 8; ++i) f = m.step(250); // 4 fps: each frame runs its 100 ms cap in 250 ms
    expect(Math.abs(f.hz - native * 0.4) / native).toBeLessThan(0.01);
  });

  test("a listener that throws is reported and the others still hear; the loop goes on", async () => {
    const m = await open();
    const heard: number[] = [];
    const errors: unknown[] = [];
    const error = console.error;
    console.error = (...args: unknown[]) => void errors.push(args);
    try {
      m.port.onFrame(() => {
        throw new Error("a bug in the page");
      });
      m.port.onFrame((f) => void heard.push(f.cycles));
      const asked = m.clock.requests;
      m.step();
      m.step();
      expect(heard.length).toBe(2);
      expect(m.clock.requests).toBe(asked + 2);
      expect(errors.length).toBe(1); // once, not once a frame
    } finally {
      console.error = error;
    }
  });

  test("a core that throws (a wasm abort) stops the loop and says why, once", async () => {
    const m = await open();
    m.until(GREETING);
    const failures: string[] = [];
    m.port.onFail((why) => failures.push(why));
    (m.port as unknown as { m: { run: () => number } }).m.run = () => {
      throw new Error("RuntimeError: unreachable");
    };
    const asked = m.clock.requests;
    m.step();
    m.step();
    expect(m.clock.requests).toBe(asked); // not rescheduled
    expect(failures).toEqual(["RuntimeError: unreachable"]);
    m.port.sendSerial(ascii("C680\r")); // sends are dropped, as before connect()
    await expect(m.port.readMemory(0xc680, 1, "cpu")).rejects.toThrow();
  });

  test("serial both ways: a monitor command", async () => {
    const m = await open();
    expect(m.until(GREETING)).toBe(true);
    m.port.sendSerial(ascii("C680.C684\r"));
    expect(m.until("C680: 00 01 02 7F 7F")).toBe(true);
  });

  test("halt through the panel, then CONT steps one instruction", async () => {
    const m = await open();
    m.until(GREETING);
    m.port.setPanel({ halt: true, busCycle: false });
    const a = m.stepUntil((f) => f.halted, "the panel's halt taken");
    const b = m.step(); // a frame halted: no cycles
    expect(b.halted).toBe(true);
    expect(b.cycles).toBe(a.cycles);
    m.port.press("cont");
    const c = m.step();
    expect(c.cycles - b.cycles).toBeGreaterThanOrEqual(2);
    expect(c.cycles - b.cycles).toBeLessThanOrEqual(7);
    expect(c.halted).toBe(true);
  });

  test("lights, registers and the trace, only when asked", async () => {
    const m = await open();
    m.until(GREETING);
    let f = m.step();
    expect(f.lights).toBeNull();
    expect(f.regs).toBeNull();
    m.port.setLights(true);
    m.port.watchRegisters(true);
    m.port.setTrace(true, 64);
    f = m.step();
    expect(f.lights!.addr.length).toBe(20);
    expect(f.lights!.data.length).toBe(8);
    // The monitor's loop: code at $FCBxx, COM1's LSR at $0C305 and the USB card at $0C5xx, all reads.
    expect(f.lights!.addr[19]).toBeGreaterThan(0.5);
    expect(f.lights!.addr[14]).toBe(1); // high in all three
    expect(f.lights!.addr[13]).toBe(0); // low in all three
    expect(f.lights!.rwb).toBe(1);
    expect(f.lights!.vpb).toBe(0);
    expect(f.regs!.pc).toBeGreaterThanOrEqual(0xc800);
    const rows = await m.port.readTrace(64);
    expect(rows.length).toBe(64);
    // A cycle a row, but for the serial card's (module 6: its /WAIT holds each access a cycle more, OODOS 0.23's card)
    for (let i = 1; i < rows.length; ++i) expect(rows[i].cycle).toBe(rows[i - 1].cycle + (rows[i].module === 6 ? 2 : 1));
    const fetch = rows.find((r) => r.sync)!;
    expect(fetch.physical).toBe(0xf0000 | fetch.cpu);
    expect(fetch.module).toBe(0xd); // memory by address: the north bridge's ID on PS0-PS3
    expect(rows[rows.length - 1].cycle).toBeLessThanOrEqual(f.cycles);
  });

  test("the video card's frames: only when watched, only when new, at 60 a second", async () => {
    const m = await open();
    m.until(GREETING);
    await m.pastSplash();
    expect(m.step().video).toBeNull();          // not watched
    m.port.watchVideo(true);
    let f = m.step();
    const v = f.video!;
    expect(v.width * v.height * 4).toBe(v.pixels.length);
    expect(v.frames).toBeGreaterThan(0);
    const at = (x: number, y: number) => Array.from(v.pixels.subarray((y * 640 + x) * 4, (y * 640 + x) * 4 + 4));
    expect(at(0, 18)).toEqual([170, 170, 170, 255]); // the B of BACKPLANE (row 1), in light grey
    expect(at(6, 18)).toEqual([0, 0, 0, 255]);
    expect(m.step(0).video).toBeNull();         // no time, no new frame
    f = m.step(2 * FRAME_MS);
    expect(f.video!.frames).toBeGreaterThan(v.frames);
    m.port.setClock(1_020_484);                 // slow CPU: still 60 frames a second
    const before = f.video!.frames;
    let last = before;
    for (let i = 0; i < 10; ++i) last = m.step(100).video?.frames ?? last;
    expect(last - before).toBeGreaterThanOrEqual(59);
    expect(last - before).toBeLessThanOrEqual(61);
    m.port.watchVideo(false);
    expect(m.step().video).toBeNull();
  });

  test("the USB keyboard and mouse: typed into the monitor, the mouse read back by it", async () => {
    const m = await open();
    m.until(GREETING);
    m.clear();
    const code = (ch: string) =>
      /[A-Z]/.test(ch) ? `Key${ch}` : /[0-9]/.test(ch) ? `Digit${ch}` : ({ ".": "Period", ":": "Semicolon", " ": "Space", "\r": "Enter" } as Record<string, string>)[ch];
    const type = (text: string) => {
      for (const ch of text) {
        const shift = ch === ":";
        if (shift) m.port.sendKey(0xe1, true);
        m.port.sendKey(usageFor(code(ch))!, true);
        m.stepUntil((f) => f.keysQueued === 0, `${JSON.stringify(ch)} down, taken`);
        m.port.sendKey(usageFor(code(ch))!, false);
        if (shift) m.port.sendKey(0xe1, false);
        m.stepUntil((f) => f.keysQueued === 0, `${JSON.stringify(ch)} up, taken`);
      }
    };
    type("C680.C684\r");
    expect(m.until("C680: 00 01 02 7F 7F")).toBe(true);
    type("C590: 1\r");                              // MCTRL: absolute
    m.port.sendMouse({ x: 320, y: 240, buttons: 1 });
    type("C592.C595\r");                            // the monitor reads MX: that latches
    expect(m.until("C592: 40 01 F0 00")).toBe(true);
    type("C591\r");
    expect(m.until("C591: 01")).toBe(true);         // the left button
  });

  test("a paste typed on the USB keyboard: how much is left, and stopped, what is left is dropped", async () => {
    const m = await open();
    m.until(GREETING);
    m.clear();
    typeText("C680\r".repeat(50), (usage, down) => m.port.sendKey(usage, down));
    let f = m.step();
    expect(f.keysQueued).toBeGreaterThan(400);
    expect(m.until("C680: 00", 120)).toBe(true);
    f = m.step();
    expect(f.keysQueued).toBeGreaterThan(0);
    m.port.stopTyping();
    expect(m.step().keysQueued).toBe(0);
    const typed = m.output().split("C680: 00").length;
    for (let i = 0; i < 60; ++i) m.step(); // a span, not a wait: a second of the machine's time in which nothing may come
    expect(m.output().split("C680: 00").length).toBe(typed); // nothing more comes
  });

  test("Apple II mode fixes the clock: the budget follows it, whatever setClock said", async () => {
    const m = await open();
    m.until(GREETING);
    expect(m.step().fixedHz).toBe(0);
    m.port.sendSerial(ascii("C685: 1\r"));        // MODE, from the monitor: no ROM needed for this
    let f = m.step();
    for (let i = 0; i < 60 && !f.fixedHz; ++i) f = m.step();
    expect(f.fixedHz).toBe(1_020_484);
    m.port.setClock("max");                       // ignored while the mode fixes it
    const before = m.step().cycles;
    const after = m.step(100).cycles;
    expect(Math.abs(after - before - 102_048)).toBeLessThan(16);
  });

  test("the IRQ line, for the panel's lamp", async () => {
    const m = await open();
    m.until(GREETING);
    expect(m.step().irq).toBe(false);
    m.port.cardWrite(0x18, 0x01); // IEN: interrupt on a panel key
    m.port.press("load");
    m.stepUntil((f) => f.irq, "the panel key's interrupt");
    m.port.cardWrite(0x19, 0x01); // ISR: write 1 to clear
    m.stepUntil((f) => !f.irq, "the interrupt cleared");
    m.port.setPower(false);
    expect(m.step().irq).toBe(false); // nothing is lit with the power off
  });

  test("labels, physical addresses and memory reads", async () => {
    const m = await open();
    m.until(GREETING);
    const echo = await m.port.resolve("ECHO");
    expect(echo).not.toBeNull();
    expect(await m.port.resolve("NOWHERE")).toBeNull();
    expect(await m.port.physical(echo!)).toBe(0xf0000 | echo!);
    expect(Array.from(await m.port.readMemory(0xc680, 5, "cpu"))).toEqual([0x00, 0x01, 0x02, 0x7f, 0x7f]);
    expect(Array.from(await m.port.readMemory(0xf0000 | echo!, 4, "physical"))).toEqual(
      Array.from(await m.port.readMemory(echo!, 4, "cpu")),
    );
  });

  test("the joysticks: the monitor reads them at $C341 and $C340, and they stay held through a power cycle", async () => {
    const m = await open();
    m.until(GREETING);
    m.clear();
    m.port.sendSerial(ascii("C340.C341\r"));
    expect(m.until("C340: FF FF")).toBe(true); // nothing pressed: pulled up
    m.port.setJoystick(0, STICK.UP | STICK.FIRE);
    m.port.setJoystick(1, STICK.LEFT);
    m.clear();
    m.port.sendSerial(ascii("C340.C341\r"));
    expect(m.until("C340: FB EE")).toBe(true); // 0 while pressed
    m.port.setPower(false);
    m.step();
    m.port.setPower(true);
    expect(Array.from(await m.port.readMemory(0xc340, 2, "io"))).toEqual([0xfb, 0xee]);
    m.port.setJoystick(0, 0);
    expect(Array.from(await m.port.readMemory(0xc341, 1, "io"))).toEqual([0xff]);
  });

  test("caps.joysticks: known once open, from the machine file", async () => {
    const port = new WasmPort({ load, scheduler: new ManualClock() });
    expect(port.caps.joysticks).toBe(false); // not open: nothing to say yet
    await port.connect();
    expect(port.caps.joysticks).toBe(true); // backplane.machine has the ports
    port.close();
    // The same machine without its joyports line: no ports.
    const without = async () => {
      const c = await load();
      const text = new TextDecoder().decode(c.FS!.readFile("/machines/backplane.machine"));
      c.FS!.writeFile("/machines/no-joy.machine", new TextEncoder().encode(text.replace(/^joyports .*$/m, "")));
      return c;
    };
    const plain = new WasmPort({ load: without, scheduler: new ManualClock(), machine: "/machines/no-joy.machine" });
    await plain.connect();
    expect(plain.caps.joysticks).toBe(false);
    plain.setJoystick(0, STICK.UP); // nothing there to take it: no harm
    plain.close();
  });

  test("power off stops the clock; power on is a cold start", async () => {
    const m = await open();
    m.until(GREETING);
    m.port.sendSerial(ascii("300: 42\r"));
    m.until("0300: 00");
    expect(Array.from(await m.port.readMemory(0x300, 1, "cpu"))).toEqual([0x42]);
    m.port.setPower(false);
    const off = m.step();
    expect(off.powered).toBe(false);
    expect(m.step().cycles).toBe(off.cycles);
    m.port.setPower(true);
    expect(Array.from(await m.port.readMemory(0x300, 1, "cpu"))).toEqual([0]);
    m.clear();
    expect(m.until(GREETING)).toBe(true);
  });

  test("the sound card's sound: only when listening, a frame's worth a frame, kept through a power cycle", async () => {
    const m = await open();
    m.until(GREETING);
    await m.pastSplash();
    expect(m.step().audio).toBeNull(); // not listening: none made
    m.port.listen(48_000);
    // The card's tone generator from the monitor: a BEEP record (1,000 Hz for 10 s, the default volume) typed into
    // CMD a byte a line, as a bare-metal program writes it.
    for (const b of ["60", "05", "01", "E8", "03", "10", "27", "00"]) {
      m.port.sendSerial(ascii(`C503: ${b}\r`));
      expect(m.until(`C503: ${b}`)).toBe(true);
    }
    let frames = 0;
    let sq = 0;
    for (let i = 0; i < 30; ++i) {
      const a = m.step().audio!;
      expect(a).toBeInstanceOf(Float32Array);
      frames += a.length / 2;
      for (let k = 0; k < a.length; k += 2) sq += a[k] * a[k];
      if (i === 0) expect(a.length).toBeGreaterThan(0);
    }
    expect(Math.abs(frames - 30 * 800)).toBeLessThan(800); // 48 kHz x 30 frames of 1/60 s
    const rms = Math.sqrt(sq / frames);
    expect(rms).toBeGreaterThan(0.1); // the beep's square at its default volume: 128/255 of 0.25, about 0.12 RMS
    expect(rms).toBeLessThan(0.14);
    m.port.setPower(false);
    expect(m.step().audio).toBeNull();
    m.port.setPower(true); // a new machine: still listening, and silent
    const after = m.step().audio!;
    expect(after.length).toBeGreaterThan(0);
    expect(Math.max(...after.map(Math.abs))).toBeLessThan(0.01);
    m.port.listen(0);
    expect(m.step().audio).toBeNull();
  });

  test("the speaker ($C030 in Apple II mode, $C5A6 here) is in the sound too, on both sides", async () => {
    const m = await open();
    m.until(GREETING);
    await m.pastSplash();
    m.port.listen(48_000);
    // LDA $C5A6, then three rounds of 256 DEXes, JMP $0300: a 926 Hz square.
    m.port.sendSerial(ascii("300: AD A6 C5 A0 03 A2 00 CA D0 FD 88 D0 F8 4C 00 03\r"));
    expect(m.until("0300:")).toBe(true);
    m.port.sendSerial(ascii("300R\r"));
    m.port.watchRegisters(true);
    m.stepUntil((f) => f.regs!.pc >= 0x0300 && f.regs!.pc < 0x0310, "the program at $0300 running");
    m.port.watchRegisters(false);
    let sq = 0;
    let n = 0;
    for (let i = 0; i < 20; ++i) {
      const a = m.step().audio!;
      for (let k = 0; k < a.length; k += 2) {
        expect(a[k + 1]).toBe(a[k]);
        sq += a[k] * a[k];
        ++n;
      }
    }
    const rms = Math.sqrt(sq / n);
    expect(rms).toBeGreaterThan(0.18); // a square at +-0.2
    expect(rms).toBeLessThan(0.21);
  });

  test("a .sid tune: onto the card, its songs, heard, stopped; a bad file refused, the tune playing on", async () => {
    const m = await open();
    m.until(GREETING);
    await m.pastSplash();
    m.port.listen(48_000);
    expect(m.step().soundRunning).toBe(false);
    const t = await m.port.playSid(fakeSid({ songs: 3, name: "Test Tone", flags: 0x24 }));
    expect(t).toEqual({ name: "Test Tone", author: "OO-1 tests", released: "2026", songs: 3, song: 1, rsid: false, clock: "PAL", model: "8580", warnings: [] });
    m.stepUntil((f) => f.soundRunning, "the tune running");
    const loud = () => {
      let sq = 0;
      let n = 0;
      for (let i = 0; i < 20; ++i) {
        const a = m.step().audio!;
        for (const v of a) sq += v * v;
        n += a.length;
      }
      return Math.sqrt(sq / n);
    };
    expect(loud()).toBeGreaterThan(0.05); // a triangle at full envelope, on both sides (a mono tune)
    expect((await m.port.playSong(3)).song).toBe(3);
    // The card runs init again: SID A's pitch (the card's shadow) is song 3's.
    await m.stepUntilRead(async () => (await m.port.readSound())!.sids![1] === 0x18, "song 3's init run");
    await expect(m.port.playSong(4)).rejects.toThrow(/has 3 songs/); // the firmware's player says so
    await expect(m.port.playSid(new Uint8Array([1, 2, 3]))).rejects.toThrow(/not a \.sid file/);
    expect(m.step().soundRunning).toBe(true); // the tune plays on
    m.port.stopSid();
    m.stepUntil((f) => !f.soundRunning, "the tune stopped");
    loud(); // the DC settling
    expect(loud()).toBeLessThan(0.002);
    const big = await m.port.playSid(fakeSid({ rsid: true, sid3: 0x44 }));
    expect(big.rsid).toBe(true);
    expect(big.warnings).toEqual(["it needs a third SID, at $D440", "an RSID tune expects a whole C64 (VIC-II, CIA 2, ROMs)"]);
    m.port.setPower(false);
    m.port.setPower(true);
    expect(m.step().soundRunning).toBe(false); // a power cycle: gone
  }, 20_000); // the boot, the splash and two tunes passed vitest's 5 s under host load: the host's, not the port's speed

  test("the video card's registers in every frame: the splash, the BIOS's text screen, then the demo's picture", async () => {
    const m = await open();
    expect(m.until(GREETING)).toBe(true);
    expect(m.step().videoCard).toEqual({ ctrl: 0x03, splash: 0x01 }); // VINIT's layer 0, under the splash
    await m.pastSplash();
    expect(m.step().videoCard).toEqual({ ctrl: 0x03, splash: 0x00 });
    m.port.sendSerial(ascii("C803R\r"));
    let f = m.step();
    for (let i = 0; i < 120 && f.videoCard?.ctrl !== 0x0f; ++i) f = m.step();
    expect(f.videoCard?.ctrl).toBe(0x0f); // display, both layers, sprites
    m.port.setPower(false);
    expect(m.step().videoCard).toBeNull();
  });

  test("the owner's BIOS: opened instead of the built-in one, its version read from it", async () => {
    const builtIn = await open();
    expect(builtIn.connected.bios).toBe("0.26");
    const core = await load();
    const rom = core.FS!.readFile("/roms/bios.rom").slice();
    const at = biosVersionAt(rom);
    rom.set(ascii("7.77"), at); // a build of its own: "BACKPLANE BIOS 7.77"
    const mine = await open(rom);
    expect(mine.connected.bios).toBe("7.77");
    expect(mine.until("BACKPLANE BIOS 7.77")).toBe(true);
    expect(await mine.port.resolve("ECHO")).toBeNull(); // no labels: the built-in ones are another build's
    expect(biosVersion(ascii("nothing here"))).toBe("");
  });

  test("a BIOS bigger than the flash is a rejection with the reason", async () => {
    const port = new WasmPort({ load, scheduler: new ManualClock(), bios: new Uint8Array(MAX_BIOS + 1) });
    await expect(port.connect()).rejects.toThrow(/cannot open/);
  });

  test("a machine that will not open is a rejection with the reason", async () => {
    const port = new WasmPort({ load, scheduler: new ManualClock(), machine: "/machines/nope.machine" });
    await expect(port.connect()).rejects.toThrow(/nope\.machine/);
  });

  test("a cartridge in, Start Apple IIe: Apple II mode, its switches, the cards in I/O space, Ctrl-Reset", async () => {
    const m = await open();
    expect(m.until(GREETING)).toBe(true);
    expect(m.step().apple).toBe(false);
    expect((await m.port.readApple())?.mode).toBe(false);
    m.clear();
    await m.port.insertCartridge({ rom: fakeIIeRom(), chars: null, diskBoot: null, diskSequencer: null });
    expect(m.until(GREETING)).toBe(true); // plugged in with the power off: a fresh boot
    m.port.press("cont"); // anything running...
    startApple(m.port); // ...START gets back to the monitor first
    let f = m.step();
    for (let i = 0; i < 120 && !f.apple; ++i) f = m.step();
    expect(f.apple).toBe(true);
    expect(f.fixedHz).toBe(1_020_484);
    await m.stepUntilRead(async () => (await m.port.readMemory(0x0400, 2, "physical"))[0] === 0xc1, "the stand-in's \"A\" on the screen");
    expect((await m.port.readMemory(0x0300, 1, "physical"))[0]).toBe(1); // reset once
    const s = await m.port.readApple();
    expect(s?.mode).toBe(true);
    expect(s?.altchar).toBe(true); // its STA $C00F
    expect(f.disk?.motor).toBe(false); // its motor on and off: the drive runs on
    expect(f.disk?.spinning).toBe(true);
    expect(s?.text).toBe(true);
    expect((await m.port.readMemory(0xc4ff, 1, "io"))[0]).toBe(0x92); // the video card, though...
    expect((await m.port.readMemory(0xc4ff, 1, "cpu"))[0]).not.toBe(0x92); // ...the CPU sees the Apple's $C4FF
    typeReset(m.port, false); // Ctrl-Delete on the USB keyboard
    await m.stepUntilRead(async () => (await m.port.readMemory(0x0300, 1, "physical"))[0] === 2, "the stand-in reset again");
    expect(m.step().apple).toBe(true); // Ctrl-Reset stays in Apple II mode
    m.port.setPower(false);
    expect(m.step().apple).toBe(false);
  });

  test("a cartridge that does not fit is refused, the old one stays; out, C806R says so", async () => {
    const m = await open();
    await m.port.insertCartridge({ rom: fakeIIeRom(), chars: null, diskBoot: null, diskSequencer: null });
    await expect(m.port.insertCartridge({ rom: new Uint8Array(100), chars: null, diskBoot: null, diskSequencer: null })).rejects.toThrow(/16 KB/);
    await expect(m.port.insertCartridge({ rom: fakeIIeRom(), chars: new Uint8Array(100), diskBoot: null, diskSequencer: null })).rejects.toThrow(/character ROM/);
    m.port.setPower(false);
    m.port.setPower(true); // the next power cycle keeps the flash: the refused ones did not touch it
    m.clear();
    expect(m.until(GREETING)).toBe(true);
    m.port.sendSerial(ascii("C806R\r"));
    let f = m.step();
    for (let i = 0; i < 120 && !f.apple; ++i) f = m.step();
    expect(f.apple).toBe(true); // the first one is still in
    await m.port.insertCartridge(null);
    m.clear();
    expect(m.until(GREETING)).toBe(true);
    m.port.sendSerial(ascii("C806R\r"));
    expect(m.until("NO APPLE IIE ROM")).toBe(true);
  });

  test("the IIe ROM row writes ROM A's image 0 and set 0, not ROM B; kept through a power cycle; out, both erased", async () => {
    const m = await open();
    expect(m.until(GREETING)).toBe(true);
    const at = async (addr: number, n = 1) => await m.port.readMemory(addr, n, "physical");
    expect((await at(0xf03bb3))[0]).toBe(0xff); // ROM A's image 0: nothing yet
    await m.port.insertCartridge({ rom: fakeIIeRom(), chars: new Uint8Array(8192).fill(0x11), diskBoot: null, diskSequencer: null });
    expect((await at(0xf03bb3))[0]).toBe(0x06); // the IIe's ID byte at the image's $FBB3
    expect((await at(0xf83bb3))[0]).toBe(0xff); // ROM B, the game cartridge, untouched
    expect(Array.from(await at(0xf10000, 2))).toEqual([0x11, 0x11]); // set 0
    expect((await at(0xf11fff))[0]).toBe(0x11);
    m.port.setPower(false);
    m.port.setPower(true); // flash: through the power cycle
    expect((await at(0xf03bb3))[0]).toBe(0x06);
    expect((await at(0xf10000))[0]).toBe(0x11);
    await m.port.insertCartridge(null);
    expect((await at(0xf03bb3))[0]).toBe(0xff);
    expect((await at(0xf10000))[0]).toBe(0xff);
  });

  test("a Disk II PROM keeps ROM A's image 0 as a program's flash commands left it; a new IIe ROM writes it again", async () => {
    const m = await open();
    expect(m.until(GREETING)).toBe(true);
    const at = async (addr: number) => (await m.port.readMemory(addr, 1, "physical"))[0];
    const rom = fakeIIeRom();
    rom[0x0100] = 0xff; // erased there, for the program to write
    await m.port.insertCartridge({ rom, chars: null, diskBoot: null, diskSequencer: null });
    m.clear();
    expect(m.until(GREETING)).toBe(true); // a power cycle
    expect(await at(0xf00100)).toBe(0xff);
    // $5A into image 0's $0100 by the even chip's program command, through W1; W1 back to block 1.
    const woz = await biosLabel("WOZMON");
    m.clear();
    m.port.sendSerial(ascii("1000: 08 78 A9 82 8D 81 C6 A9 AA 8D AA 6A A9 81 8D 81 C6 A9 55 8D 54 55\r"));
    m.port.sendSerial(ascii("1016: A9 82 8D 81 C6 A9 A0 8D AA 6A A9 80 8D 81 C6 A9 5A 8D 00 41\r"));
    m.port.sendSerial(ascii(`102A: A9 01 8D 81 C6 28 4C ${hex2(woz & 0xff)} ${hex2(woz >> 8)}\r1000R\r`));
    m.stepUntil(() => m.output().includes("1000R") && m.output().endsWith("\\\r"), "the program run and back at the monitor's prompt");
    expect(await at(0xf00100)).toBe(0x5a);
    // The row's IIe ROM as it was, and a Disk II PROM: image 0 is not written again.
    await m.port.insertCartridge({ rom, chars: null, diskBoot: new Uint8Array(256).fill(0x60), diskSequencer: null });
    expect(await at(0xf00100)).toBe(0x5a);
    expect(await at(0xf03bb3)).toBe(0x06);
    await m.port.insertCartridge({ rom, chars: null, diskBoot: null, diskSequencer: null }); // the PROM out
    expect(await at(0xf00100)).toBe(0x5a);
    await m.port.insertCartridge({ rom: fakeIIeRom(), chars: null, diskBoot: null, diskSequencer: null }); // new bytes
    expect(await at(0xf00100)).toBe(0x00);
  });

  test("the SD card: in, written by the machine, saved, kept through a power cycle, out", async () => {
    const m = await open();
    expect(m.until(GREETING)).toBe(true);
    expect(m.step().sd).toEqual({ present: false, busy: false, changed: false });
    await expect(m.port.insertSd(new Uint8Array(100), "tiny.img")).rejects.toThrow(/tiny\.img: not an SD card image/);
    expect(await m.port.insertSd(new Uint8Array(64 * 512), "raw.img")).toEqual({ name: "raw.img", sectors: 64, writeProtected: false, changed: false });
    // The card starts up (INIT_MS) before it takes a command, and the program below doesn't look: wait for READY
    // (STATUS, $C381, bit 6), as the BIOS does, read by the CPU through the monitor. (A peek is no good here: the card's
    // time is caught up when the bus reaches it, so a peek can show the start-up as it was at the last access.)
    const status = () => /C381: ([0-9A-F]{2})/.exec(m.output());
    let ready = false;
    for (let i = 0; i < 20 && !ready; ++i) {
      m.clear();
      m.port.sendSerial(ascii("C381\r"));
      m.stepUntil(() => status() !== null, "the monitor's answer");
      ready = (parseInt(status()![1], 16) & 0x40) !== 0;
    }
    expect(ready, "the SD card started up").toBe(true);
    // WRITE sector 0 of the raw card, $AA throughout, by a CPU loop; JMP back to the monitor.
    const woz = await biosLabel("WOZMON");
    m.clear();
    m.port.sendSerial(ascii("1000: A9 01 8D 8A C3 9C 8B C3 9C 84 C3 9C 86 C3 A9 30 8D 83 C3\r"));
    m.port.sendSerial(ascii(`1013: A0 00 A9 AA 8D 8C C3 C8 D0 FA 8D 8C C3 C8 D0 FA 4C ${hex2(woz & 0xff)} ${hex2(woz >> 8)}\r1000R\r`));
    let lit = false;
    // The command's light, though it's done within a frame, and the monitor's prompt after it. Every frame is stepped:
    // `lit ||= m.step()...` stopped stepping at the light, and with the serial card pacing the echo the prompt comes a
    // frame after the light (a test-method change).
    for (let i = 0; i < 30 && !(lit && m.output().endsWith("\\\r")); ++i) {
      const busy = m.step().sd!.busy;
      lit ||= busy;
    }
    expect(m.output()).toContain("1000R");
    expect(m.output().endsWith("\\\r")).toBe(true); // the monitor's prompt...
    expect(m.output()).not.toContain(GREETING); // ...not a second start-up
    expect(lit).toBe(true);
    expect(m.step().sd).toEqual({ present: true, busy: false, changed: true });
    expect((await m.port.readSdInfo())?.changed).toBe(true);
    const saved = await m.port.saveSd();
    expect(saved.length).toBe(64 * 512);
    expect(Array.from(saved.subarray(0, 512)).every((b) => b === 0xaa)).toBe(true);
    expect(saved[512]).toBe(0);
    expect(m.step().sd!.changed).toBe(false); // saved
    m.port.setSdWriteProtect(true);
    expect((await m.port.readSdInfo())?.writeProtected).toBe(true);
    m.port.setPower(false);
    m.port.setPower(true); // a new machine: the card is still in the slot
    expect((await m.port.readSdInfo())?.name).toBe("raw.img");
    expect((await m.port.saveSd())[0]).toBe(0xaa);
    m.port.ejectSd();
    expect(await m.port.readSdInfo()).toBeNull();
    await expect(m.port.saveSd()).rejects.toThrow(/no card in the slot/);
  });

  test("disks: in, saved in each format, write-protected, kept through a power cycle, out", async () => {
    const m = await open();
    const dsk = Uint8Array.from({ length: 143_360 }, (_, i) => (i * 7 + (i >> 8)) & 0xff);
    await expect(m.port.insertDisk(0, new Uint8Array(5), "notes.txt")).rejects.toThrow(/notes\.txt: 5 bytes is no disk image/);
    const info = await m.port.insertDisk(0, dsk, "Random.dsk");
    expect(info).toEqual({ name: "Random.dsk", format: "dsk", writeProtected: false, changed: false, writes: 0 });
    expect(m.step().disk).toEqual({ motor: false, spinning: false, drive: 0, q6: false, q7: false, data: 0, phases: 0, quarterTracks: [0, 0] });
    expect(await m.port.saveDisk(0, "dsk")).toEqual(dsk); // the same 140 KB, by way of the tracks
    const po = await m.port.saveDisk(0, "po");
    expect(po.length).toBe(143_360);
    expect(po).not.toEqual(dsk);                          // the same sectors, another order
    const woz = await m.port.saveDisk(0, "woz");
    expect(String.fromCharCode(...woz.subarray(0, 4))).toBe("WOZ2");
    m.port.setWriteProtect(0, true);
    expect((await m.port.readDiskInfo(0))?.writeProtected).toBe(true);
    m.port.setPower(false);
    m.port.setPower(true);                                // a new machine: the disk is still in the drive
    expect((await m.port.readDiskInfo(0))?.name).toBe("Random.dsk");
    expect(await m.port.saveDisk(0, "dsk")).toEqual(dsk);
    const again = await m.port.insertDisk(1, woz, "Copy.woz");
    expect(again.format).toBe("woz");
    expect(await m.port.saveDisk(1, "dsk")).toEqual(dsk); // the WOZ reads back as the same sectors
    m.port.ejectDisk(0);
    expect(await m.port.readDiskInfo(0)).toBeNull();
    await expect(m.port.saveDisk(0, "woz")).rejects.toThrow(/no disk in drive 1/);
    expect((await m.port.readDisk2())?.drive).toBe(0);
  });
});

describe("opened with the power off, as the page does", () => {
  test("nothing runs until the power comes on: then a cold start to the greeting", async () => {
    const clock = new ManualClock();
    const port = new WasmPort({ load, scheduler: clock, powered: false });
    const frames: FrameState[] = [];
    port.onFrame((f) => frames.push(f));
    await port.connect();
    let out = "";
    const step = () => {
      clock.t += FRAME_MS;
      port.frame();
      const f = frames[frames.length - 1];
      out += String.fromCharCode(...f.serialOut);
      return f;
    };
    for (let i = 0; i < 30; ++i) expect(step().powered).toBe(false);
    expect(out).toBe(""); // not a byte from the BIOS
    expect(await port.hasSd()).toBe(true); // its cards answer while it's off: the page shows their rows
    expect(await port.readDisk2()).not.toBeNull();
    port.setPower(true);
    for (let i = 0; i < 60 && !out.includes(GREETING); ++i) step();
    expect(out).toContain(GREETING);
    expect(frames[frames.length - 1].videoCard?.splash).toBe(1); // the splash, from the cold start
    port.close();
  });

  test("the power turned on before the core has opened: it opens running", async () => {
    const clock = new ManualClock();
    const port = new WasmPort({ load, scheduler: clock, powered: false });
    port.setPower(true); // a quick visitor: the key turned while the core still loads
    let f: FrameState | null = null;
    port.onFrame((frame) => (f = frame));
    await port.connect();
    clock.t += FRAME_MS;
    port.frame();
    expect(f!.powered).toBe(true);
    port.close();
  });
});

// The core's own calls under node, below WasmPort: what apps/web/test/boot.mjs checked (it ran as the web preset's
// web_boot until 2026-12-18) that the port's cases above don't. Every check must see something: a missing module is
// a failure (beforeAll), never a skip.
describe("the core's own calls", () => {
  type Opened = { m: CoreMachine; frame: number; until: (want: string, frames?: number) => string };
  const opened: CoreMachine[] = [];
  afterEach(() => {
    for (const m of opened.splice(0)) m.delete();
  });
  /** The OO-1's embedded machine opened, as the page opens it; booted to the greeting unless `boot` is false. */
  async function open(boot = true): Promise<Opened> {
    const core = await load();
    const m = new core.Machine();
    opened.push(m);
    expect(m.open("/machines/backplane.machine", "/roms/bios.rom", "/roms/bios.rom.lbl"), m.error()).toBe(true);
    const frame = Math.floor(m.nativeHz() / 60); // a 60th of a second of native cycles
    const until = (want: string, frames = 60): string => {
      let out = "";
      for (let i = 0; i < frames && !out.includes(want); ++i) {
        m.run(frame);
        out += m.takeOutput();
      }
      expect(out).toContain(want);
      return out;
    };
    if (boot) until(GREETING);
    return { m, frame, until };
  }

  test("a missing machine is refused, by name", async () => {
    const core = await load();
    const bad = new core.Machine();
    opened.push(bad);
    expect(bad.open("/machines/nope.machine", "", "")).toBe(false);
    expect(bad.error()).toContain("nope.machine");
  });

  test("run takes a frame's budget, and the boot is the banner and the prompt alone", async () => {
    const { m, frame, until } = await open(false);
    expect(m.run(frame)).toBe(0);
    expect(m.lastCycles()).toBeGreaterThanOrEqual(frame);
    expect(m.lastCycles()).toBeLessThan(frame + 16); // one instruction over at most
    expect(m.takeOutput() + until(GREETING)).toBe(GREETING);
  });

  test("the video card: the BIOS's text in its frame and its memory, and 60 frames a second at any clock", async () => {
    const { m, frame } = await open();
    expect(m.hasVideo()).toBe(true);
    expect(m.peekIo(0x489) & 1).toBe(1); // SPLASH, on behind the greeting,
    expect(m.soundDevice().boot).toBe(true); //   with its boot sound
    // The splash's 5 s (300 frames) and its boot sound, run out a frame at a time; twice that is a failure.
    for (let i = 0; i < 600 && (m.peekIo(0x489) !== 0 || m.soundDevice().boot); ++i) m.run(frame);
    const over = m.videoFrames(); // then a frame latched at a vertical blank after it, and drawn whole
    for (let i = 0; i < 10 && m.videoFrames() < over + 2; ++i) m.run(frame);
    expect(m.peekIo(0x489)).toBe(0);
    expect(m.soundDevice().boot).toBe(false);
    const pixels = m.videoFrame();
    expect(pixels.length).toBe(640 * 480 * 4);
    const at = (x: number, y: number) => Array.from(pixels.subarray((y * 640 + x) * 4, (y * 640 + x) * 4 + 4)).join(",");
    expect(at(0, 18)).toBe("170,170,170,255"); // the B of BACKPLANE, row 1, glyph row 2, lit in light grey
    expect(at(6, 18)).toBe("0,0,0,255"); //       and dark beside it
    // The card's own memory: 2 MB, the BIOS's text at $002000.
    expect(m.vramSize()).toBe(0x200000);
    expect(m.vramPeek(0x2000 + 160)).toBe(0x42); // the banner's B, one row down
    const spare = 0x1e1000; // the Apple region's spare: nothing draws it
    m.vramPoke(spare, 0x5a);
    expect(m.vramPeek(spare)).toBe(0x5a);
    m.vramPoke(spare, 0);
    expect(m.vramPeek(0x200000)).toBe(0xff); // past the fitted memory
    const second = (n: number) => n === 59 || n === 60; // 59.94 Hz: where the beam starts decides
    let before = m.videoFrames();
    m.run(frame * 60);
    expect(second(m.videoFrames() - before), String(m.videoFrames() - before)).toBe(true);
    m.setClock(1_020_484);
    before = m.videoFrames();
    m.run(1_020_484);
    expect(second(m.videoFrames() - before), String(m.videoFrames() - before)).toBe(true);
    expect(m.powerCycle(), m.error()).toBe(true); // and through a power cycle, the clock kept
    m.run(1_020_484);
    expect(second(m.videoFrames()), String(m.videoFrames())).toBe(true);
  }, 30_000); // 8 s of the machine's: the host's time, not the core's speed

  test("bytes go in and out as Latin-1, one byte each, not UTF-8", async () => {
    // Woz echoes what it receives, so $E9 must go out and come back as one byte (UTF-8 would send C3 A9). ESC drops
    // the line.
    const { m, until } = await open();
    m.send("é\u001b");
    const echoed = until("\u001b");
    expect(m.peek(0x200)).toBe(0xe9); // Woz's input buffer
    expect(echoed).toContain("é\u001b");
  });

  test("a breakpoint on a label through the card's registers halts there, and says so in STATUS", async () => {
    const { m, frame } = await open();
    const echo = m.resolve("ECHO");
    expect(echo).toBeGreaterThan(0);
    const phys = m.physical(echo);
    [0, 1, 2].forEach((i) => m.cardWrite(0x08 + i, (phys >> (8 * i)) & 0xff));
    m.cardWrite(0x0b, 0x03); // enable, fetch
    m.send("A");
    let why = 0;
    for (let i = 0; i < 10 && why !== 1; ++i) why = m.run(frame);
    expect(why).toBe(1);
    expect(m.regs().pc).toBe(echo);
    expect(m.cardRead(0x0c) & 0x03).toBe(0x03); // STATUS: halted and hit
  });

  test("the trace's newest row is now", async () => {
    const { m } = await open();
    m.setTrace(true, 256);
    for (let i = 0; i < 100 && m.trace(100).length < 400; ++i) m.run(100); // until the trace has 100 rows to give
    const rows = m.trace(100);
    expect(rows.length).toBe(400); // 100 rows of 4 words
    const newest = rows[4 * 99] + rows[4 * 99 + 1] * 2 ** 32;
    expect(newest).toBeLessThanOrEqual(m.cycles());
    expect(newest).toBeGreaterThan(m.cycles() - 16);
  });

  test("an SD card's save whose copy fails leaves the writes unsaved, and the next save takes them", async () => {
    const { m, frame } = await open();
    const hex2 = (n: number) => n.toString(16).toUpperCase().padStart(2, "0");
    const wozmon = m.resolve("WOZMON");
    expect(wozmon).toBeGreaterThan(0);
    // In at the prompt: a card in at power-on would be booted, and a blank one can't be.
    expect(m.insertSd(new Uint8Array(64 * 512), "card.img"), m.error()).toBe(true);
    // WRITE sector 0, $AA throughout, by a CPU loop typed at the monitor (as e2e/sd.spec.ts does), then the monitor.
    m.send("1000: A9 01 8D 8A C3 9C 8B C3 9C 84 C3 9C 86 C3 A9 30 8D 83 C3\r");
    m.send(`1013: A0 00 A9 AA 8D 8C C3 C8 D0 FA 8D 8C C3 C8 D0 FA 4C ${hex2(wozmon & 0xff)} ${hex2(wozmon >> 8)}\r`);
    m.send("1000R\r");
    let out = "";
    for (let i = 0; i < 120 && !(m.sdInfo() & 1 && out.endsWith("\\\r")); ++i) {
      m.run(frame);
      out += m.takeOutput();
    }
    expect(m.sdInfo() & 1).toBe(1); // written to
    expect(out).toContain("1000R");
    expect(out.endsWith("\\\r") && !out.includes(GREETING)).toBe(true); // back at the monitor, not started again
    const spy = vi.spyOn(Uint8Array.prototype, "slice").mockImplementation(() => {
      throw new RangeError("out of memory");
    });
    expect(() => m.sdSave()).toThrow(RangeError);
    spy.mockRestore();
    expect(m.sdInfo() & 1).toBe(1); // still unsaved
    const saved = m.sdSave();
    expect(saved?.length).toBe(64 * 512);
    expect(saved?.[0]).toBe(0xaa);
    expect(saved?.[512]).toBe(0);
    expect(m.sdInfo() & 1).toBe(0);
  });
});
