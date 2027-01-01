/**
 * A scripted MachinePort for UI tests: it records every call and sends the
 * frames a test gives it. No machine behind it.
 */

import type {
  AppleState,
  ClockState,
  Cartridge,
  Clock,
  DiskFormat,
  DiskInfo,
  DiskStatus,
  FrameState,
  MachinePort,
  MouseInput,
  PanelKey,
  PortCaps,
  SdInfo,
  SidTune,
  SoundCpu,
  TraceRow,
} from "./machine-port";
import { DEFAULT_SPEEDS } from "./machine-port";

export type FakeCall = [name: string, ...args: unknown[]];

export class FakePort implements MachinePort {
  readonly caps: PortCaps;
  readonly calls: FakeCall[] = [];
  /** What cardRead() returns, by offset. */
  readonly card = new Map<number, number>();
  /** What readMemory() returns, by address. */
  readonly memory = new Map<number, number>();
  /** What readMemory(..., "io") returns where set (else `memory`): the cards, whatever the CPU sees. */
  readonly io = new Map<number, number>();
  /** The video card's memory (readCardMemory), by card address; null: no such card. */
  cardMemory: Map<number, number> | null = null;
  labels = new Map<string, number>();
  /** A 65C816 machine's (the OO-2's): physical() and resolve() take 24-bit addresses, and physical() changes none. */
  wide = false;
  traceRows: TraceRow[] = [];
  /** What readApple() returns. */
  apple: AppleState | null = null;
  /** insertCartridge() rejects with this, if set. */
  cartridgeError: string | null = null;
  /** The drives: what readDiskInfo() returns, and insertDisk() sets. */
  readonly disks: (DiskInfo | null)[] = [null, null];
  /** insertDisk() and saveDisk() reject with this, if set. */
  diskError: string | null = null;
  /** What saveDisk() returns. */
  saved = new Uint8Array([1, 2, 3]);
  /** The SD slot: what readSdInfo() returns, and insertSd() sets. */
  sdCard: SdInfo | null = null;
  /** What hasSd() answers. */
  sdSlot = false;
  /** insertSd() rejects with this, if set. */
  sdError: string | null = null;
  /** What saveSd() returns. */
  sdSaved = new Uint8Array([4, 5, 6]);
  /** What readDisk2() returns. */
  disk2: DiskStatus | null = null;
  /** What playSid() and playSong() return (the song set to the one asked for), or reject with, if a string. */
  tune: SidTune | string = { name: "Fake Tune", author: "Nobody", released: "2026", songs: 3, song: 1, rsid: false, clock: "PAL", model: "8580", warnings: [] };
  /** What readSound() returns. */
  sound: SoundCpu | null = null;
  /** What readClock() returns. */
  clock: ClockState | null = null;
  private readonly listeners = new Set<(frame: FrameState) => void>();

  constructor(caps: Partial<PortCaps> = {}) {
    this.caps = { registers: true, trace: true, busCycleStep: false, video: false, usb: false, power: true, cartridge: true, disk: true, audio: false, sid: false, sd: true, joysticks: true, pads: false, ...caps };
  }

  /** Send a frame to the listeners; unset fields take idle defaults. */
  emit(frame: Partial<FrameState> = {}): void {
    const full: FrameState = {
      cycles: 0,
      powered: true,
      halted: false,
      stopped: false,
      irq: false,
      hz: 0,
      serialOut: new Uint8Array(0),
      lights: null,
      regs: null,
      fixedHz: 0,
      apple: false,
      disk: null,
      sd: null,
      videoCard: null,
      video: null,
      audio: null,
      soundRunning: false,
      keysQueued: 0,
      ...frame,
    };
    for (const listener of this.listeners) listener(full);
  }

  callsTo(name: string): unknown[][] {
    return this.calls.filter((c) => c[0] === name).map((c) => c.slice(1));
  }

  /** The fake machine's own CPU clock (its file's `clock cpu`, as connect() reports a real one's). */
  nativeHz = 1_000_000;
  /** The speeds it offers (its file's `speeds` line, as connect() reports a real one's): the default unless set. */
  speeds: Clock[] = [...DEFAULT_SPEEDS];

  async connect(): Promise<{ machine: string; hz: number; speeds: Clock[] }> {
    this.calls.push(["connect"]);
    return { machine: "fake.machine", hz: this.nativeHz, speeds: [...this.speeds] };
  }
  close(): void {
    this.calls.push(["close"]);
  }
  setClock(clock: Clock): void {
    this.calls.push(["setClock", clock]);
  }
  setPower(on: boolean): void {
    this.calls.push(["setPower", on]);
  }
  setCpu1(on: boolean): void {
    this.calls.push(["setCpu1", on]);
  }
  stepCpu(cpu: number): void {
    this.calls.push(["stepCpu", cpu]);
  }
  addBreakpoint(addr: number): void {
    this.calls.push(["addBreakpoint", addr]);
  }
  clearBreakpoints(): void {
    this.calls.push(["clearBreakpoints"]);
  }
  setSwitches(swr: number): void {
    this.calls.push(["setSwitches", swr]);
  }
  setPanel(panel: { halt: boolean; busCycle: boolean }): void {
    this.calls.push(["setPanel", { ...panel }]);
  }
  setLock(locked: boolean): void {
    this.calls.push(["setLock", locked]);
  }
  press(key: PanelKey): void {
    this.calls.push(["press", key]);
  }
  async cardRead(offset: number): Promise<number> {
    return this.card.get(offset) ?? 0xff;
  }
  cardWrite(offset: number, value: number): void {
    this.calls.push(["cardWrite", offset, value]);
    this.card.set(offset, value);
  }
  sendSerial(bytes: Uint8Array): void {
    this.calls.push(["sendSerial", Array.from(bytes)]);
  }

  sendSerialBreak(): void {
    this.calls.push(["sendSerialBreak"]);
  }
  async insertCartridge(cartridge: Cartridge | null): Promise<void> {
    this.calls.push(["insertCartridge", cartridge]);
    if (this.cartridgeError) throw new Error(this.cartridgeError);
  }
  async readApple(): Promise<AppleState | null> {
    return this.apple;
  }
  async insertDisk(drive: number, bytes: Uint8Array, name: string): Promise<DiskInfo> {
    this.calls.push(["insertDisk", drive, bytes, name]);
    if (this.diskError) throw new Error(this.diskError);
    const format: DiskFormat = /\.woz$/i.test(name) ? "woz" : /\.po$/i.test(name) ? "po" : "dsk";
    return (this.disks[drive] = { name, format, writeProtected: false, changed: false, writes: 0 });
  }
  ejectDisk(drive: number): void {
    this.calls.push(["ejectDisk", drive]);
    this.disks[drive] = null;
  }
  async readDiskInfo(drive: number): Promise<DiskInfo | null> {
    return this.disks[drive] ? { ...this.disks[drive]! } : null;
  }
  async saveDisk(drive: number, format: DiskFormat): Promise<Uint8Array> {
    this.calls.push(["saveDisk", drive, format]);
    if (this.diskError) throw new Error(this.diskError);
    return this.saved;
  }
  async insertSd(bytes: Uint8Array, name: string): Promise<SdInfo> {
    this.calls.push(["insertSd", bytes, name]);
    if (this.sdError) throw new Error(this.sdError);
    return (this.sdCard = { name, sectors: Math.floor(bytes.length / 512), writeProtected: false, changed: false });
  }
  ejectSd(): void {
    this.calls.push(["ejectSd"]);
    this.sdCard = null;
  }
  async hasSd(): Promise<boolean> {
    return this.sdSlot;
  }
  async readSdInfo(): Promise<SdInfo | null> {
    return this.sdCard ? { ...this.sdCard } : null;
  }
  async saveSd(): Promise<Uint8Array> {
    this.calls.push(["saveSd"]);
    if (!this.sdCard) throw new Error("no card in the slot");
    this.sdCard.changed = false;
    return this.sdSaved;
  }
  setSdWriteProtect(on: boolean): void {
    this.calls.push(["setSdWriteProtect", on]);
    if (this.sdCard) this.sdCard.writeProtected = on;
  }
  async readDisk2(): Promise<DiskStatus | null> {
    return this.disk2;
  }
  async playSid(bytes: Uint8Array, song = 0): Promise<SidTune> {
    this.calls.push(["playSid", bytes.length, song]);
    if (typeof this.tune === "string") throw new Error(this.tune);
    return { ...this.tune, song: song || 1 };
  }
  async playSong(song: number): Promise<SidTune> {
    this.calls.push(["playSong", song]);
    if (typeof this.tune === "string") throw new Error(this.tune);
    return { ...this.tune, song };
  }
  stopSid(): void {
    this.calls.push(["stopSid"]);
  }
  async readSound(): Promise<SoundCpu | null> {
    return this.sound;
  }
  async readClock(): Promise<ClockState | null> {
    return this.clock;
  }
  setWriteProtect(drive: number, on: boolean): void {
    this.calls.push(["setWriteProtect", drive, on]);
    if (this.disks[drive]) this.disks[drive]!.writeProtected = on;
  }
  async readMemory(addr: number, length: number, space: "cpu" | "physical" | "io" = "cpu"): Promise<Uint8Array> {
    return Uint8Array.from({ length }, (_, i) => (space === "io" ? this.io.get(addr + i) : undefined) ?? this.memory.get(addr + i) ?? 0);
  }
  async readCardMemory(addr: number, length: number): Promise<Uint8Array | null> {
    const mem = this.cardMemory;
    if (!mem) return null;
    return Uint8Array.from({ length }, (_, i) => ((addr + i) & 0xffffff) >= 0x200000 ? 0xff : mem.get((addr + i) & 0xffffff) ?? 0);
  }
  writeCardMemory(addr: number, bytes: Uint8Array): void {
    this.calls.push(["writeCardMemory", addr, Array.from(bytes)]);
    bytes.forEach((b, i) => {
      const at = (addr + i) & 0xffffff;
      if (at < 0x200000) this.cardMemory?.set(at, b);
    });
  }
  async physical(cpuAddr: number): Promise<number> {
    if (this.wide) return cpuAddr & 0xffffff;
    return cpuAddr >= 0xc800 ? 0xf0000 | cpuAddr : cpuAddr;
  }
  async resolve(text: string): Promise<number | null> {
    if (this.labels.has(text) && !text.startsWith("$")) return this.labels.get(text)!;
    if (this.wide) {
      const b = /^\$?([0-9a-f]{1,2}):([0-9a-f]{1,4})$/i.exec(text);
      if (b) return (parseInt(b[1], 16) << 16) | parseInt(b[2], 16);
    }
    const m = (this.wide ? /^\$?([0-9a-f]{1,6})$/i : /^\$?([0-9a-f]{1,4})$/i).exec(text);
    return m ? parseInt(m[1], 16) : null;
  }
  setLights(on: boolean): void {
    this.calls.push(["setLights", on]);
  }
  stopTyping(): void {
    this.calls.push(["stopTyping"]);
  }
  sendKey(usage: number, down: boolean): void {
    this.calls.push(["sendKey", usage, down]);
  }
  /** The card's own Caps Lock, as a test sets it. */
  cardCaps = false;
  usbCapsLock(): boolean {
    return this.cardCaps;
  }
  sendMouse(mouse: MouseInput): void {
    this.calls.push(["sendMouse", mouse]);
  }
  mouseAbsolute(): boolean {
    return false;
  }
  setJoystick(stick: number, pressed: number): void {
    this.calls.push(["setJoystick", stick, pressed]);
  }
  setPad(pad: number, pressed: number): void {
    this.calls.push(["setPad", pad, pressed]);
  }
  unplugPad(pad: number): void {
    this.calls.push(["unplugPad", pad]);
  }
  listen(rate: number): void {
    this.calls.push(["listen", rate]);
  }

  watchVideo(on: boolean): void {
    this.calls.push(["watchVideo", on]);
  }

  watchRegisters(on: boolean): void {
    this.calls.push(["watchRegisters", on]);
  }
  setTrace(on: boolean, depth?: number): void {
    this.calls.push(["setTrace", on, depth]);
  }
  async readTrace(max: number): Promise<TraceRow[]> {
    return this.traceRows.slice(-max);
  }
  onFrame(listener: (frame: FrameState) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }
  private readonly failListeners = new Set<(why: string) => void>();
  onFail(listener: (why: string) => void): () => void {
    this.failListeners.add(listener);
    return () => this.failListeners.delete(listener);
  }
  /** The backend dies. */
  fail(why: string): void {
    for (const listener of this.failListeners) listener(why);
  }
}
