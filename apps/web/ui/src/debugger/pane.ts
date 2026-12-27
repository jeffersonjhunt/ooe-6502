/**
 * The debugger (mockup C), in the right-hand drawer it shares with
 * Settings (ui/drawer.ts, which opens and closes it), with tabs. CPU (registers and flags), Bus trace, Breakpoints and Devices
 * (the cards' registers) work; Memory comes later and shows as such. Given a `debug` view (the OO-2's page), a Debug
 * tab shows OODOS's debug lines (src/debug/view.ts), the Mac app's Debug window.
 *
 * It costs nothing while closed: registers are watched only while the CPU
 * tab is showing and the trace recorded only while its tab is, so the port
 * does that work only when someone is looking.
 *
 * `wide`: the OO-2's (W4): the 65C816's registers, the trace's bank, 24-bit breakpoints and the OO-2's cards in
 * Devices (devices-oo2.ts). The OO-1's is the default, as it was.
 *
 * `now`: the clock the running poll's throttle reads, performance.now() by default; a test gives its own, so the
 * throttle is tested without waiting on real time (as catalog.ts's `now`).
 */

import type { FrameState, MachinePort } from "../port/machine-port";
import { h, prefs } from "../ui/dom";
import { Breakpoints } from "./breakpoints";
import { breakpointsView } from "./breakpoints-view";
import { devicesView } from "./devices";
import { oo2DevicesView } from "./devices-oo2";
import { registersView } from "./registers";
import { TRACE_ROWS, traceView } from "./trace";

type Tab = "cpu" | "trace" | "bps" | "dev" | "log";
const TABS: { id: Tab | "mem"; text: string; later?: boolean }[] = [
  { id: "cpu", text: "CPU" },
  { id: "trace", text: "Bus trace" },
  { id: "bps", text: "Breakpoints" },
  { id: "mem", text: "Memory", later: true },
  { id: "dev", text: "Devices" },
  { id: "log", text: "Debug" },
];

/** The Debug tab's view (src/debug/view.ts): OODOS's debug lines, drawn only while shown. */
export interface DebugTab {
  element: HTMLElement;
  setShown(on: boolean): void;
}

const TRACE_DEPTH = 1024;
const POLL_MS = 250;

export function debuggerPane(port: MachinePort, options: { wide?: boolean; debug?: DebugTab; now?: () => number } = {}) {
  const wide = options.wide ?? false;
  const clock = options.now ?? (() => performance.now());
  const bps = new Breakpoints(port, wide);
  const regs = registersView(wide ? "65816" : "6502", (cpu) => port.stepCpu(cpu));
  const trace = traceView(wide);
  const bpv = breakpointsView(bps);
  const devs = wide ? oo2DevicesView(port) : devicesView(port);
  const debug = options.debug;
  const sections: Partial<Record<Tab, HTMLElement>> = { cpu: regs.element, trace: trace.element, bps: bpv.element, dev: devs.element, log: debug?.element };
  const tabs: Tab[] = ["cpu", "trace", "bps", "dev", ...(debug ? (["log"] as Tab[]) : [])];

  let open = false; // the drawer says
  let tab: Tab = tabs.find((t) => t === prefs.get("dbg.tab")) ?? "cpu";
  let connected = false;

  // The Debug tab only where there is a debug view (the OO-2's page: OODOS 2.14's debug channel).
  const tabButtons = TABS.filter((t) => t.id !== "log" || debug).map((t) => {
    const b = h(
      "button",
      {
        role: "tab",
        type: "button",
        "data-tab": t.id,
        disabled: !!t.later,
        title: t.later ? "Coming in a later step" : undefined,
      },
      t.text,
    );
    if (!t.later) b.addEventListener("click", () => select(t.id as Tab));
    return b;
  });
  const body = h("div", { class: "dbg-b", role: "tabpanel" });
  /** The header: the tabs, and room for the drawer's close button. */
  const head = h("div", { class: "dbg-h" }, h("div", { class: "tabs", role: "tablist" }, ...tabButtons));
  const element = h("aside", { class: "dbg", "aria-label": "Debugger", "data-testid": "debugger" }, head, body);

  /** Watch what the open tab shows, and nothing else. */
  const watch = () => {
    debug?.setShown(open && tab === "log");
    if (!connected) return;
    port.watchRegisters(open && tab === "cpu");
    port.setTrace(open && tab === "trace", TRACE_DEPTH);
  };

  function select(t: Tab): void {
    tab = t;
    prefs.set("dbg.tab", t);
    tabButtons.forEach((b) => b.setAttribute("aria-selected", String(b.dataset.tab === t)));
    body.replaceChildren(sections[t]!);
    watch();
    polledAt = -1; // fresh now, not at the next poll
  }

  /** Shown or hidden by the drawer: it watches only while shown. */
  function setOpen(o: boolean): void {
    open = o;
    watch();
  }

  let lastPoll = 0;
  let polledAt = -1; // the cycle count at the last poll
  let wasPowered = true;
  let polling = false;
  const poll = async () => {
    if (polling) return;
    polling = true;
    try {
      if (tab === "trace") trace.show(await port.readTrace(TRACE_ROWS));
      if (tab === "dev") await devs.refresh();
      bpv.showHit(await bps.hit());
    } finally {
      polling = false;
    }
  };

  /** @returns the poll this frame started, if it started one, for a test to await; the page ignores it. */
  const update = (f: FrameState): Promise<void> | undefined => {
    if (f.powered && !wasPowered) bps.write(); // the card forgot at power off: arm it again
    wasPowered = f.powered;
    if (!open) return undefined;
    if (tab === "cpu") regs.update(f);
    // Running: a few times a second is plenty. Halted: once per step (the
    // cycle count moved), so the trace and the hit follow CONT exactly.
    const now = clock();
    if (f.powered && f.cycles !== polledAt && (f.halted || now - lastPoll >= POLL_MS || polledAt < 0)) {
      lastPoll = now;
      polledAt = f.cycles;
      return poll();
    }
    return undefined;
  };

  /** After the port connects: start watching, and arm nothing (the card starts clear).
   * @returns the bank 8 recheck it starts, for a test to await; the page ignores it. */
  const connect = (): Promise<void> => {
    connected = true;
    bps.arm(null);
    const rechecked = bps.recheck(); // a saved bank 8 breakpoint can't fire while bank 8 is the aperture (AP8 set; VIDEO_ID $92 with no bridge)
    watch();
    return rechecked;
  };

  select(tab);
  return { element, head, setOpen, update, connect, breakpoints: bps };
}
