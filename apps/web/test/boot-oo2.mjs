// The OO-2's WebAssembly build, headless under node, as the browser will use it (the OO-1's calls are vitest's, in
// ui/src/port/wasm-port.test.ts): boot
// the embedded kit's BIOS in one-frame budgets to its banner and the monitor's `*` on COM1, with no card in the
// slot; examine at a 24-bit address; see the screen move and the splash's sound come; read A20-A23 on the panel;
// and time it. W4's debugger calls too: the trace's bank, physicalLong and resolveLong, the TOPRAM lamp, the video
// card's 8 MB (vram), the clock inside the OO-2's bridge, and a fetch breakpoint at a 24-bit ROM address.
//
//   node boot-oo2.mjs <path to oo2.mjs>
//
// Every check must see something: a missing module, ROM or output is a failure (exit 1), never a skip. The speed
// is printed, not asserted: a measurement for the owner (docs/plans/oo2-web.md, W1's risk).

import { pathToFileURL } from "node:url";

const BANNER = /\r\nOO-2 BIOS \d+\.\d+\r\n/; // the embedded kit's, on a line of its own
const READY = "? for its commands\r\n*"; // the monitor's first prompt
const failures = [];
const check = (name, ok, detail = "") => {
  if (!ok) failures.push(detail ? `${name}: ${detail}` : name);
};
const show = (s) => JSON.stringify(s.slice(-300));
const hex2 = (n) => n.toString(16).toUpperCase().padStart(2, "0");

if (process.argv.length !== 3) {
  console.error("usage: node boot-oo2.mjs <oo2.mjs>");
  process.exit(2);
}
const { default: createOO2 } = await import(pathToFileURL(process.argv[2]).href);
const oo2 = await createOO2();

const m = new oo2.Machine();
if (!m.open("/machines/oo-2.machine", "/roms/bios.rom", "/roms/bios.rom.lbl")) {
  console.log(`NOT OK: cannot open the embedded machine: ${m.error()}`);
  process.exit(1);
}
check("cpu: the machine file's 65C816", m.cpu() === "w65c816s", m.cpu());
const MHZ = m.nativeHz() / 1e6;
check("clock: native mode's 10.23 MHz", Math.abs(MHZ - 10.227) < 0.01, MHZ.toFixed(4));
const FRAME = Math.floor(m.nativeHz() / 60); // a 60th of a second of native cycles
check("the backplane has its Console card", m.hasCard());
check("video: the backplane has its card", m.hasVideo());
check("the backplane has its SD and USB cards", m.hasSd() && m.hasUsb());
check("sd: the slot is empty", m.sdInfo() === -1, String(m.sdInfo()));
check("io: the video card's ID at $F8907F", m.peekIo(0x907f) === 0x93, hex2(m.peekIo(0x907f)));
check("io: the sound card's ID at $F8A07F", m.peekIo(0xa07f) === 0xa3, hex2(m.peekIo(0xa07f)));

// Boot, one frame at a time, the sound taken as it comes; the splash and its sound are seen while they play.
m.setAudioRate(48_000);
let out = "";
let loudest = 0;
let splashSeen = false;
let bootSoundSeen = false;
let framesToReady = 0;
// The clock is read only for the speed, and only when it is asked for (OOE_MEASURE=1): never in the gate.
const measuring = process.env.OOE_MEASURE === "1";
const now = () => (measuring ? performance.now() : 0);
const t0 = now();
let bootCycles = 0;
for (; framesToReady < 60 * 30 && !out.includes(READY); ++framesToReady) {
  m.run(FRAME);
  bootCycles += m.lastCycles();
  out += m.takeOutput();
  const a = m.takeAudio();
  for (let i = 0; i < a.length; ++i) loudest = Math.max(loudest, Math.abs(a[i]));
  splashSeen ||= (m.videoSplash() & 1) === 1;
  bootSoundSeen ||= m.soundDevice().boot;
}
const bootSecs = (now() - t0) / 1000;
check("boot: the banner", BANNER.test(out), show(out));
check("boot: SD: no card", out.includes("SD: no card"), show(out));
check("boot: the monitor's prompt", out.includes(READY), show(out));
check("splash: played", splashSeen);
check("splash: its sound played", bootSoundSeen);
check("sound: takeAudio() gave samples while it played", loudest > 0.01, String(loudest));
// The splash covers the screen for its 5 s (300 frames) after the prompt has come on COM1; then the BIOS's screen.
let splashFrames = 0;
for (; splashFrames < 60 * 10 && (m.videoSplash() & 1) === 1; ++splashFrames) m.run(FRAME);
check("splash: over within 10 s", (m.videoSplash() & 1) === 0, String(m.videoSplash()));
m.takeAudio();
check("video: CTRL's display on", (m.videoCtrl() & 1) === 1, String(m.videoCtrl()));

// The CPU in native mode, in the ROM's bank.
const r = m.regs816();
check("regs816: native mode", r.e === false, JSON.stringify(r));
check("regs816: in the ROM's bank", r.pbr === 0xff, JSON.stringify(r));

// The screen: frames come and the last one isn't blank.
const before = m.videoFrames();
m.run(FRAME * 60);
check("video: 60 frames a second at the native clock", Math.abs(m.videoFrames() - before - 60) <= 1,
      String(m.videoFrames() - before));
const pixels = m.videoFrame();
check("video: a 640x480 RGBA frame", pixels instanceof Uint8Array && pixels.length === 640 * 480 * 4, String(pixels.length));
let lit = 0;
for (let i = 0; i < pixels.length; i += 4) if (pixels[i] | pixels[i + 1] | pixels[i + 2]) ++lit;
check("video: the frame isn't blank", lit > 0, String(lit));

function runUntil(want, frames = 120) {
  let got = "";
  for (let i = 0; i < frames; ++i) {
    m.run(FRAME);
    got += m.takeOutput();
    if (got.includes(want)) return got;
  }
  check(`never saw ${JSON.stringify(want)}`, false, show(got));
  return got;
}

// The monitor at 24-bit addresses: a deposit and an examine above the first 64 KB, and one of the ROM's bank, each
// matching peekLong().
m.send("123456: 5A 0A5\r"); // a leading 0: "A5" could be read as a command
runUntil("\r\n*");
m.send("123456.123457\r");
check("examine: a 24-bit address", runUntil("123456: 5A A5").includes("123456: 5A A5"));
check("peekLong: the deposit", m.peekLong(0x123456) === 0x5a && m.peekLong(0x123457) === 0xa5,
      `${hex2(m.peekLong(0x123456))} ${hex2(m.peekLong(0x123457))}`);
const rom = [0, 1, 2, 3].map((i) => hex2(m.peekLong(0xff0000 + i))).join(" ");
m.send("FF0000.FF0003\r");
check("examine: the ROM's bank, as peekLong reads it", runUntil(`FF0000: ${rom}`).includes(`FF0000: ${rom}`), rom);

// The panel's lamps: 37 on the OO-2, A20-A23 and TOPRAM after the 32; the monitor runs in bank $FF, so they glow.
m.setLights(true);
m.run(FRAME);
const lights = m.lights();
check("lights: 37 floats", lights instanceof Float32Array && lights.length === 37, String(lights.length));
const top = Array.from(lights.subarray(32, 36));
check("lights: A20-A23 glow", top.every((v) => v > 0), top.map((v) => v.toFixed(2)).join());
check("lights: TOPRAM dark (nothing reaches the RAM under the top megabyte)", lights[36] === 0, String(lights[36]));

// The debugger's: the trace's rows are 5 words, the fifth the CPU address's bank; the monitor's fetches are in $FF.
m.setTrace(true, 256);
m.run(2000);
const rows = m.trace(100);
check("trace: 100 rows of 5 words", rows instanceof Uint32Array && rows.length === 500, String(rows.length));
let fetchAt = -1;
for (let i = 0; i < rows.length; i += 5) {
  const sync = ((rows[i + 3] >>> 24) & 2) !== 0;
  if (sync && rows[i + 4] === 0xff) fetchAt = (rows[i + 4] << 16) | (rows[i + 3] & 0xffff);
}
check("trace: a fetch in bank $FF", fetchAt >= 0xff0000, String(fetchAt));
m.setTrace(false, 0);

// physicalLong: what A0-A23 carry; RAM and the ROM's fixed page as the CPU names them, I/O at $F8xxxx.
const hex6 = (n) => n.toString(16).toUpperCase().padStart(6, "0");
check("physicalLong: RAM", m.physicalLong(0x123456) === 0x123456, hex6(m.physicalLong(0x123456)));
check("physicalLong: the ROM", m.physicalLong(0xff04b5) === 0xff04b5, hex6(m.physicalLong(0xff04b5)));
check("physicalLong: I/O", m.physicalLong(0xf8b07f) === 0xf8b07f, hex6(m.physicalLong(0xf8b07f)));
// resolveLong: a label of the ROM's (kit oo2/0.17's monitor_entry, $FF04F1), 24-bit hex in each form, and neither.
check("resolveLong: a label", m.resolveLong("monitor_entry") === 0xff04f1, String(m.resolveLong("monitor_entry")));
check("resolveLong: hex", m.resolveLong("$F8B07F") === 0xf8b07f && m.resolveLong("FF:4B5") === 0xff04b5);
check("resolveLong: neither", m.resolveLong("NO_SUCH_LABEL") === -1 && m.resolveLong("1234567") === -1);

// The video card's own memory: 8 MB (the protocol card's), written and read back with no bus cycle.
check("vram: 8 MB of card memory", m.vramSize() === 0x800000, String(m.vramSize()));
const spare = 0x7ffff0;
const was = m.vramPeek(spare);
m.vramPoke(spare, was ^ 0x5a);
check("vram: a poke reads back", m.vramPeek(spare) === (was ^ 0x5a), hex2(m.vramPeek(spare)));
m.vramPoke(spare, was);
check("vram: past the fitted memory reads $FF", m.vramPeek(0x800000) === 0xff, hex2(m.vramPeek(0x800000)));

// The clock, the timebase and the random source: the OO-2's bridge's (revision 4's model inside it).
check("rtc: the DS3231's registers", m.rtc().length === 35, String(m.rtc().length));
check("timebase: TBCTL, MS0-MS3, MSS", m.timebase().length === 7, String(m.timebase().length));
check("random: RNGST and RNGCNT", m.random().length === 2, String(m.random().length));

// Speed, measured with OOE_MEASURE=1: 60 one-frame budgets at the monitor's prompt.
const t1 = now();
let ran = 0;
for (let i = 0; i < 60; ++i) {
  m.run(FRAME);
  ran += m.lastCycles();
}
const secs = (now() - t1) / 1000;
const mhz = ran / secs / 1e6;
if (measuring) { // a measurement of the host as much as the core: asked for, never in the gate
  console.log(`speed: ${mhz.toFixed(1)} MHz emulated at the monitor's prompt; real time at ${MHZ.toFixed(2)} MHz takes ${(100 * secs).toFixed(0)}% of a core`);
  console.log(`speed: ${(bootCycles / bootSecs / 1e6).toFixed(1)} MHz emulated through the boot (${framesToReady} frames, splash and sound)`);
}

// A fetch breakpoint at a 24-bit ROM address (the Console card's revision 2): the monitor's loop's fetch, from the
// trace, halts the CPU with PBR:PC on it, and the lamps show it (A0-A23 lit to match). Armed as the page arms one: the
// card's registers, and the emulator's own breakpoint (addBreakpoint, ooe-6502 issue 127), since on kit oo2/0.17's
// north bridge with MONSEL 0 the ROM's fetches never reach the backplane for the card's compare to see.
if (fetchAt >= 0) {
  const at = m.physicalLong(fetchAt);
  for (let i = 0; i < 3; ++i) m.cardWrite(0x08 + i, (at >> (8 * i)) & 0xff); // BPADDR
  m.cardWrite(0x0b, 0x03); // BPCTRL: ENABLE, FETCH
  check("breakpoint: the emulator's armed", m.addBreakpoint(fetchAt));
  for (let i = 0; i < 60 && !m.halted(); ++i) m.run(FRAME);
  const h = m.regs816();
  check("breakpoint: it halts", m.halted());
  check("breakpoint: on PBR:PC", ((h.pbr << 16) | h.pc) === fetchAt, `${hex6((h.pbr << 16) | h.pc)} for ${hex6(fetchAt)}`);
  check("breakpoint: STATUS's hit", (m.cardRead(0x0c) & 0x02) !== 0);
  const l = m.lights();
  let lit = 0;
  for (let b = 0; b < 20; ++b) if (l[b] > 0.5) lit |= 1 << b;
  for (let b = 0; b < 4; ++b) if (l[32 + b] > 0.5) lit |= 1 << (20 + b);
  check("breakpoint: the lamps show its address", lit === at, `${hex6(lit)} for ${hex6(at)}`);
}
m.delete();

// The dual-816 card's two CPUs (ooe-6502 issue 113, E1's measurement), with OOE_MEASURE=1 only: the embedded machine
// (kit oo2/0.17's: the card's north bridge, revision 7, DMA revision 5 and CPU 1's line) started from RAM, each CPU running E1's
// loop on its own data (a load, an add and a store, indexed; a locked 16-bit INC; a JSR to a direct-page read and RTS;
// two INY, a compare and branches), 60 one-frame budgets. CPU 1 four ways beside CPU 0's loop: the switch off (CPU 0
// alone, run_core() on revision 7: the machine, not CPU 1); fitted
// and never started; started and in WAI, where OODOS keeps an idle CPU 1; and busy with the loop of its own (R118-3).
if (measuring) {
  const text = oo2.FS.readFile("/machines/oo-2.machine", { encoding: "utf8" })
    .replace("name=flash  bios.rom", "name=flash  /roms/bios.rom")
    .replace("northbridge  oo2  rev=7  rng_chip=locked", "northbridge  oo2  rev=7  bootsel  rng_chip=locked");
  oo2.FS.writeFile("/machines/dual.machine", text);
  const lo = (v) => v & 0xff, hi = (v) => (v >> 8) & 0xff;
  // A CPU's loop at `at`, its data at `data`, its direct page `dp` and stack `stack`.
  const loop = (at, data, dp, stack) => {
    const v = [0x18, 0xfb, 0xc2, 0x30, 0xa2, lo(stack), hi(stack), 0x9a, 0xa9, lo(dp), hi(dp), 0x5b]; // clc xce rep ldx txs lda tcd
    const top = at + v.length;
    v.push(0xa0, 0x00, 0x00); // ldy #0
    const inner = at + v.length;
    v.push(0xb9, lo(data), hi(data), 0x69, 0x01, 0x00, 0x99, lo(data), hi(data)); // lda data,y; adc #1; sta data,y
    v.push(0xee, lo(data + 0x100), hi(data + 0x100)); // inc: locked, 16 bits
    const sub = at + v.length + 3 + 2 + 3 + 2 + 2;
    v.push(0x20, lo(sub), hi(sub), 0xc8, 0xc8, 0xc0, 0x40, 0x00); // jsr sub; iny; iny; cpy #$40
    v.push(0xd0, lo(inner - (at + v.length + 2)), 0x80, lo(top - (at + v.length + 4))); // bne inner; bra top
    v.push(0xa5, 0x10, 0x60); // sub: lda $10; rts
    return v;
  };
  const NB = 0xf8d000;
  const store = (a, n) => [0xa9, n, 0x8f, lo(a), hi(a), (a >> 16) & 0xff];
  // CPU 0's start: START1, then RUN1 when CPU 1 is to start, then its loop.
  const start = (run1) => [
    ...store(NB + 0x42, 0x00), ...store(NB + 0x43, 0x30), ...(run1 ? store(NB + 0x41, 0x01) : []), 0x4c, 0x00, 0x40,
  ];
  const WAI = [0x18, 0xfb, 0x78, 0xcb, 0x80, 0xfd]; // clc; xce; sei; wai; bra to the WAI
  const cases = [
    { name: "switch off", cpu1: false, run1: true, code: WAI },
    { name: "fitted, never started", cpu1: true, run1: false, code: WAI },
    { name: "started, in WAI", cpu1: true, run1: true, code: WAI },
    { name: "two busy CPUs", cpu1: true, run1: true, code: null },
  ];
  for (const c of cases) {
    const d = new oo2.Machine();
    d.setCpu1(c.cpu1);
    if (!d.open("/machines/dual.machine", "/roms/bios.rom", "/roms/bios.rom.lbl")) {
      console.log(`speed: the dual-816 machine doesn't open: ${d.error()}`);
      break;
    }
    const put = (at, bytes) => bytes.forEach((b, i) => d.writePhysical(at + i, b));
    put(0x2000, start(c.run1));
    put(0x4000, loop(0x4000, 0x6000, 0x0000, 0x01ff)); // CPU 0's
    put(0x3000, c.code ?? loop(0x3000, 0x7000, 0x0100, 0x02ff)); // CPU 1's
    put(0xfffc, [0x00, 0x20]);
    d.start();
    d.run(FRAME); // CPU 1 started (or not), and settled
    const c0 = d.cycles(), c1 = d.cycles1();
    const t = now();
    for (let i = 0; i < 60; ++i) d.run(FRAME);
    const s = (now() - t) / 1000;
    const per = (n) => n / s / 1e6;
    const each = per(d.cycles() - c0), other = per(d.cycles1() - c1);
    const mhz = (v) => `${v.toFixed(1)} MHz emulated (${(v / MHZ).toFixed(2)} times real time)`;
    console.log(c.code
      ? `speed: dual-816, ${c.name}: CPU 0 ${mhz(each)}`
      : `speed: dual-816, ${c.name}: CPU 0 ${mhz(each)}, CPU 1 ${mhz(other)}`);
    d.delete();
  }
}

for (const f of failures) console.log(`FAIL ${f}`);
console.log(`${failures.length ? "NOT OK" : "ok"}: ${failures.length} failure(s)`);
process.exit(failures.length ? 1 : 0);
