/**
 * MachinePort over the emulator compiled to WebAssembly (apps/web).
 *
 * It runs on the main thread, one budget of cycles per animation frame:
 * clock rate x the time since the last frame, capped at 100 ms so a tab
 * that was in the background does not try to catch up on minutes. It runs
 * in 50,000-cycle slices: at "max" until 10 ms of the frame are used; at a
 * set clock until the budget is done, or the machine has had 4/5 of the
 * time between frames (at least 12 ms), so a host too slow for the clock
 * runs the machine slower rather than the page. Its share, not a fixed
 * time: where drawing a frame is slow, a fixed few ms would starve the
 * machine and not speed the page up. That time is averaged over frames: a
 * frame's own gap includes the wait for vsync, which the machine's last
 * share sets, so following it swung a slow host between frame rates.
 * FrameState.hz is what it really ran, over wall time while running (not
 * halted, nor a background tab's gap: a frame after the page was hidden,
 * or after 3 s; a merely slow frame counts). A browser stops animation
 * frames in a background tab, so the machine stops there, and a tune with it.
 * Everything else is a direct call into the module.
 *
 * A listener that throws is logged (once) and the rest still hear. If the
 * module itself throws (a wasm abort), the machine is gone: the loop stops,
 * onFail's listeners hear why, and the port acts as if never connected.
 * Calls that only send
 * are dropped until connect() has finished (the panel sends its state once
 * connected); reads before then reject.
 *
 * The scheduler and the module loader are injectable, so tests can step
 * frames by hand against the real module under node.
 *
 * `bios` is the owner's own build of the BIOS, in place of the one built
 * into the module: it goes into the module's file system (and no further)
 * and the machine opens on it, with no labels (the built-in ones are for
 * the built-in ROM). A new BIOS is a new machine, so the page restarts.
 *
 * Which machine (the page's profile, src/machine.ts): the core's files (`core`), the machine file in it, and the
 * address widths. The OO-1's are the defaults. On the OO-2 (`cpuBits` 24) a "cpu" read is peekLong's, 24 bits;
 * "io" covers `ioSize` bytes ($0000-$FFFF there, the OO-2's $F80000 up); the lights carry A20-A23 and TOPRAM (37,
 * not 32); CTRL and SPLASH are read by videoCtrl() and videoSplash(), whichever video card it has. For the debugger
 * (W4): FrameState.regs816, the trace's bank (a fifth word a row), and physical() and resolve() at 24 bits.
 *
 * The dual-816 card's CPU 1 (ooe-6502 issue 114): setCpu1() is its switch (the core's, taking effect at the next power
 * on), FrameState.cpu1 its state while it is fitted, stepCpu() the debugger's step of either CPU, and a trace row's
 * cpuNo the CPU that made it.
 */

import type {
  AppleState,
  ClockState,
  Cpu1State,
  Cartridge,
  Clock,
  DiskFormat,
  DiskInfo,
  DiskStatus,
  FrameState,
  Lights,
  MachinePort,
  PanelKey,
  PortCaps,
  Registers,
  Registers816,
  MouseInput,
  SdInfo,
  SdStatus,
  SidTune,
  SoundCpu,
  TraceRow,
  VideoFrame,
  VideoRegs,
} from "./machine-port";

/** The embind class from bindings.cpp. */
export interface CoreMachine {
  open(machine: string, rom: string, symbols: string): boolean;
  error(): string;
  run(budget: number): number;
  lastCycles(): number;
  powerCycle(): boolean;
  hasCard(): boolean;
  setSwitches(swr: number): void;
  setPanel(halt: boolean, busCycle: boolean): void;
  setLock(locked: boolean): void;
  press(keys: number): void;
  start(): void;
  cardRead(offset: number): number;
  cardWrite(offset: number, value: number): void;
  send(bytes: string): void;
  sendBreak(): void;
  takeOutput(): string;
  regs(): Registers;
  /** A 65C816's registers (W1's); a set at its defaults on a 6502 machine. */
  regs816(): Registers816;
  /** A 24-bit read as the CPU would make it now, with no bus cycle (W1's: either CPU). */
  peekLong(addr: number): number;
  /** The dual-816 card's CPU 1 (ooe-6502 issues 113, 114): its switch, for open() and the next power cycle. */
  setCpu1(on: boolean): void;
  cpu1Socket(): boolean;
  cpu1Fitted(): boolean;
  cpu1Started(): boolean;
  cycles1(): number;
  regs816Cpu(cpu: number): Registers816;
  /** 0 running, 1 in WAI, 2 in STP, 3 held in reset (or not fitted). */
  cpuState(cpu: number): number;
  /** The debugger's step of either CPU: run()'s why. */
  stepCpu(cpu: number): number;
  /** The emulator's own fetch breakpoints (ooe-6502 issue 127): armed at a 24-bit PBR:PC, either CPU. */
  addBreakpoint(addr: number): boolean;
  removeBreakpoint(addr: number): boolean;
  clearBreakpoints(): void;
  /** -1, or halted at one: the CPU that fetched in bits 24 and up, its PBR:PC below. */
  breakpointHit(): number;
  /** What A0-A23 carry for a 24-bit address (W4's: a 65C816's). */
  physicalLong(addr: number): number;
  /** A label or 24-bit hex to its address, or -1 (W4's). */
  resolveLong(text: string): number;
  cycles(): number;
  halted(): boolean;
  stopped(): boolean;
  irq(): boolean;
  peek(addr: number): number;
  peekPhysical(addr: number): number;
  physical(addr: number): number;
  resolve(text: string): number;
  lights(): Float32Array;
  hasVideo(): boolean;
  videoFrames(): number;
  videoFrame(): Uint8Array;
  /** The frame's size: 640 x 480, or the OO-2's card's screen mode's (800 x 600). */
  videoWidth(): number;
  videoHeight(): number;
  /** The video card's CTRL and SPLASH, either card's (the OO-1's or the OO-2's protocol card); 0 without one. */
  videoCtrl(): number;
  videoSplash(): number;
  vramSize(): number;
  vramPeek(addr: number): number;
  vramPoke(addr: number, value: number): void;
  /** The OO-2's video card's text, read-only: its text layer's rows, '\n' after each; "" without it (bindings.cpp). */
  screenText(): string;
  /** The same layer's cells: the columns and the rows, a byte each, then a character and its attribute a cell (bindings.cpp). */
  screenCells(): string;
  setAudioRate(rate: number): void;
  loadSid(bytes: string, song: number): boolean;
  sidSong(song: number): boolean;
  stopSid(): void;
  sidInfo(): { has: boolean; name: string; author: string; released: string; warnings: string; songs: number; song: number; rsid: boolean; ntsc: boolean; mos8580: boolean };
  soundRunning(): boolean;
  soundDevice(): { has: boolean; tune: number; music: number; stream0: number; stream1: number; storeFree: number; store: number; boot: boolean; beep: boolean; voices: string; notes: number; image: number };
  soundSids(): Uint8Array;
  takeAudio(): Float32Array;
  setClock(hz: number): void;
  /** The machine's own CPU clock in whole Hz: its file's `clock cpu` line (native mode's). */
  nativeHz(): number;
  /** The speeds to offer, in the machine's order: its file's `speeds` line, else 1,020,484, "native", "max". */
  speeds(): Clock[];
  fixedHz(): number;
  loadCartridge(rom: string, chars: string, boot: string, sequencer: string): boolean;
  insertDisk(drive: number, bytes: string, name: string): boolean;
  ejectDisk(drive: number): void;
  diskInfo(drive: number): number;
  diskWrites(drive: number): number;
  saveDisk(drive: number, format: string): string;
  setWriteProtect(drive: number, on: boolean): void;
  diskStatus(): number;
  diskQuarter(drive: number): number;
  hasSd(): boolean;
  insertSd(bytes: Uint8Array, name: string): boolean;
  ejectSd(): void;
  sdInfo(): number;
  sdSectors(): number;
  sdSave(): Uint8Array | null;
  setSdWriteProtect(on: boolean): void;
  sdStatus(): number;
  sdCommands(): number;
  soundVoice(chip: number, voice: number): number;
  setRtc(ms: number): void;
  syncRtc(ms: number): void;
  rtc(): Uint8Array;
  /** The north bridge's timebase: TBCTL, MS0-MS3, MSSL, MSSH (no latch taken); empty with no bridge. */
  timebase(): Uint8Array;
  /** The north bridge's random source: RNGST, RNGCNT (no byte taken); empty with no bridge. */
  random(): Uint8Array;
  soundCpu(): { has: boolean; pc: number; a: number; x: number; y: number; s: number; p: number; state: number; cycles: number; ddr: number; port: number; timer: number; latch: number; timerOn: boolean; frame: number; frameEn: number; raster: number };
  appleMode(): boolean;
  appleSwitches(): number;
  peekIo(offset: number): number;
  hasJoysticks(): boolean;
  setJoystick(n: number, bits: number): void;
  joystick(n: number): number;
  hasPads(): boolean;
  setPad(n: number, bits: number): void;
  unplugPad(n: number): void;
  hasUsb(): boolean;
  usbKey(usage: number, down: boolean): void;
  usbQueued(): number;
  usbCapsLock(): boolean;
  usbDropKeys(): void;
  usbMouseTo(x: number, y: number): void;
  usbMouseMove(dx: number, dy: number): void;
  usbMouseButtons(buttons: number): void;
  usbMouseWheel(steps: number): void;
  setLights(on: boolean): void;
  setTrace(on: boolean, depth: number): void;
  trace(max: number): Uint32Array;
  delete(): void;
}

export interface CoreModule {
  Machine: new () => CoreMachine;
  /** The module's memory file system (-sEXPORTED_RUNTIME_METHODS=FS). */
  FS?: { writeFile(path: string, data: Uint8Array): void; readFile(path: string): Uint8Array };
}

export interface Scheduler {
  now(): number;
  request(callback: () => void): number;
  cancel(handle: number): void;
}

export interface WasmPortOptions {
  /** Default: import core/<core>.mjs next to the page. */
  load?: () => Promise<CoreModule>;
  /** The core's name beside the page, core/<core>.mjs and .wasm: "oo1" (the default) or "oo2". */
  core?: string;
  /** The CPU's address width: 16 (the default: a 6502) or 24 (a 65C816: "cpu" reads by peekLong, A0-A23 lit). */
  cpuBits?: 16 | 24;
  /** I/O space's size for "io" reads: $1000 (the default, the OO-1's) or $10000 (the OO-2's $F80000-$F8FFFF). */
  ioSize?: number;
  /** The USB card's block in I/O space, for the mouse's registers: $580 (the default, the OO-1's $C580) or $B000 (the OO-2's $F8B000). */
  usbIo?: number;
  /** What this machine's page has that the defaults say otherwise: no cartridge or Disk II on the OO-2. */
  caps?: Partial<Pick<PortCaps, "cartridge" | "disk">>;
  scheduler?: Scheduler;
  /** The files built into the module. */
  machine?: string;
  rom?: string;
  symbols?: string;
  /** The owner's BIOS ROM, to open the machine on instead of `rom`. */
  bios?: Uint8Array;
  /** Open with the power on (the default), or off until setPower(true): a cold start then. */
  powered?: boolean;
}

export const MAX_FRAME_MS = 100;
/** A frame this late was a background tab (or a debugger pause), not the host's speed. */
export const BACKGROUND_GAP_MS = 3000;
export const MAX_SLICE = 50_000;
export const MAX_FRAME_BUDGET_MS = 10;
export const FIXED_FRAME_BUDGET_MS = 12;
/** A set clock's machine may use this many times what the page took between its frames. */
export const FIXED_FRAME_SHARE = 4;
/** Frames the page's time is averaged over. */
export const PAGE_SMOOTHING = 16;

/** Where the owner's BIOS goes in the module's file system. */
export const USER_BIOS = "/roms/user-bios.rom";
/** The flash the BIOS is in: rom_a, $F00000-$F7FFFF (machines/backplane.machine). */
export const MAX_BIOS = 512 * 1024;

/** "0.13" from a ROM that greets "BACKPLANE BIOS 0.13", or "". */
export function biosVersion(rom: Uint8Array): string {
  const want = Array.from("BACKPLANE BIOS ", (c) => c.charCodeAt(0));
  outer: for (let i = 0; i + want.length < rom.length; ++i) {
    for (let j = 0; j < want.length; ++j) if (rom[i + j] !== want[j]) continue outer;
    let v = "";
    for (let k = i + want.length; k < rom.length && v.length < 16 && /[0-9A-Za-z.\-]/.test(String.fromCharCode(rom[k])); ++k) v += String.fromCharCode(rom[k]);
    if (v) return v;
  }
  return "";
}

const KEY_BITS: Record<Exclude<PanelKey, "start">, number> = { load: 1, exam: 2, dep: 4, cont: 8 };

const browserScheduler: Scheduler = {
  now: () => performance.now(),
  request: (callback) => requestAnimationFrame(() => callback()),
  cancel: (handle) => cancelAnimationFrame(handle),
};

/** The core's URL: next to the page, with the build's hash of it so a cache never serves an old one. */
export function coreUrl(file: string, base: string, version: string | undefined): string {
  const url = new URL(`core/${file}`, base);
  if (version) url.searchParams.set("v", version);
  return url.href;
}

function loadFromPage(core: string): () => Promise<CoreModule> {
  return async () => {
    const version = import.meta.env.VITE_CORE_VERSION as string | undefined;
    const at = (file: string) => coreUrl(file, document.baseURI, version);
    type Factory = (options: { locateFile: (file: string) => string }) => Promise<CoreModule>;
    const mod = (await import(/* @vite-ignore */ at(`${core}.mjs`))) as { default: Factory };
    return mod.default({ locateFile: at }); // the .wasm too, not just the script
  };
}

/** Latin-1: one char per byte, as the module's strings are. */
function bytesToString(bytes: Uint8Array): string {
  let s = "";
  for (const b of bytes) s += String.fromCharCode(b);
  return s;
}

function stringToBytes(s: string): Uint8Array {
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; ++i) out[i] = s.charCodeAt(i) & 0xff;
  return out;
}

/** Milliseconds since 1970 on the local wall clock: what the DS3231 is set to (setRtc), the fraction its phase. */
export function wallClock(d: Date): number {
  return d.getTime() - d.getTimezoneOffset() * 60_000;
}

export class WasmPort implements MachinePort {
  readonly caps: PortCaps = { registers: true, trace: true, busCycleStep: false, video: true, usb: true, power: true, cartridge: true, disk: true, audio: true, sid: true, sd: true, joysticks: false, pads: false }; // joysticks, pads: once open, if the machine has them

  private readonly load: () => Promise<CoreModule>;
  private readonly scheduler: Scheduler;
  private readonly files: { machine: string; rom: string; symbols: string };
  private readonly bios: Uint8Array | undefined;
  private readonly wide: boolean;
  private readonly ioMask: number;
  private readonly usbIo: number;
  private m: CoreMachine | null = null;
  private handle: number | null = null;
  private last = 0;
  private ranUntil = 0;
  private wasHidden = false;
  private readonly onVisibility = () => void (this.wasHidden = true);
  private page = 0; // the page's time between frames, smoothed
  private clock: Clock = "native";
  private powered = true;
  private lightsOn = false;
  private regsOn = false;
  private cpu1On = false;
  private videoOn = false;
  private videoSeen = -1;
  private audioRate = 0;
  private readonly listeners = new Set<(frame: FrameState) => void>();
  private readonly failListeners = new Set<(why: string) => void>();
  private readonly reported = new WeakSet<object>();
  private speedCycles = 0;
  private speedMs = 0;
  private hz = 0;
  private windows = 0;
  private readonly diskNames = ["", ""];
  private sdName = "";
  private sdCommands = 0;

  constructor(options: WasmPortOptions = {}) {
    this.load = options.load ?? loadFromPage(options.core ?? "oo1");
    this.scheduler = options.scheduler ?? browserScheduler;
    this.wide = options.cpuBits === 24;
    this.ioMask = (options.ioSize ?? 0x1000) - 1;
    this.usbIo = options.usbIo ?? 0x580;
    Object.assign(this.caps, options.caps);
    this.files = {
      machine: options.machine ?? "/machines/backplane.machine",
      rom: options.rom ?? "/roms/bios.rom",
      symbols: options.symbols ?? "/roms/bios.rom.lbl",
    };
    this.bios = options.bios;
    this.powered = options.powered ?? true;
  }

  async connect(): Promise<{ machine: string; bios?: string; hz: number; speeds: Clock[]; cpu1Socket?: boolean }> {
    const core = await this.load();
    let rom = this.files.rom;
    let symbols = this.files.symbols;
    if (this.bios) {
      if (!core.FS) throw new Error("this core cannot take a BIOS of your own");
      core.FS.writeFile(USER_BIOS, this.bios);
      rom = USER_BIOS;
      symbols = "";
    }
    const m = new core.Machine();
    m.setCpu1(this.cpu1On);
    if (!m.open(this.files.machine, rom, symbols)) {
      const why = m.error();
      m.delete();
      throw new Error(`cannot open ${this.files.machine}: ${why}`);
    }
    this.m = m;
    this.caps.joysticks = m.hasJoysticks();
    this.caps.pads = m.hasPads();
    m.setRtc(wallClock(new Date())); // the DS3231, set as the owner would set it
    this.setClock(this.clock); // the video card keeps time by it
    m.setAudioRate(this.audioRate);
    this.last = this.ranUntil = this.scheduler.now();
    if (typeof document !== "undefined") document.addEventListener("visibilitychange", this.onVisibility);
    this.schedule();
    let bios = "";
    try {
      bios = biosVersion(this.bios ?? core.FS?.readFile(rom) ?? new Uint8Array(0));
    } catch {
      /* no version to show: fine */
    }
    return { machine: this.files.machine, bios, hz: m.nativeHz(), speeds: m.speeds(), cpu1Socket: this.wide && m.cpu1Socket() };
  }

  setCpu1(on: boolean): void {
    this.cpu1On = on;
    this.m?.setCpu1(on); // the machine open keeps what it was built with until its next power cycle
  }

  stepCpu(cpu: number): void {
    if (this.powered) this.m?.stepCpu(cpu);
  }

  addBreakpoint(addr: number): void {
    if (this.wide) this.m?.addBreakpoint(addr & 0xffffff);
  }

  clearBreakpoints(): void {
    if (this.wide) this.m?.clearBreakpoints();
  }

  /** CPU 1 as the frame finds it: null unless it is fitted. */
  private readCpu1(m: CoreMachine): Cpu1State | null {
    if (!this.wide || !this.powered || !m.cpu1Fitted()) return null;
    const states = ["running", "waiting", "stopped", "held"] as const;
    return {
      started: m.cpu1Started(),
      state: states[m.cpuState(1)] ?? "held",
      cycles: m.cycles1(),
      regs816: this.regsOn ? m.regs816Cpu(1) : null,
    };
  }

  close(): void {
    if (this.handle !== null) this.scheduler.cancel(this.handle);
    this.handle = null;
    if (typeof document !== "undefined") document.removeEventListener("visibilitychange", this.onVisibility);
    this.m?.delete();
    this.m = null;
  }

  private get machine(): CoreMachine {
    if (!this.m) throw new Error("not connected");
    return this.m;
  }

  private schedule(): void {
    this.handle = this.scheduler.request(() => this.frame());
  }

  /** One animation frame: run a budget, then tell the listeners. Public for tests. */
  frame(): void {
    const m = this.m;
    if (!m) return;
    let state: FrameState;
    try {
      state = this.advance(m);
    } catch (err) {
      return this.fail(err);
    }
    for (const listener of this.listeners) {
      try {
        listener(state);
      } catch (err) {
        if (this.reported.has(listener)) continue;
        this.reported.add(listener);
        console.error("OO-1: a frame listener threw", err);
      }
    }
    this.schedule();
  }

  private fail(err: unknown): void {
    this.m = null; // not deleted: an aborted module may throw on that too
    this.handle = null;
    const why = err instanceof Error ? err.message : String(err);
    for (const listener of this.failListeners) listener(why);
  }

  private advance(m: CoreMachine): FrameState {
    const now = this.scheduler.now();
    const wall = Math.max(now - this.last, 0);
    const dt = Math.min(wall, MAX_FRAME_MS);
    this.last = now;

    let ran = 0;
    const fixed = this.powered ? m.fixedHz() : 0; // Apple II mode: the clock card follows the mode
    const clock: number | "max" = fixed || this.rate(this.clock);
    if (this.powered) {
      const budget = clock === "max" ? Infinity : Math.round((clock * dt) / 1000);
      const gap = Math.min(Math.max(now - this.ranUntil, 0), MAX_FRAME_MS); // drawing, the listeners, the browser, the wait for vsync
      const page = (this.page = this.page ? this.page + (gap - this.page) / PAGE_SMOOTHING : gap);
      const until = now + (clock === "max" ? MAX_FRAME_BUDGET_MS : Math.max(FIXED_FRAME_BUDGET_MS, FIXED_FRAME_SHARE * page));
      while (ran < budget) {
        const why = m.run(Math.min(MAX_SLICE, budget - ran));
        const cycles = m.lastCycles();
        ran += cycles;
        if (why !== 0 || !cycles || this.scheduler.now() >= until) break;
      }
      // The DS3231 counts the CPU's time, so a slow frame, a background tab or a pause leaves it behind
      // this computer's clock: it catches up as the machine runs. Max is meant to run ahead of it.
      if (ran && clock !== "max") m.syncRtc(wallClock(new Date()));
    }
    this.ranUntil = this.scheduler.now();
    this.measure(ran, wall);

    const out = this.powered ? stringToBytes(m.takeOutput()) : new Uint8Array(0);
    const state: FrameState = {
      cycles: m.cycles(),
      powered: this.powered,
      halted: this.powered && m.halted(),
      stopped: this.powered && m.stopped(),
      irq: this.powered && m.irq(),
      hz: this.hz,
      fixedHz: this.powered ? m.fixedHz() : 0, // as the run left it, as everything here is
      apple: this.powered && m.appleMode(),
      soundRunning: this.powered && m.soundRunning(),
      keysQueued: this.powered ? m.usbQueued() : 0,
      disk: this.powered ? this.readDiskStatus(m) : null,
      sd: this.powered ? this.readSdStatus(m) : null,
      videoCard: this.powered ? this.readVideoRegs(m) : null,
      serialOut: out,
      lights: this.lightsOn && this.powered ? this.readLights(m) : null,
      regs: this.regsOn && this.powered ? m.regs() : null,
      ...(this.wide ? { regs816: this.regsOn && this.powered ? m.regs816() : null, cpu1: this.readCpu1(m) } : {}),
      video: this.videoOn && this.powered ? this.readVideo(m) : null,
      audio: this.audioRate && this.powered ? new Float32Array(m.takeAudio()) : null, // copied out of the module's memory
    };
    return state;
  }

  /** CTRL ($C480) and SPLASH ($C489), read with no bus cycle; on the OO-2, its protocol card's, by the core. */
  private readVideoRegs(m: CoreMachine): VideoRegs | null {
    if (!m.hasVideo()) return null;
    if (this.wide) return { ctrl: m.videoCtrl(), splash: m.videoSplash() };
    return { ctrl: m.peekIo(0x480), splash: m.peekIo(0x489) };
  }

  private readSdStatus(m: CoreMachine): SdStatus | null {
    const v = m.sdStatus();
    if (v < 0) return null;
    const commands = m.sdCommands();
    const busy = (v & 0x80) !== 0 || commands !== this.sdCommands; // one started and done within the frame counts
    this.sdCommands = commands;
    const info = m.sdInfo(); // -1: the slot is empty
    return { present: (v & 0x20) !== 0, busy, changed: info >= 0 && (info & 1) === 1 };
  }

  private readDiskStatus(m: CoreMachine): DiskStatus | null {
    const v = m.diskStatus();
    if (v < 0) return null;
    return {
      motor: (v & 1) !== 0,
      spinning: (v & 2) !== 0,
      drive: (v >> 2) & 1,
      q6: (v & 8) !== 0,
      q7: (v & 16) !== 0,
      data: (v >> 8) & 0xff,
      phases: (v >> 16) & 0xf,
      quarterTracks: [m.diskQuarter(0), m.diskQuarter(1)],
    };
  }

  private measure(cycles: number, ms: number): void {
    const back = this.wasHidden || ms > BACKGROUND_GAP_MS;
    this.wasHidden = false;
    if (!cycles || back) {
      // Halted, off, or back from a background tab: not the speed it runs at. Start the window again.
      this.speedCycles = this.speedMs = 0;
      return;
    }
    this.speedCycles += cycles;
    this.speedMs += ms;
    if (this.speedMs >= 1000) {
      this.hz = (this.speedCycles * 1000) / this.speedMs;
      ++this.windows;
      this.speedCycles = 0;
      this.speedMs = 0;
    }
  }

  private readLights(m: CoreMachine): Lights {
    const v = m.lights().slice(); // a view into the module's memory: copy before it moves
    // On a 65C816 machine A20-A23 come after the 32, then TOPRAM (37 in all): the address lamps are A0-A23 there.
    const addr = this.wide ? Float32Array.from([...v.subarray(0, 20), ...v.subarray(32, 36)]) : v.subarray(0, 20);
    const lights: Lights = { addr, data: v.subarray(20, 28), sync: v[28], rwb: v[29], vpb: v[30], rdy: v[31] };
    if (this.wide) lights.topram = v[36] ?? 0;
    return lights;
  }

  /** A frame the card finished since the last one sent, copied out of the module's memory; else null. */
  private readVideo(m: CoreMachine): VideoFrame | null {
    if (!m.hasVideo()) return null;
    const frames = m.videoFrames();
    if (frames === this.videoSeen) return null;
    this.videoSeen = frames;
    return { width: m.videoWidth(), height: m.videoHeight(), frames, pixels: new Uint8ClampedArray(m.videoFrame()) };
  }

  /** The clock the machine runs at in native mode, its machine file's `clock cpu`; 0 before connect(). */
  nativeHz(): number {
    return this.m?.nativeHz() ?? 0;
  }

  /** The speed windows (FrameState.hz's) ended since the port was made: a test waits for one to end, not for a time. */
  get speedWindows(): number {
    return this.windows;
  }

  setClock(clock: Clock): void {
    this.clock = clock;
    if (this.m) {
      const rate = this.rate(clock);
      this.m.setClock(rate === "max" ? 0 : rate); // "max": the card keeps native mode's time
    }
  }

  /** A clock in Hz: "native" is the open machine's own (its file's `clock cpu`); "max" stays as it is. */
  private rate(clock: Clock): number | "max" {
    return clock === "native" ? (this.m?.nativeHz() ?? 0) : clock;
  }

  setPower(on: boolean): void {
    if (on === this.powered) return;
    this.powered = on;
    this.hz = 0;
    this.videoSeen = -1;
    // Before connect() has opened it, the machine opens powered as set here: a cold start either way.
    if (on && this.m && !this.m.powerCycle()) throw new Error(`power on failed: ${this.m.error()}`);
  }

  setSwitches(swr: number): void {
    this.m?.setSwitches(swr);
  }

  setPanel(panel: { halt: boolean; busCycle: boolean }): void {
    this.m?.setPanel(panel.halt, panel.busCycle);
  }

  setLock(locked: boolean): void {
    this.m?.setLock(locked);
  }

  press(key: PanelKey): void {
    if (key === "start") this.m?.start();
    else this.m?.press(KEY_BITS[key]);
  }

  async cardRead(offset: number): Promise<number> {
    return this.machine.cardRead(offset);
  }

  cardWrite(offset: number, value: number): void {
    this.m?.cardWrite(offset, value);
  }

  sendSerial(bytes: Uint8Array): void {
    this.m?.send(bytesToString(bytes));
  }

  sendSerialBreak(): void {
    this.m?.sendBreak();
  }

  sendKey(usage: number, down: boolean): void {
    this.m?.usbKey(usage, down);
  }

  stopTyping(): void {
    this.m?.usbDropKeys();
  }

  usbCapsLock(): boolean {
    return this.m?.usbCapsLock() ?? false;
  }

  setJoystick(stick: number, pressed: number): void {
    this.m?.setJoystick(stick & 1, pressed & 0x1f);
  }

  setPad(pad: number, pressed: number): void {
    this.m?.setPad(pad & 3, pressed & 0xfff);
  }

  unplugPad(pad: number): void {
    this.m?.unplugPad(pad & 3);
  }

  sendMouse(mouse: MouseInput): void {
    const m = this.m;
    if (!m) return;
    if (mouse.x !== undefined && mouse.y !== undefined) {
      let x = Math.round(mouse.x),
        y = Math.round(mouse.y);
      if (this.mouseAbsolute()) {
        // The card's limits, MAXX and MAXY (+$17-$1A: $C597-$C59A on the OO-1, $F8B017-$F8B01A on the OO-2), read
        // without a bus cycle. In relative mode only the movement counts, so the point goes as it is.
        const u = this.usbIo;
        x = Math.floor((x * ((m.peekIo(u + 0x17) | (m.peekIo(u + 0x18) << 8)) + 1)) / 640);
        y = Math.floor((y * ((m.peekIo(u + 0x19) | (m.peekIo(u + 0x1a) << 8)) + 1)) / 480);
      }
      m.usbMouseTo(x, y);
    }
    if (mouse.buttons !== undefined) m.usbMouseButtons(mouse.buttons);
    if (mouse.wheel) m.usbMouseWheel(mouse.wheel);
  }

  mouseAbsolute(): boolean {
    return !!this.m && (this.m.peekIo(this.usbIo + 0x10) & 1) === 1; // MCTRL
  }

  async readMemory(addr: number, length: number, space: "cpu" | "physical" | "io"): Promise<Uint8Array> {
    const m = this.machine;
    const cpu = this.wide ? (a: number) => m.peekLong(a & 0xffffff) : (a: number) => m.peek(a & 0xffff);
    const ioMask = this.ioMask;
    const read = space === "cpu" ? cpu : space === "io" ? (a: number) => m.peekIo(a & ioMask) : (a: number) => m.peekPhysical(a & 0xffffff); // A0-A23
    const out = new Uint8Array(length);
    for (let i = 0; i < length; ++i) out[i] = read(addr + i);
    return out;
  }

  async readCardMemory(addr: number, length: number): Promise<Uint8Array | null> {
    const m = this.machine;
    if (!m.vramSize()) return null;
    const out = new Uint8Array(length);
    for (let i = 0; i < length; ++i) out[i] = m.vramPeek((addr + i) & 0xffffff);
    return out;
  }

  /**
   * The OO-2's video card's text as the core reads it (its screenText()), for the page's tests: what the screen
   * shows, where COM1's text is the Terminal's. Reads only; "" before the machine opens or without that card.
   */
  screenText(): string {
    return this.m?.screenText() ?? "";
  }

  /**
   * The same text's cells, a character and its attribute each (the core's screenCells()), for the page's tests: the
   * columns and the rows, a byte each, then the cells a row at a time. Reads only; empty where screenText() is "".
   */
  screenCells(): Uint8Array {
    return stringToBytes(this.m?.screenCells() ?? "");
  }

  writeCardMemory(addr: number, bytes: Uint8Array): void {
    const m = this.m;
    if (!m) return;
    bytes.forEach((b, i) => m.vramPoke((addr + i) & 0xffffff, b));
  }

  /** Into ROM A's image 0 and set 0 through the core's loadCartridge (the Session keeps blocks 0-5 through power cycles). */
  async insertCartridge(cartridge: Cartridge | null): Promise<void> {
    const m = this.machine;
    const rom = cartridge ? bytesToString(cartridge.rom) : "";
    const chars = cartridge?.chars ? bytesToString(cartridge.chars) : "";
    const boot = cartridge?.diskBoot ? bytesToString(cartridge.diskBoot) : "";
    const sequencer = cartridge?.diskSequencer ? bytesToString(cartridge.diskSequencer) : "";
    if (!m.loadCartridge(rom, chars, boot, sequencer)) throw new Error(m.error());
    this.videoSeen = -1;
  }

  async insertDisk(drive: number, bytes: Uint8Array, name: string): Promise<DiskInfo> {
    const m = this.machine;
    if (!m.insertDisk(drive, bytesToString(bytes), name)) throw new Error(m.error());
    this.diskNames[drive & 1] = name;
    return (await this.readDiskInfo(drive))!;
  }

  ejectDisk(drive: number): void {
    this.m?.ejectDisk(drive);
    this.diskNames[drive & 1] = "";
  }

  async readDiskInfo(drive: number): Promise<DiskInfo | null> {
    const m = this.machine;
    const v = m.diskInfo(drive);
    if (v < 0) return null;
    const formats: DiskFormat[] = ["woz", "dsk", "po"];
    return {
      name: this.diskNames[drive & 1],
      format: formats[(v >> 4) & 3] ?? "woz",
      writeProtected: (v & 2) !== 0,
      changed: (v & 1) !== 0,
      writes: m.diskWrites(drive),
    };
  }

  async saveDisk(drive: number, format: DiskFormat): Promise<Uint8Array> {
    const m = this.machine;
    const s = m.saveDisk(drive, format);
    if (!s) throw new Error(m.error());
    return stringToBytes(s);
  }

  setWriteProtect(drive: number, on: boolean): void {
    this.m?.setWriteProtect(drive, on);
  }

  async insertSd(bytes: Uint8Array, name: string): Promise<SdInfo> {
    const m = this.machine;
    if (!m.insertSd(bytes, name)) throw new Error(m.error());
    this.sdName = name;
    return (await this.readSdInfo())!;
  }

  ejectSd(): void {
    this.m?.ejectSd();
    this.sdName = "";
  }

  async hasSd(): Promise<boolean> {
    return this.machine.sdStatus() >= 0;
  }

  async readSdInfo(): Promise<SdInfo | null> {
    const m = this.machine;
    const v = m.sdInfo();
    if (v < 0) return null;
    return { name: this.sdName, sectors: m.sdSectors(), writeProtected: (v & 2) !== 0, changed: (v & 1) !== 0 };
  }

  async saveSd(): Promise<Uint8Array> {
    const bytes = this.machine.sdSave();
    if (!bytes) throw new Error("no card in the slot");
    return bytes;
  }

  setSdWriteProtect(on: boolean): void {
    this.m?.setSdWriteProtect(on);
  }

  async readDisk2(): Promise<DiskStatus | null> {
    return this.readDiskStatus(this.machine);
  }

  async readClock(): Promise<ClockState | null> {
    const r = this.machine.rtc();
    if (!r.length) return null;
    const t = this.machine.timebase();
    const timebase = t.length ? { tbctl: t[0], ms: (t[1] | (t[2] << 8) | (t[3] << 16) | (t[4] << 24)) >>> 0, mss: t[5] | (t[6] << 8) } : undefined;
    const g = this.machine.random();
    const random = g.length ? { rngst: g[0], count: g[1] } : undefined;
    return { time: r.slice(0, 7), rtcctl: r[7], setPending: r[10] !== 0, rtcreg: r[8], rtcdata: r[9], chip: r.slice(16, 16 + 0x13), timebase, random };
  }

  async readSound(): Promise<SoundCpu | null> {
    const { has, state, ...c } = this.machine.soundCpu();
    if (!has) return null;
    const phases = ["attack", "decay/sustain", "release"] as const;
    const envelopes = [0, 1, 2, 3, 4, 5].map((i) => {
      const v = this.machine.soundVoice(Math.floor(i / 3), i % 3);
      return { level: v & 0xff, phase: phases[(v >> 8) & 3] ?? "release", held: !!(v & 0x400) };
    });
    const sids = this.machine.soundSids().slice();
    const { has: device, ...d } = this.machine.soundDevice();
    return { ...c, jammed: state === 2, envelopes, sids, ...(device ? { device: d } : {}) };
  }

  async playSid(bytes: Uint8Array, song = 0): Promise<SidTune> {
    const m = this.machine;
    if (!m.loadSid(bytesToString(bytes), song)) throw new Error(m.error());
    return this.tune();
  }

  async playSong(song: number): Promise<SidTune> {
    const m = this.machine;
    if (!m.sidSong(song)) throw new Error(m.error());
    return this.tune();
  }

  stopSid(): void {
    this.m?.stopSid();
  }

  private tune(): SidTune {
    const t = this.machine.sidInfo();
    return {
      name: t.name,
      author: t.author,
      released: t.released,
      songs: t.songs,
      song: t.song,
      rsid: t.rsid,
      clock: t.ntsc ? "NTSC" : "PAL",
      model: t.mos8580 ? "8580" : "6581",
      warnings: t.warnings ? t.warnings.split("\n") : [],
    };
  }

  async readApple(): Promise<AppleState | null> {
    const v = this.machine.appleSwitches();
    if (v < 0) return null;
    const on = (bit: number) => (v & (1 << bit)) !== 0;
    return {
      mode: this.machine.appleMode(),
      text: on(0),
      mixed: on(1),
      page2: on(2),
      hires: on(3),
      col80: on(4),
      store80: on(5),
      altchar: on(6),
      dhires: on(7),
      ramrd: on(8),
      ramwrt: on(9),
      altzp: on(10),
      intcxrom: on(11),
      slotc3rom: on(12),
      intc8rom: on(13),
      lcBank2: on(14),
      lcRead: on(15),
      lcWrite: on(16),
      ioudis: on(17),
      an: (v >>> 20) & 0x0f,
    };
  }

  async physical(cpuAddr: number): Promise<number> {
    return this.wide ? this.machine.physicalLong(cpuAddr & 0xffffff) : this.machine.physical(cpuAddr);
  }

  async resolve(text: string): Promise<number | null> {
    const addr = this.wide ? this.machine.resolveLong(text) : this.machine.resolve(text);
    return addr < 0 ? null : addr;
  }

  setLights(on: boolean): void {
    this.lightsOn = on;
    this.m?.setLights(on);
  }

  watchRegisters(on: boolean): void {
    this.regsOn = on;
  }

  watchVideo(on: boolean): void {
    this.videoOn = on;
    this.videoSeen = -1; // the next frame goes out, even if it is not new
  }

  listen(rate: number): void {
    this.audioRate = Math.max(0, Math.round(rate));
    this.m?.setAudioRate(this.audioRate);
  }

  setTrace(on: boolean, depth = 4096): void {
    this.m?.setTrace(on, depth);
  }

  async readTrace(max: number): Promise<TraceRow[]> {
    const w = this.machine.trace(max);
    const rows: TraceRow[] = [];
    const words = this.wide ? 5 : 4; // a 65C816's bank is a fifth word
    const fitted = this.wide && this.machine.cpu1Fitted();
    for (let i = 0; i < w.length; i += words) {
      const flags = w[i + 3] >>> 24;
      const row: TraceRow = {
        cycle: w[i] + w[i + 1] * 2 ** 32,
        physical: w[i + 2] & 0xffffff, // A0-A23
        cpu: w[i + 3] & 0xffff,
        data: (w[i + 3] >>> 16) & 0xff,
        module: w[i + 2] >>> 24,
        write: (flags & 1) !== 0,
        sync: (flags & 2) !== 0,
        vpb: (flags & 4) !== 0,
      };
      if (this.wide) row.bank = w[i + 4] & 0xff;
      if (fitted) row.cpuNo = flags & 0x40 ? 1 : 0; // the dual-816 card's CPU 1 (ooe-6502 issue 114)
      rows.push(row);
    }
    return rows;
  }

  onFrame(listener: (frame: FrameState) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  onFail(listener: (why: string) => void): () => void {
    this.failListeners.add(listener);
    return () => this.failListeners.delete(listener);
  }
}
