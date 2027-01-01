/**
 * The UI's only way to the machine (docs/MACHINE_PORT.md).
 *
 * Everything here is something the real board's ESP32 bridge can also do:
 * physical panel inputs, the Console card's registers over its SPI header,
 * the serial line, and reads that take no bus cycle. So the WebAssembly
 * emulator (WasmPort) and, later, a WebSocket to a native emulator or the
 * board itself are interchangeable; `caps` says what a backend cannot do
 * (the board cannot show A/X/Y, for one).
 *
 * Calls that only send are fire-and-forget; reads are async, because over
 * a socket they are. State arrives in a FrameState about once per
 * animation frame.
 *
 * Apple II mode needs the owner's Apple IIe ROM in ROM A's image 0
 * (insertCartridge; the name is older: it was the cartridge, ROM B, until
 * B5): the page never ships one. A backend writes it as the BIOS's flash
 * update would, and keeps it no further than its own memory.
 */

export interface PortCaps {
  /** CPU registers can be read (not on the real board). */
  registers: boolean;
  /** A ring of recent bus cycles can be read. */
  trace: boolean;
  /** CONT can step a single bus cycle (S BUS CYCLE); the emulator steps instructions. */
  busCycleStep: boolean;
  /** FrameState.video carries the video card's frames (watchVideo). */
  video: boolean;
  /** sendKey and sendMouse reach a USB card. */
  usb: boolean;
  /** setPower() works: the keyswitch. */
  power: boolean;
  /** insertCartridge() works: the owner's IIe ROM, for Apple II mode. */
  cartridge: boolean;
  /** insertDisk() and the rest work: the Disk II's drives. */
  disk: boolean;
  /** listen() works: FrameState.audio carries the sound card's sound (the real card plays through its own jacks). */
  audio: boolean;
  /** playSid() works: a .sid tune straight onto the sound card. */
  sid: boolean;
  /** insertSd() and the rest work: the SD card's slot. */
  sd: boolean;
  /** setJoystick() reaches the serial card's two joystick ports. Known once connect() resolves (the machine file says). */
  joysticks: boolean;
  /** setPad() reaches the USB card's four gamepads (the OO-2's). Known once connect() resolves. */
  pads: boolean;
}

/** A .sid tune on the sound card (playSid). */
export interface SidTune {
  name: string;
  author: string;
  released: string;
  songs: number;
  /** The one playing, 1-based. */
  song: number;
  /** An RSID: written for a whole C64, which the card is not. */
  rsid: boolean;
  clock: "PAL" | "NTSC";
  model: "6581" | "8580";
  /** What the card can't give it (a third SID, a VIC-II...). */
  warnings: string[];
}

/** The owner's Apple IIe ROM for ROM A's image 0 and set 0, and the Disk II card's PROMs (insertCartridge). */
export interface Cartridge {
  /** 16 KB, as it sits at $C000-$FFFF. */
  rom: Uint8Array;
  /** The IIe's character ROM, 4 or 8 KB; null: the BIOS makes one from the VGA font. */
  chars: Uint8Array | null;
  /** The Disk II card's 16-sector boot ROM (341-0027), 256 bytes; null: slot 6 is empty. */
  diskBoot: Uint8Array | null;
  /** Its sequencer PROM (341-0028), 256 bytes; null: the card reads nothing. */
  diskSequencer: Uint8Array | null;
}

export type DiskFormat = "woz" | "dsk" | "po";

/** A disk in a drive. */
export interface DiskInfo {
  /** The file it came from. */
  name: string;
  /** How it was loaded: bits ("woz"), or sectors in DOS ("dsk") or ProDOS ("po") order. */
  format: DiskFormat;
  writeProtected: boolean;
  /** Written to since it went in (or was last saved). */
  changed: boolean;
  /** Counts writes ever: a copy kept elsewhere is behind when this has moved on. */
  writes: number;
}

/** The card in the SD slot (readSdInfo). */
export interface SdInfo {
  /** The file it came from. */
  name: string;
  /** 512-byte sectors. */
  sectors: number;
  writeProtected: boolean;
  /** Written to since it went in (or was last saved). */
  changed: boolean;
}

/** The SD card as it is (FrameState.sd). */
export interface SdStatus {
  /** A card is in the slot. */
  present: boolean;
  /** A command was under way during the frame: the card's light. */
  busy: boolean;
  /** The card has been written to since it went in or was last saved. */
  changed: boolean;
}

/** The sound card's own 6510 as it is (readSound). */
export interface SoundCpu {
  pc: number;
  a: number;
  x: number;
  y: number;
  s: number;
  p: number;
  /** Jammed: a $x2 opcode stopped it, until CTRL RESET. */
  jammed: boolean;
  /** SID clocks it has run. */
  cycles: number;
  /** The 6510's port: DDR ($00) and data ($01). */
  ddr: number;
  port: number;
  /** CIA 1's timer A: counter, latch, running. */
  timer: number;
  latch: number;
  timerOn: boolean;
  /** The card's frame: $DE03 FRAME (bit 0 latched), $DE04 FRAMEEN (bit 0 interrupt, bit 1 raster line shown), the line. */
  frame: number;
  frameEn: number;
  raster: number;
  /** Each voice's envelope, SID A's three then SID B's. */
  envelopes: Envelope[];
  /** Both SIDs' 25 registers as last written, A's then B's (the firmware's shadows: the SIDs aren't on the bus). */
  sids?: Uint8Array;
  /** The card's firmware (the card as a device); absent without the card. */
  device?: SoundDevice;
}

/** The sound card's firmware as a debugger sees it (readSound). */
export interface SoundDevice {
  /** TUNE_STATUS's state, MUSIC_STATUS's, and each stream's (STREAM_STATUS's). */
  tune: number;
  music: number;
  stream0: number;
  stream1: number;
  /** The store, bytes: free and in all. */
  storeFree: number;
  store: number;
  boot: boolean;
  beep: boolean;
  /** A letter a voice, the SIDs' six then the ES5503's sixteen: "." free, "E" an effect's, "M" music's. */
  voices: string;
  /** Music's notes waiting. */
  notes: number;
  /** The flash's image running: 0 A, 1 B. */
  image: number;
}

/** A SID voice's envelope: its level, and where in ADSR it is. */
export interface Envelope {
  level: number;
  phase: "attack" | "decay/sustain" | "release";
  /** At 0 after a release, until the next attack. */
  held: boolean;
}

/** The north bridge's real-time clock, its DS3231 behind it (readClock). */
export interface ClockState {
  /** SEC-YEAR as the bridge last read them: the DS3231's $00-$06, in BCD. */
  time: Uint8Array;
  rtcctl: number;
  /** A SET queued in the bridge (SET reads 0; BUSY doesn't say which transaction it waits on). */
  setPending: boolean;
  rtcreg: number;
  rtcdata: number;
  /** The DS3231's own registers, $00-$12. */
  chip: Uint8Array;
  /** The north bridge's timebase (none without a bridge): TBCTL, the millisecond counter and MSS, read with no latch. */
  timebase?: TimebaseState;
  /** The random source, on a revision 3 bridge: RNGST and the bytes in its pool. */
  random?: { rngst: number; count: number };
}

/** North bridge revision 3's timebase (ClockState.timebase). */
export interface TimebaseState {
  tbctl: number;
  /** MS0-MS3: milliseconds since the hard reset. */
  ms: number;
  /** Milliseconds into the DS3231's second, 0-999. */
  mss: number;
}

/** The Disk II card as it is (FrameState.disk, readDisk2). */
export interface DiskStatus {
  motor: boolean;
  /** The motor on, or running on its second after. */
  spinning: boolean;
  /** 0 or 1. */
  drive: number;
  q6: boolean;
  q7: boolean;
  data: number;
  /** The stepper's magnets, bit n phase n. */
  phases: number;
  /** Each drive's head, in quarter tracks (0-159). */
  quarterTracks: [number, number];
}

/** Apple II mode's soft switches (hw/design.md, "Apple II Mode"), and whether the mode is on. */
export interface AppleState {
  /** The north bridge's MODE: the Apple's map and clock. */
  mode: boolean;
  text: boolean;
  mixed: boolean;
  page2: boolean;
  hires: boolean;
  col80: boolean;
  store80: boolean;
  altchar: boolean;
  /** AN3 off: with 80COL, the double modes. */
  dhires: boolean;
  ramrd: boolean;
  ramwrt: boolean;
  altzp: boolean;
  intcxrom: boolean;
  slotc3rom: boolean;
  intc8rom: boolean;
  /** The language card: $D000 bank 2, reads RAM, writes RAM. */
  lcBank2: boolean;
  lcRead: boolean;
  lcWrite: boolean;
  ioudis: boolean;
  /** AN0-AN3, bit n. */
  an: number;
}

export interface Registers {
  pc: number;
  a: number;
  x: number;
  y: number;
  s: number;
  p: number;
}

/** A 65C816's registers (the OO-2's): C is A and B, PBR and DBR the bank registers, D the direct page, E emulation. */
export interface Registers816 {
  pc: number;
  /** The program bank: the CPU's address is PBR:PC. */
  pbr: number;
  c: number;
  x: number;
  y: number;
  s: number;
  d: number;
  dbr: number;
  p: number;
  e: boolean;
}

/** Lamp brightness, 0 to 1: the share of bus cycles each line was high, or 0/1 while halted. */
export interface Lights {
  /** A0-A19, index = bit; A0-A23 on the OO-2. */
  addr: Float32Array;
  /** D0-D7, index = bit. */
  data: Float32Array;
  sync: number;
  rwb: number;
  vpb: number;
  rdy: number;
  /** The OO-2's TOPRAM lamp: the share of cycles for the RAM under the top megabyte (/TOPRAM low); absent on the OO-1. */
  topram?: number;
}

export interface TraceRow {
  cycle: number;
  /** A0-A23: the flash at $F00000, the aperture at $E00000. */
  physical: number;
  /** The CPU's address: A0-A15 (with `bank`, a 65C816's 24). */
  cpu: number;
  /** A 65C816's bank byte, A16-A23 of the CPU's address; absent on a 6502. */
  bank?: number;
  data: number;
  /** PS0-PS3, 0-15 (memory cycles carry the master's: D for the CPU), or 255 for none. */
  module: number;
  write: boolean;
  sync: boolean;
  vpb: boolean;
  /** The dual-816 card's CPU that made the cycle, 0 or 1: only with CPU 1 fitted (ooe-6502 issue 114); absent otherwise. */
  cpuNo?: number;
}

/** CPU 1 as a frame finds it (FrameState.cpu1): the dual-816 card's second CPU, when it is fitted. */
export interface Cpu1State {
  /** Out of reset: RUN1 set and its reset made. */
  started: boolean;
  /** Running, in WAI, stopped (STP), or held in reset (RUN1 clear). */
  state: "running" | "waiting" | "stopped" | "held";
  /** Its own cycle count. */
  cycles: number;
  /** Its registers: only while watchRegisters(true). */
  regs816: Registers816 | null;
}

/**
 * Whether the video card shows anything (hw/design.md, "Video registers"):
 * CTRL, and SPLASH, the boot splash its own ROM puts up whatever CTRL says.
 */
export interface VideoRegs {
  ctrl: number;
  splash: number;
}

/** The video card's last finished frame: VGA 640x480, R G B A per pixel, row by row. */
export interface VideoFrame {
  width: number;
  height: number;
  /** Frames the card has finished since power on; this is that one. */
  frames: number;
  pixels: Uint8ClampedArray;
}

export interface MouseInput {
  x?: number;
  y?: number;
  buttons?: number;
  wheel?: number;
}

export type StopReason = "budget" | "halted" | "stopped";

export interface FrameState {
  /** Bus cycles since power on. */
  cycles: number;
  powered: boolean;
  /** The Console card holds the CPU (HALT switch, CTRL, a breakpoint). */
  halted: boolean;
  /** The CPU executed STP. */
  stopped: boolean;
  /** /IRQ is asserted by some device (the panel's IRQ lamp). */
  irq: boolean;
  /** Emulated speed over the last second or so of wall time, in Hz: below the clock if the host can't keep up; 0 while not running. */
  hz: number;
  /** The clock the machine's mode fixes (Apple II mode's 1,020,484 Hz), which setClock() cannot change; 0: none. */
  fixedHz: number;
  /** In Apple II mode (the panel's AMODE lamp). */
  apple: boolean;
  /** The sound card's 6510 runs (a tune plays); false without the card. */
  soundRunning: boolean;
  /** Key changes the USB card holds back, not yet typed (a paste at the keyboard's pace); 0 without the card. */
  keysQueued: number;
  /** The Disk II card, if the machine has one (the drive light). */
  disk: DiskStatus | null;
  /** The SD card, if the machine has one (its light). */
  sd: SdStatus | null;
  /** The video card's registers, if the machine has one: what it is showing. */
  videoCard: VideoRegs | null;
  /** What the machine sent on its serial line since the last frame. */
  serialOut: Uint8Array;
  /** Only while setLights(true). */
  lights: Lights | null;
  /** Only while watchRegisters(true) and caps.registers. */
  regs: Registers | null;
  /** The same on a 65C816 machine (the OO-2), where `regs` is a 6502's set at its defaults; absent or null elsewhere. */
  regs816?: Registers816 | null;
  /** The dual-816 card's CPU 1, while it is fitted (setCpu1(true) and a machine file with its line); absent or null otherwise. */
  cpu1?: Cpu1State | null;
  /**
   * Only while watchVideo(true), with a video card, and only when it has
   * finished a frame since the last FrameState: draw it, keep it if needed.
   */
  video: VideoFrame | null;
  /**
   * Only while listen(rate), with a sound card: the samples it made since
   * the last frame, at that rate, left and right interleaved (SID A, SID B),
   * -1 to 1. Yours to keep or transfer.
   */
  audio: Float32Array | null;
}

/** setJoystick()'s bits, 1 = pressed (the port's lines read 0 for these: hw/design.md, "The VIA and the joystick ports"). */
export const STICK = { UP: 0x01, DOWN: 0x02, LEFT: 0x04, RIGHT: 0x08, FIRE: 0x10 } as const;

/** setPad()'s bits, 1 = pressed: the OO-2's USB card's PAD0-PAD3 (oo-2's hw/design.md, "The gamepads"). */
export const PAD = {
  UP: 0x001, DOWN: 0x002, LEFT: 0x004, RIGHT: 0x008, A: 0x010, B: 0x020, X: 0x040, Y: 0x080, L: 0x100, R: 0x200, SELECT: 0x400, START: 0x800,
} as const;

export type PanelKey = "load" | "exam" | "dep" | "cont" | "start";

/** A clock as the toolbar and the status strip write it: "8.18 MHz". */
export const mhz = (hz: number): string => `${(hz / 1e6).toFixed(2)} MHz`;
/** A speed in Hz, the machine's own ("native"), or as fast as the host can ("max"). */
export type Clock = number | "native" | "max";
/** The Apple II's clock, ~1.02 MHz: Apple II mode fixes it. */
export const APPLE_HZ = 1_020_484;
/**
 * The speeds the toolbar offers until connect() says the machine's (its file's `speeds` line, the core's speeds()),
 * and what a machine file without the line offers: ~1.02 MHz (the Apple II's), the machine's own ("native": its
 * file's `clock cpu` line, which connect() reports as `hz`) and Max (the owner, 2026-12-07: 1.79 and 3.58 MHz gone).
 */
export const DEFAULT_SPEEDS: readonly Clock[] = [APPLE_HZ, "native", "max"];

/** Console card register offsets (hw/design.md, "Console registers"). */
export const CARD = {
  SWR: 0x00,
  PANEL: 0x03,
  KEYS: 0x04,
  DISPLAY: 0x05,
  CTRL: 0x06,
  BPADDR: 0x08,
  BPCTRL: 0x0b,
  STATUS: 0x0c,
  LADDR: 0x10,
  LDATA: 0x13,
  LSTAT: 0x14,
  PADDR: 0x15,
  IEN: 0x18,
  ISR: 0x19,
  ID: 0x7f,
} as const;

export interface MachinePort {
  readonly caps: PortCaps;

  /**
   * Open the machine and start running. Rejects with a readable reason. `bios`: its version, if its ROM says ("0.13");
   * `hz`: the machine's own CPU clock in whole Hz, native mode's (what setClock("native") runs at); `speeds`: the
   * speeds the toolbar offers, in the machine's order (DEFAULT_SPEEDS unless its file says), "native" always among them.
   */
  connect(): Promise<{ machine: string; bios?: string; hz: number; speeds: Clock[]; cpu1Socket?: boolean }>;
  /**
   * The dual-816 card's CPU 1 switch (ooe-6502 issue 114): on, the next power on fits the machine file's CPU 1 line, if
   * it has one (connect()'s `cpu1Socket`); off, the default, the socket is empty. Set before connect(), it is the
   * first power on's.
   */
  setCpu1(on: boolean): void;
  /**
   * The debugger's step of CPU `cpu` (0 or 1) while the panel is halted: CONT's one instruction at a time until that CPU
   * has made one, the other running what the two CPUs' rule gives it meanwhile. A CPU that can't run, or a machine with
   * one CPU, gets CONT's one instruction.
   */
  stepCpu(cpu: number): void;
  /**
   * The emulator's own fetch breakpoint (ooe-6502 issue 127, as the Mac app's): one at a 24-bit PBR:PC, asked before each
   * instruction of either CPU; a match halts the Console card there as its own compare would (STATUS's hit, LADDR,
   * LDATA, LSTAT). On the dual-816 card's north bridge with MONSEL 0 (after a reset, as on the real card) the CPU card's
   * RAM and flash cycles never reach the backplane, so the card's compare can't see such a fetch. The OO-2's alone:
   * nothing on the OO-1's. clearBreakpoints() disarms every one.
   */
  addBreakpoint(addr: number): void;
  clearBreakpoints(): void;
  /** Stop the frame loop and let go of the backend. */
  close(): void;

  setClock(clock: Clock): void;
  /** The keyswitch: off stops everything; on is a cold start (RAM forgets). */
  setPower(on: boolean): void;

  /** The 20 switch-register switches. */
  setSwitches(swr: number): void;
  /** HALT/ENABLE (true = HALT) and S INST/S BUS CYCLE (true = bus cycle). */
  setPanel(panel: { halt: boolean; busCycle: boolean }): void;
  /** The keyswitch at LOCK. */
  setLock(locked: boolean): void;
  press(key: PanelKey): void;

  /** The card's SPI header. */
  cardRead(offset: number): Promise<number>;
  cardWrite(offset: number, value: number): void;

  /** Bytes to the machine's serial line, each offered until taken. */
  sendSerial(bytes: Uint8Array): void;
  /** A break on the serial line, after the bytes sent before it (a terminal's Send Break: OODOS 2.14's Break on COM1). */
  sendSerialBreak(): void;
  /** The USB keyboard: a HID usage code (hw/design.md, "USB card registers") pressed or released. */
  sendKey(usage: number, down: boolean): void;
  /** Stop typing what sendKey queued (a paste): it is dropped, and every key let go. */
  stopTyping(): void;
  /**
   * The USB card's own Caps Lock: on from power-up on the OO-1's card and the OO-2's before firmware 1.2, off on
   * firmware 1.2 (kits oo2/0.14 to 0.17), which keeps none; false without a card. The keyboard sends a letter with Shift when
   * the host's character's case differs from it, so the host's character comes out.
   */
  usbCapsLock(): boolean;
  /**
   * The USB mouse: a position on the 640x480 picture, buttons (bit 0 left, 1 right, 2 middle), wheel steps. In
   * absolute mode the position is scaled to the card's limits (MAXX, MAXY), so the program's pointer is under the
   * host's whatever space it set: OOUI's 320x240 is half the picture's.
   */
  sendMouse(mouse: MouseInput): void;
  /** The USB mouse is in absolute mode (MCTRL bit 0): a program draws its pointer from it. */
  mouseAbsolute(): boolean;

  /**
   * A digital joystick on the serial card's VIA (0: joystick 1, PA0-PA4; 1:
   * joystick 2, PB0-PB4): what is pressed now, STICK bits. It stays so,
   * through power cycles too, until the next call, as a stick on the desk.
   */
  setJoystick(stick: number, pressed: number): void;
  /**
   * One of the USB card's gamepads, 0-3: what is pressed now, PAD bits. The first call plugs it in by that number. It
   * stays so, through power cycles too, until the next call or unplugPad().
   */
  setPad(pad: number, pressed: number): void;
  unplugPad(pad: number): void;

  /**
   * Memory without bus cycles: CPU addresses (through the windows), physical,
   * or "io": the cards' registers at the CPU addresses the native map gives
   * them ($C000-$CFFF), in Apple II mode too, where the CPU sees the Apple's.
   */
  readMemory(addr: number, length: number, space: "cpu" | "physical" | "io"): Promise<Uint8Array>;
  /**
   * The video card's own memory (hw/video-rev2.md), the debugger's
   * `vram`: `length` bytes from a 24-bit card address, with no bus cycle and
   * the card's port untouched; $FF past what is fitted. null without one
   * (no video card).
   */
  readCardMemory(addr: number, length: number): Promise<Uint8Array | null>;
  /** Bytes into card memory there, as readCardMemory() reads it; past what is fitted they are dropped. */
  writeCardMemory(addr: number, bytes: Uint8Array): void;
  /**
   * What A0-A23 carry for a CPU address now: the CPU card's view (the flash at $F00000; WINnH's A20-A23; bank 8 at
   * the aperture, $E00000, while the north bridge's MAP has AP8 set). On a 65C816 machine the address is 24 bits
   * (the core's physicalLong).
   */
  physical(cpuAddr: number): Promise<number>;
  /**
   * A label or hex ("C800", "$C800") to a CPU address; null if neither. On a 65C816 machine, 24 bits: "FF04B5",
   * "$FF04B5", "FF:4B5" or a label (the core's resolveLong).
   */
  resolve(text: string): Promise<number | null>;

  /**
   * Write the owner's IIe ROM into ROM A's image 0 and its character ROM
   * into set 0, or take them out (null: both erased), as with the power
   * off: the machine starts afresh. Images and sets 1-3 stay as they are,
   * and ROM A's blocks 0-5 keep what they hold through power cycles, as
   * flash does, until the page goes. Image 0 and set 0 are erased and
   * written only when the ROM's or the characters' bytes differ from the
   * ones last written this way: the Disk II PROMs alone changed, or the
   * same bytes again, keeps what they hold (a program's flash update's
   * too). Rejects with a readable reason if it does not fit; the old
   * cartridge and the flash stay.
   */
  insertCartridge(cartridge: Cartridge | null): Promise<void>;
  /** The Apple's soft switches; null on a machine without the backplane's north bridge. */
  readApple(): Promise<AppleState | null>;

  /**
   * A disk image's bytes into drive 0 or 1 (.woz, .dsk, .do or .po; told
   * apart by contents, the name only breaking a tie). Rejects with a
   * readable reason. The disk stays in through power cycles, as a real one.
   */
  insertDisk(drive: number, bytes: Uint8Array, name: string): Promise<DiskInfo>;
  ejectDisk(drive: number): void;
  readDiskInfo(drive: number): Promise<DiskInfo | null>;
  /** The disk as a file. A sector format rejects a disk that no longer reads as 16 plain sectors a track. */
  saveDisk(drive: number, format: DiskFormat): Promise<Uint8Array>;
  setWriteProtect(drive: number, on: boolean): void;
  /** The Disk II card as it is; null without one. */
  readDisk2(): Promise<DiskStatus | null>;
  /**
   * A card image's bytes (whole 512-byte sectors: a raw card, or FAT as a PC
   * formats it) into the SD slot, held in the page. Rejects with a readable
   * reason. The card stays in through power cycles, as a real one.
   */
  insertSd(bytes: Uint8Array, name: string): Promise<SdInfo>;
  ejectSd(): void;
  readSdInfo(): Promise<SdInfo | null>;
  /** Whether the machine has the SD card's slot, asked whether it is on or off (a frame says only while it runs). */
  hasSd(): Promise<boolean>;
  /** The card as a file, with the machine's writes; it counts as saved (changed goes false). */
  saveSd(): Promise<Uint8Array>;
  /** The card's write-protect switch. */
  setSdWriteProtect(on: boolean): void;
  /** The real-time clock; null without the backplane's north bridge. */
  readClock(): Promise<ClockState | null>;
  /** The sound card's 6510; null without the card. Its registers are readMemory(0xC500, 0x80, "io"). */
  readSound(): Promise<SoundCpu | null>;
  /**
   * A .sid file's song (default: its own start song) onto the sound card,
   * started as a host program would (hw/design.md, ".sid playback"), with
   * the chips' model the tune asks for. Rejects with a readable reason; a
   * tune already playing then plays on.
   */
  playSid(bytes: Uint8Array, song?: number): Promise<SidTune>;
  /** Another song of the tune playing. */
  playSong(song: number): Promise<SidTune>;
  /** Stop the tune and forget it. */
  stopSid(): void;

  setLights(on: boolean): void;
  watchRegisters(on: boolean): void;
  /** Send the video card's frames (FrameState.video); off, they cost nothing. */
  watchVideo(on: boolean): void;
  /** Send the sound card's sound at `rate` samples a second (FrameState.audio); 0 stops it, and costs nothing. */
  listen(rate: number): void;
  setTrace(on: boolean, depth?: number): void;
  /** Up to `max` of the newest cycles, oldest first. */
  readTrace(max: number): Promise<TraceRow[]>;

  /** Called about once per animation frame. @returns unsubscribe */
  onFrame(listener: (frame: FrameState) => void): () => void;
  /** The backend died (the core threw): no more frames come. @returns unsubscribe */
  onFail(listener: (why: string) => void): () => void;
}
