// @vitest-environment happy-dom
/**
 * The OO-2's debugger (docs/plans/oo2-web.md, W4): the 65C816's registers at their widths, the trace's bank, 24-bit
 * breakpoints, the Devices tab over the OO-2's blocks at $F8n000, and the panel's TOPRAM lamp. The OO-1's debugger
 * is pane.test.ts's, breakpoints.test.ts's and devices.test.ts's, unchanged.
 */
import { beforeEach, describe, expect, test } from "vitest";
import { PROFILES } from "../machine";
import { CARD, type FrameState, type Registers816 } from "../port/machine-port";
import { FakePort } from "../port/fake-port";
import { frontPanel } from "../panel/panel";
import { PanelState } from "../ui/panel-state";
import { Breakpoints, describe24 } from "./breakpoints";
import { oo2DevicesView, OO2_SOUND, OO2_VIDEO } from "./devices-oo2";
import { debuggerPane } from "./pane";
import { regs816Text } from "./registers";
import { isIo } from "./trace";

const tick = () => new Promise((r) => setTimeout(r, 0));
const frame = (over: Partial<FrameState> = {}): FrameState => ({
  cycles: 0, powered: true, halted: false, stopped: false, irq: false, hz: 0, serialOut: new Uint8Array(0), lights: null, regs: null,
  fixedHz: 0, apple: false, disk: null, sd: null, video: null, audio: null, soundRunning: false, keysQueued: 0, videoCard: null, ...over,
});
const regs = (over: Partial<Registers816> = {}): Registers816 => ({ pc: 0x04b5, pbr: 0xff, c: 0x1234, x: 0x5678, y: 0x9abc, s: 0x01fd, d: 0x0000, dbr: 0x12, p: 0x00, e: false, ...over });

function pane() {
  const port = new FakePort();
  port.wide = true;
  port.labels.set("monitor_entry", 0xff04b5);
  const p = debuggerPane(port, { wide: true });
  document.body.replaceChildren(p.element);
  p.setOpen(true);
  p.connect();
  const q = <T extends Element>(sel: string) => p.element.querySelector<T>(sel)!;
  return { port, p, q };
}

describe("the OO-2's debugger", () => {
  beforeEach(() => localStorage.clear());

  test("registers: native mode's 16-bit C, X and Y; M and X set make them 8; E a 6502's", () => {
    let t = regs816Text(regs());
    expect([t.pc.text, t.c.name, t.c.text, t.x.text, t.y.text, t.s.text, t.d.text, t.dbr.text]).toEqual(["FF:04B5", "C", "1234", "5678", "9ABC", "01FD", "0000", "12"]);
    t = regs816Text(regs({ p: 0x20 })); // M: an 8-bit accumulator, B kept
    expect([t.c.name, t.c.text, t.c.title, t.x.text]).toEqual(["A", "34", "8 bits (M set): B is 12", "5678"]);
    t = regs816Text(regs({ p: 0x10 })); // X: 8-bit index registers
    expect([t.c.text, t.x.text, t.y.text]).toEqual(["1234", "78", "BC"]);
    t = regs816Text(regs({ e: true, p: 0x00 })); // E: a 6502's widths whatever P says
    expect([t.c.name, t.c.text, t.x.text, t.y.text]).toEqual(["A", "34", "78", "BC"]);
  });

  test("the CPU tab shows PBR:PC, the flags as NVMXDIZC, and E's NV-BDIZC", () => {
    const { p, q } = pane();
    p.update(frame({ regs816: regs({ p: 0x31 }) }));
    expect(q('[data-testid="reg-pc"]').textContent).toBe("FF:04B5");
    expect(q('[data-testid="reg-c"]').textContent).toBe("34");
    expect(q('[data-testid="reg-dbr"]').textContent).toBe("12");
    const flags = () => [...q('[data-testid="flags"]').children].map((e) => `${e.textContent}${e.classList.contains("on") ? "*" : ""}`);
    expect(flags()).toEqual(["E", "N", "V", "M*", "X*", "D", "I", "Z", "C*"]);
    p.update(frame({ regs816: regs({ p: 0x34, e: true, pbr: 0, pc: 0xfffc }) }));
    expect(flags()).toEqual(["E*", "N", "V", "-*", "B*", "D", "I*", "Z", "C"]);
    expect(q('[data-testid="reg-pc"]').textContent).toBe("00:FFFC");
  });

  test("the trace: bank:address, six-digit physical addresses, bank $F8 is I/O with its module", async () => {
    const { port, p, q } = pane();
    q<HTMLButtonElement>('[data-tab="trace"]').click();
    port.traceRows = [
      { cycle: 10, physical: 0xff04b5, cpu: 0x04b5, bank: 0xff, data: 0xa9, module: 15, write: false, sync: true, vpb: false },
      { cycle: 11, physical: 0xf8b07f, cpu: 0xb07f, bank: 0xf8, data: 0xb2, module: 0xb, write: false, sync: false, vpb: false },
      { cycle: 12, physical: 0x00c301, cpu: 0xc301, bank: 0x00, data: 0x41, module: 0, write: true, sync: false, vpb: false },
    ];
    p.update(frame({ cycles: 12 }));
    await tick();
    const rows = [...q('[data-testid="trace-rows"]').children] as HTMLElement[];
    expect(rows.map((r) => [...r.children].map((c) => c.textContent))).toEqual([
      ["10", "FF04B5", "FF:04B5", "A9", "R", "SYNC"],
      ["11", "F8B07F", "F8:B07F", "B2", "R", "I/O mB"],
      ["12", "00C301", "00:C301", "41", "W", ""], // the OO-1's I/O hole is RAM here
    ]);
    expect(isIo(port.traceRows[2])).toBe(true); // the OO-1's rule, as it was
  });

  test("breakpoints are 24 bits: a label, hex in either form, no bank 8 rule; BPADDR gets all three bytes", async () => {
    const port = new FakePort();
    port.wide = true;
    port.labels.set("monitor_entry", 0xff04b5);
    const bps = new Breakpoints(port, true);
    const b = await bps.add("monitor_entry");
    if (typeof b === "string") throw new Error(b);
    expect([b.cpu, b.physical, describe24(b)]).toEqual([0xff04b5, 0xff04b5, "monitor_entry $FF04B5"]);
    const c = await bps.add("FF:4B5");
    if (typeof c === "string") throw new Error(c);
    expect(describe24(c)).toBe("FF04B5");
    const bank8 = await bps.add("084123"); // the OO-1's aperture rule isn't the OO-2's
    expect(typeof bank8).toBe("object");
    expect(await bps.add("1234567")).toMatch(/not a label or a 24-bit hex address/);
    bps.arm(b.id);
    const writes = port.callsTo("cardWrite") as [number, number][];
    expect(writes.slice(-5)).toEqual([[CARD.BPCTRL, 0], [CARD.BPADDR, 0xb5], [CARD.BPADDR + 1, 0x04], [CARD.BPADDR + 2, 0xff], [CARD.BPCTRL, 0x03]]);
    // Saved and back at 24 bits, which the OO-1's rules would drop.
    const again = new Breakpoints(port, true);
    expect(again.list.map((x) => x.physical)).toEqual([0xff04b5, 0xff04b5, 0x084123]);
    expect(again.notRestored).toEqual([]);
  });

  test("the hit reads out six digits", async () => {
    const { port, p, q } = pane();
    q<HTMLButtonElement>('[data-tab="bps"]').click();
    for (const [o, v] of [[CARD.STATUS, 0x02], [CARD.LADDR, 0xb5], [CARD.LADDR + 1, 0x04], [CARD.LADDR + 2, 0xff], [CARD.LDATA, 0xa9], [CARD.LSTAT, 0x03]]) port.card.set(o, v);
    p.update(frame({ cycles: 5, halted: true }));
    for (let i = 0; i < 10; ++i) await tick();
    expect(q('[data-testid="bp-hit-text"]').textContent).toBe("hit: FF04B5  data A9  fetch");
  });

  test("Devices: the protocol cards' headers at $F89000 and $F8A000, and the OO-1's blocks not read", async () => {
    const port = new FakePort();
    const dp = (base: number, id: number, cls: number) => {
      const set = (o: number, v: number) => port.io.set(base + o, v);
      set(0x7f, id);
      [0x44, 0x50, 1, cls].forEach((v, i) => set(0x80 + i, v));
      set(0x84, 0x4f);
      set(0x85, 0x4f);
      set(0x8a, 1);
      set(0x8b, 2);
      set(0x8c, 7);
      set(0x90, 0x80); // 128 x 64 KB
      set(0xa1, 0x03); // READY, EVT
      set(0xb0, 0x10);
      set(0xb2, 0x10);
    };
    dp(OO2_VIDEO, 0x93, 1);
    dp(OO2_SOUND, 0xa3, 2);
    port.io.set(OO2_VIDEO + 0x00, 0x01);
    port.cardMemory = new Map([[0, 0x41]]);
    const v = oo2DevicesView(port);
    await v.refresh();
    const video = v.element.querySelector('[data-testid="dev-video"]')!;
    const sound = v.element.querySelector('[data-testid="dev-sound"]')!;
    const reg = (e: Element, name: string) => e.querySelector(`[data-reg="${name}"]`)?.textContent;
    expect(reg(video, "Protocol")).toBe('"DP" version 1 · video · vendor $4F4F · device $0000 · hardware 0');
    expect(reg(video, "Firmware")).toBe("1.2 build 7 · slot A");
    expect(reg(video, "Memory")).toBe("8 MB · features 00 00 00 00 00 00 00 00");
    expect(reg(video, "DP_STATUS")).toBe("$03  READY · EVT");
    expect(reg(video, "Rings")).toBe("commands head $010 tail $010 · events head $000 tail $000");
    expect(reg(video, "CTRL")).toBe("$01  display on");
    expect(reg(sound, "Protocol")).toContain("sound");
    expect(v.element.textContent).toContain("ID $93 · the device protocol");
    expect(v.element.querySelector<HTMLElement>('[data-testid="dev-vram"]')!.hidden).toBe(false);
    // No SD, USB or clock in this fake: each says so.
    expect(v.element.textContent).toContain("No SD card slot on this machine.");
    expect(v.element.textContent).toContain("No USB card on this machine.");
    expect(v.element.textContent).toContain("No real-time clock on this machine.");
  });

  test("the panel's TOPRAM lamp follows the core's", () => {
    const state = new PanelState(new FakePort(), 24);
    const fp = frontPanel(state, {}, PROFILES.oo2);
    const lamp = () => Number(fp.element.querySelector<HTMLElement>('.lamp[data-lamp="TOPRAM"]')!.style.getPropertyValue("--b") || 0);
    const lights = { addr: new Float32Array(24), data: new Float32Array(8), sync: 0, rwb: 1, vpb: 0, rdy: 1 };
    fp.update(frame({ halted: true, lights: { ...lights, topram: 1 } }));
    expect(lamp()).toBe(1);
    fp.update(frame({ halted: true, lights: { ...lights, topram: 0 } }));
    expect(lamp()).toBe(0);
  });
});
