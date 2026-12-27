/**
 * The CPU tab: PC A X Y S P, the flags, and the cycle count; on a 65C816 machine (the OO-2), its own set (W4):
 * PBR:PC, C, X, Y, S, D, DBR and P, each at its width, and E. In native mode C is 16 bits while M is clear and 8
 * (A, with B in its title) while it is set, X and Y 16 or 8 by X; the flags are NVMXDIZC. In emulation mode (E set)
 * the widths are a 6502's, and the flags NV-BDIZC.
 *
 * The dual-816 card's CPU 1 (ooe-6502 issue 114): while it is fitted (FrameState.cpu1), CPU 0 and CPU 1 buttons pick
 * whose registers show, the line under them says what CPU 1 is doing, and Step CPU n (while the panel is halted) steps
 * the one picked: `step`, the port's stepCpu(). Without CPU 1 the tab is as it was.
 */

import type { FrameState, Registers, Registers816 } from "../port/machine-port";
import { h, segmented } from "../ui/dom";
import { hex } from "./breakpoints";

const FLAGS = ["N", "V", "-", "B", "D", "I", "Z", "C"] as const;
const REGS: [keyof Registers, number][] = [
  ["pc", 4],
  ["a", 2],
  ["x", 2],
  ["y", 2],
  ["s", 2],
  ["p", 2],
];

/** The 65C816's flags, native mode's and emulation mode's (where bit 5 is always 1 and bit 4 is B). */
export const FLAGS_NATIVE = ["N", "V", "M", "X", "D", "I", "Z", "C"] as const;
export const FLAGS_EMULATION = ["N", "V", "-", "B", "D", "I", "Z", "C"] as const;
const P_M = 0x20;
const P_X = 0x10;

type Name816 = "pc" | "c" | "x" | "y" | "s" | "d" | "dbr" | "p";
const NAMES_816: [Name816, string][] = [
  ["pc", "PBR:PC"],
  ["c", "C"],
  ["x", "X"],
  ["y", "Y"],
  ["s", "S"],
  ["d", "D"],
  ["dbr", "DBR"],
  ["p", "P"],
];

/** A 65C816's registers as the CPU tab writes them: each at its width now, and its name (C's is A while it is 8 bits). */
export function regs816Text(r: Registers816): Record<Name816, { text: string; name: string; title?: string }> {
  const m8 = r.e || (r.p & P_M) !== 0;
  const x8 = r.e || (r.p & P_X) !== 0;
  return {
    pc: { text: `${hex(r.pbr, 2)}:${hex(r.pc, 4)}`, name: "PBR:PC" },
    c: m8
      ? { text: hex(r.c & 0xff, 2), name: "A", title: `8 bits (M set): B is ${hex(r.c >> 8, 2)}` }
      : { text: hex(r.c, 4), name: "C", title: "16 bits (M clear)" },
    x: { text: x8 ? hex(r.x & 0xff, 2) : hex(r.x, 4), name: "X" },
    y: { text: x8 ? hex(r.y & 0xff, 2) : hex(r.y, 4), name: "Y" },
    s: { text: hex(r.s, 4), name: "S" },
    d: { text: hex(r.d, 4), name: "D" },
    dbr: { text: hex(r.dbr, 2), name: "DBR" },
    p: { text: hex(r.p, 2), name: "P" },
  };
}

const CPU1_STATE = { running: "running", waiting: "waiting (WAI)", stopped: "stopped (STP)", held: "held in reset (RUN1 clear)" } as const;

function registers816View(step?: (cpu: number) => void) {
  let picked = 0;
  const picker = segmented<"0" | "1">(
    "CPU",
    [
      { value: "0", text: "CPU 0", title: "The dual-816 card's CPU 0: the registers and Step" },
      { value: "1", text: "CPU 1", title: "The dual-816 card's CPU 1: the registers and Step" },
    ],
    "0",
    (v) => {
      picked = v === "1" ? 1 : 0;
      stepButton.textContent = `Step CPU ${picked}`;
    },
  );
  const stepButton = h("button", { type: "button", "data-testid": "step-cpu", title: "While halted: one instruction of this CPU, the other running meanwhile" }, "Step CPU 0");
  stepButton.addEventListener("click", () => step?.(picked));
  const cpu1Note = h("span", { class: "hint", "data-testid": "cpu1-state" }, "");
  const cpuRow = h("div", { class: "cpus", "data-testid": "cpus" }, picker.element, stepButton, cpu1Note);
  cpuRow.hidden = true; // until CPU 1 is fitted
  const cells = new Map<Name816, { name: HTMLElement; value: HTMLElement }>();
  const regs = h("div", { class: "regs w816" });
  for (const [name, label] of NAMES_816) {
    const value = h("span", { "data-testid": `reg-${name}` }, name === "pc" ? "--:----" : "--");
    const b = h("b", {}, label);
    cells.set(name, { name: b, value });
    regs.append(h("div", { class: `reg ${name}` }, b, value));
  }
  const eFlag = h("span", { class: "e", "data-testid": "flag-e", title: "E: emulation mode (a 6502's widths)" }, "E");
  const flagEls = FLAGS_NATIVE.map((f) => h("span", { title: `flag ${f}` }, f));
  const cycles = h("em", { "data-testid": "cycles" }, "");
  const element = h(
    "div",
    { class: "sec" },
    h("h4", {}, "Registers ", cycles),
    cpuRow,
    regs,
    h("div", { class: "flags", "data-testid": "flags" }, eFlag, ...flagEls),
    h("p", { class: "hint" }, "Live while the CPU runs; exact between instructions when halted. C, X and Y show their widths (M, X); E is emulation mode."),
  );

  const update = (f: FrameState) => {
    const cpu1 = f.cpu1 ?? null;
    cpuRow.hidden = !cpu1;
    if (!cpu1 && picked) {
      picked = 0; // CPU 1 gone (a power cycle with the switch off): CPU 0's again
      picker.select("0");
      stepButton.textContent = "Step CPU 0";
    }
    (stepButton as HTMLButtonElement).disabled = !f.halted;
    if (cpu1) cpu1Note.textContent = `CPU 1 ${CPU1_STATE[cpu1.state]}`;
    const count = picked && cpu1 ? cpu1.cycles : f.cycles;
    cycles.textContent = f.powered ? `${picked && cpu1 ? "CPU 1 " : ""}cycle ${count.toLocaleString("en-US").replace(/,/g, " ")}` : "power off";
    const r = picked && cpu1 ? cpu1.regs816 : f.regs816;
    if (!r) return;
    const text = regs816Text(r);
    for (const [name] of NAMES_816) {
      const cell = cells.get(name)!;
      const t = text[name];
      cell.value.textContent = t.text;
      if (name === "c") cell.name.textContent = t.name;
      if (t.title) cell.value.title = t.title;
      else cell.value.removeAttribute("title");
    }
    const names = r.e ? FLAGS_EMULATION : FLAGS_NATIVE;
    eFlag.classList.toggle("on", r.e);
    flagEls.forEach((e, i) => {
      e.textContent = names[i];
      e.title = names[i] === "-" ? "bit 5: always 1" : `flag ${names[i]}`;
      e.classList.toggle("on", ((r.p >> (7 - i)) & 1) === 1);
    });
  };
  return { element, update };
}

/** The CPU tab for the machine's CPU: a 6502's (the OO-1's), or a 65C816's (the OO-2's). */
export function registersView(cpu: "6502" | "65816" = "6502", step?: (cpu: number) => void) {
  if (cpu === "65816") return registers816View(step);
  const cells = new Map<keyof Registers, HTMLElement>();
  const regs = h("div", { class: "regs" });
  for (const [name, width] of REGS) {
    const v = h("span", { "data-testid": `reg-${name}` }, "-".repeat(width));
    cells.set(name, v);
    regs.append(h("div", { class: `reg ${name}` }, h("b", {}, name.toUpperCase()), v));
  }
  const flagEls = FLAGS.map((f) => h("span", { title: f === "-" ? "bit 5: always 1" : `flag ${f}` }, f));
  const cycles = h("em", { "data-testid": "cycles" }, "");
  const element = h(
    "div",
    { class: "sec" },
    h("h4", {}, "Registers ", cycles),
    regs,
    h("div", { class: "flags", "data-testid": "flags" }, ...flagEls),
    h("p", { class: "hint" }, "Live while the CPU runs; exact between instructions when halted."),
  );

  const update = (f: FrameState) => {
    cycles.textContent = f.powered ? `cycle ${f.cycles.toLocaleString("en-US").replace(/,/g, " ")}` : "power off";
    const r = f.regs;
    if (!r) return;
    for (const [name, width] of REGS) cells.get(name)!.textContent = hex(r[name], width);
    // The live P never has B set (only pushed copies do), and bit 5 always reads 1.
    flagEls.forEach((e, i) => e.classList.toggle("on", ((r.p >> (7 - i)) & 1) === 1));
  };
  return { element, update };
}
