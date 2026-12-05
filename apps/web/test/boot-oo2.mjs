// The OO-2's WebAssembly build, headless under node, as the browser will use it (boot.mjs is the OO-1's): boot
// the embedded kit's BIOS in one-frame budgets to its banner and the monitor's `*` on COM1, with no card in the
// slot; examine at a 24-bit address; see the screen move and the splash's sound come; read A20-A23 on the panel;
// and time it.
//
//   node boot-oo2.mjs <path to oo2.mjs>
//
// Every check must see something: a missing module, ROM or output is a failure (exit 1), never a skip. The speed
// is printed, not asserted: a measurement for the owner (docs/plans/oo2-web.md, W1's risk).

import { pathToFileURL } from "node:url";

const BANNER = "\r\nOO-2 BIOS 0.9\r\n"; // oo2/0.9's, on a line of its own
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
const t0 = performance.now();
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
const bootSecs = (performance.now() - t0) / 1000;
check("boot: the banner", out.includes(BANNER), show(out));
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

// The panel's lamps: 36 on the OO-2, A20-A23 after the 32; the monitor runs in bank $FF, so they glow.
m.setLights(true);
m.run(FRAME);
const lights = m.lights();
check("lights: 36 floats", lights instanceof Float32Array && lights.length === 36, String(lights.length));
const top = Array.from(lights.subarray(32, 36));
check("lights: A20-A23 glow", top.every((v) => v > 0), top.map((v) => v.toFixed(2)).join());

// Speed, measured as boot.mjs measures the OO-1's: 60 one-frame budgets at the monitor's prompt.
const t1 = performance.now();
let ran = 0;
for (let i = 0; i < 60; ++i) {
  m.run(FRAME);
  ran += m.lastCycles();
}
const secs = (performance.now() - t1) / 1000;
const mhz = ran / secs / 1e6;
console.log(`speed: ${mhz.toFixed(1)} MHz emulated at the monitor's prompt; real time at ${MHZ.toFixed(2)} MHz takes ${(100 * secs).toFixed(0)}% of a core`);
console.log(`speed: ${(bootCycles / bootSecs / 1e6).toFixed(1)} MHz emulated through the boot (${framesToReady} frames, splash and sound)`);
m.delete();

for (const f of failures) console.log(`FAIL ${f}`);
console.log(`${failures.length ? "NOT OK" : "ok"}: ${failures.length} failure(s)`);
process.exit(failures.length ? 1 : 0);
