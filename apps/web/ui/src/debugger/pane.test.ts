// @vitest-environment happy-dom
import { beforeEach, describe, expect, test } from "vitest";
import { FakePort } from "../port/fake-port";
import { until } from "../test-until";
import { debuggerPane } from "./pane";

/** The pane's clock, set by hand: the running poll's throttle never reads real time. */
const clock = { t: 1000, now: () => clock.t };

function setup() {
  const port = new FakePort();
  port.labels.set("ECHO", 0xc951);
  const pane = debuggerPane(port, { now: clock.now });
  document.body.replaceChildren(pane.element);
  pane.setOpen(true); // the drawer shows it
  pane.connect();
  const q = <T extends Element>(sel: string) => pane.element.querySelector<T>(sel)!;
  return { port, pane, q };
}

describe("debugger pane", () => {
  beforeEach(() => {
    localStorage.clear();
    document.body.className = "";
  });

  test("registers and flags from the frame", () => {
    const { pane, q } = setup();
    pane.update({ ...frame(), cycles: 1234567, regs: { pc: 0xc888, a: 0x41, x: 0, y: 1, s: 0xfd, p: 0xe1 } });
    expect(q('[data-testid="reg-pc"]').textContent).toBe("C888");
    expect(q('[data-testid="reg-a"]').textContent).toBe("41");
    expect(q('[data-testid="reg-s"]').textContent).toBe("FD");
    const on = [...q('[data-testid="flags"]').children].filter((e) => e.classList.contains("on")).map((e) => e.textContent);
    expect(on).toEqual(["N", "V", "-", "C"]); // $E1: not the same bits reversed
    expect(q('[data-testid="cycles"]').textContent).toBe("cycle 1 234 567");
  });

  test("watches only what is showing: registers on CPU, the trace on Bus trace, nothing when closed", () => {
    const { port, pane, q } = setup();
    expect(port.callsTo("watchRegisters").at(-1)).toEqual([true]);
    expect(port.callsTo("setTrace").at(-1)).toEqual([false, 1024]);
    q<HTMLButtonElement>('[data-tab="trace"]').click();
    expect(port.callsTo("watchRegisters").at(-1)).toEqual([false]);
    expect(port.callsTo("setTrace").at(-1)).toEqual([true, 1024]);
    pane.setOpen(false); // the drawer closes
    expect(port.callsTo("setTrace").at(-1)).toEqual([false, 1024]);
    expect(port.callsTo("watchRegisters").at(-1)).toEqual([false]);
  });

  test("the trace tab shows rows: fetches bright, I/O tinted with its module", async () => {
    const { port, pane, q } = setup();
    q<HTMLButtonElement>('[data-tab="trace"]').click();
    port.traceRows = [
      { cycle: 10, physical: 0xfc888, cpu: 0xc888, data: 0xad, module: 3, write: false, sync: true, vpb: false },
      { cycle: 11, physical: 0x0c301, cpu: 0xc301, data: 0x10, module: 6, write: false, sync: false, vpb: false },
      { cycle: 12, physical: 0x001fd, cpu: 0x01fd, data: 0x41, module: 0, write: true, sync: false, vpb: false },
    ];
    await pane.update({ ...frame(), cycles: 12 }); // the poll it starts: the trace read and shown
    const rows = [...q('[data-testid="trace-rows"]').children] as HTMLElement[];
    expect(rows.map((r) => [...r.children].map((c) => c.textContent))).toEqual([
      ["10", "FC888", "C888", "AD", "R", "SYNC"],
      ["11", "0C301", "C301", "10", "R", "I/O m6"],
      ["12", "001FD", "01FD", "41", "W", ""],
    ]);
    expect(rows[0].classList.contains("f")).toBe(true);
    expect(rows[1].classList.contains("io")).toBe(true);
  });

  test("add a breakpoint by label: the first is armed; a hit shows, and Clear clears it", async () => {
    const { port, pane, q } = setup();
    q<HTMLButtonElement>('[data-tab="bps"]').click();
    q<HTMLInputElement>('[data-testid="bp-input"]').value = "ECHO";
    q<HTMLFormElement>("form").dispatchEvent(new Event("submit", { cancelable: true }));
    await until(() => expect(q('[data-testid="bp-row"]')?.getAttribute("data-armed")).toBe("true"), "the breakpoint added and armed");
    expect(q('[data-testid="bp-row"]').textContent).toContain("ECHO $C951 → FC951");
    expect(port.card.get(0x0b)).toBe(0x03);

    for (const [o, v] of [[0x0c, 0x03], [0x10, 0x51], [0x11, 0xc9], [0x12, 0x0f], [0x13, 0x48], [0x14, 0x03]]) port.card.set(o, v);
    await pane.update({ ...frame(), halted: true, cycles: 99 }); // the poll it starts: the hit read and shown
    expect(q<HTMLElement>('[data-testid="bp-hit"]').hidden).toBe(false);
    expect(q('[data-testid="bp-hit-text"]').textContent).toBe("hit: FC951  data 48  fetch");
    q<HTMLButtonElement>('[data-testid="bp-clear"]').click();
    expect(port.callsTo("cardWrite").at(-1)).toEqual([0x0c, 0x02]);
    expect(q<HTMLElement>('[data-testid="bp-hit"]').hidden).toBe(true);
  });

  test("halted, each step refreshes the trace at once; running, a few times a second", async () => {
    const { port, pane, q } = setup();
    q<HTMLButtonElement>('[data-tab="trace"]').click();
    let reads = 0;
    const read = port.readTrace.bind(port);
    port.readTrace = (max: number) => {
      reads++;
      return read(max);
    };
    const started = pane.update({ ...frame(), halted: true, cycles: 100 });
    expect(started).toBeDefined();
    await started;
    expect(pane.update({ ...frame(), halted: true, cycles: 100 })).toBeUndefined(); // nothing ran: no poll
    await pane.update({ ...frame(), halted: true, cycles: 104 }); // a step, straight after
    expect(reads).toBe(2);
    clock.t += 249;
    expect(pane.update({ ...frame(), cycles: 120_000 })).toBeUndefined(); // running, inside the 250 ms: wait
    expect(reads).toBe(2);
    clock.t += 1;
    await pane.update({ ...frame(), cycles: 130_000 }); // running, 250 ms on: read again
    expect(reads).toBe(3);
  });

  test("a bad address shows an error", async () => {
    const { q } = setup();
    q<HTMLButtonElement>('[data-tab="bps"]').click();
    q<HTMLInputElement>('[data-testid="bp-input"]').value = "NOWHERE";
    q<HTMLFormElement>("form").dispatchEvent(new Event("submit", { cancelable: true }));
    await until(() => expect(q('[data-testid="bp-error"]').textContent).toMatch(/NOWHERE/), "the error shown");
  });

  test("the not-restored notice has its own line: a later error doesn't hide it", async () => {
    const high = { id: "4", text: "SLOT1", cpu: 0x4123, physical: 0xe04123, fetch: true, read: false, write: false, nmi: false };
    localStorage.setItem("oo1.breakpoints", JSON.stringify([high]));
    const { q } = setup();
    q<HTMLButtonElement>('[data-tab="bps"]').click();
    expect(q('[data-testid="bp-notice"]').textContent).toMatch(/SLOT1 \$4123 → E04123/);
    q<HTMLInputElement>('[data-testid="bp-input"]').value = "NOWHERE";
    q<HTMLFormElement>("form").dispatchEvent(new Event("submit", { cancelable: true }));
    await until(() => expect(q('[data-testid="bp-error"]').textContent).toMatch(/NOWHERE/), "the error shown");
    expect(q('[data-testid="bp-notice"]').textContent).toMatch(/SLOT1/);
  });

  test("on connecting with AP8 set, a saved bank 8 breakpoint moves to the notice", async () => {
    const bank8 = { id: "5", text: "84123", cpu: null, physical: 0x84123, fetch: true, read: false, write: false, nmi: false };
    localStorage.setItem("oo1.breakpoints", JSON.stringify([bank8]));
    const port = new FakePort();
    port.io.set(0xc6ff, 0xd4); // NB_ID: the bridge
    port.io.set(0xc6a5, 0x01); // MAP: AP8 set
    const pane = debuggerPane(port);
    document.body.replaceChildren(pane.element);
    await pane.connect(); // and its bank 8 recheck
    expect(pane.breakpoints.list).toEqual([]);
    pane.element.querySelector<HTMLButtonElement>('[data-tab="bps"]')!.click();
    expect(pane.element.querySelector('[data-testid="bp-notice"]')?.textContent).toMatch(/84123/);
  });

  test("on connecting with AP8 clear, a saved bank 8 breakpoint stays in the list", async () => {
    const bank8 = { id: "5", text: "84123", cpu: null, physical: 0x84123, fetch: true, read: false, write: false, nmi: false };
    localStorage.setItem("oo1.breakpoints", JSON.stringify([bank8]));
    const port = new FakePort();
    port.io.set(0xc6ff, 0xd4); // NB_ID: the bridge
    port.io.set(0xc6a5, 0x00); // MAP: AP8 clear
    port.io.set(0xc4ff, 0x92); // the video card, whose bank 8 a program has taken back as RAM
    const pane = debuggerPane(port);
    document.body.replaceChildren(pane.element);
    await pane.connect(); // and its bank 8 recheck
    expect(pane.breakpoints.list).toEqual([bank8]);
    expect(pane.breakpoints.notRestored).toEqual([]);
  });

  test("a power cycle re-arms the card (it forgot)", async () => {
    const { port, pane, q } = setup();
    q<HTMLButtonElement>('[data-tab="bps"]').click();
    q<HTMLInputElement>('[data-testid="bp-input"]').value = "ECHO";
    q<HTMLFormElement>("form").dispatchEvent(new Event("submit", { cancelable: true }));
    await until(() => expect(q('[data-testid="bp-row"]')?.getAttribute("data-armed")).toBe("true"), "the breakpoint added and armed");
    pane.update({ ...frame(), powered: false });
    const before = port.callsTo("cardWrite").length;
    pane.update({ ...frame(), powered: true });
    expect(port.callsTo("cardWrite").length).toBe(before + 5);
    expect(port.callsTo("cardWrite").at(-1)).toEqual([0x0b, 0x03]);
  });
});

function frame() {
  return {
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
    video: null,
    audio: null,
    soundRunning: false,
    keysQueued: 0,
    videoCard: null,
  };
}
