// @vitest-environment happy-dom
/**
 * The machine profiles (src/machine.ts): the OO-1's is the page as it was, the OO-2's its own; and what follows a
 * profile that isn't the page's layout: the storage prefix and the panel's width (the port's widths against the
 * OO-2's real core: port/wasm-port-oo2.test.ts).
 */
import { afterEach, describe, expect, test } from "vitest";
import { MACHINE, OO2_CARD, PROFILES, profileFor } from "./machine";
import { FakePort } from "./port/fake-port";
import { frontPanel } from "./panel/panel";
import { prefs, prefsFor } from "./ui/dom";
import { PanelState } from "./ui/panel-state";
import { credits } from "./ui/settings";

describe("the profiles", () => {
  test("VITE_MACHINE: unset is the OO-1, as every build was; oo2 the OO-2; anything else refused", () => {
    expect(profileFor(undefined)).toBe(PROFILES.oo1);
    expect(profileFor("")).toBe(PROFILES.oo1);
    expect(profileFor("oo2")).toBe(PROFILES.oo2);
    expect(() => profileFor("oo3")).toThrow(/not a machine/);
    expect(MACHINE).toBe(PROFILES.oo1); // vitest builds nothing for VITE_MACHINE: the OO-1's
  });

  test("the OO-1's: every row, its core and machine file, 20 bits, the demo card, oo1 storage", () => {
    const p = PROFILES.oo1;
    expect(p.rows).toEqual({ bios: true, appleRoms: true, disk: true, sd: true, sid: true, joysticks: true, catalog: true });
    expect([p.core, p.machineFile, p.storage]).toEqual(["oo1", "/machines/backplane.machine", "oo1"]);
    expect([p.cpuBits, p.ioSize, p.panelBits, p.topram]).toEqual([16, 0x1000, 20, false]);
    expect(p.card).toBe("demo");
    expect(p.startOn).toBe(false);
  });

  test("the OO-2's: SD, .sid and joysticks only; its own core, 24 bits, its published card, oo2 storage, off at first", () => {
    const p = PROFILES.oo2;
    expect(p.rows).toEqual({ bios: false, appleRoms: false, disk: false, sd: true, sid: true, joysticks: true, catalog: false });
    expect([p.core, p.machineFile, p.storage]).toEqual(["oo2", "/machines/oo-2.machine", "oo2"]);
    expect([p.cpuBits, p.ioSize, p.panelBits, p.topram]).toEqual([24, 0x10000, 24, true]);
    expect(p.card).toBe(OO2_CARD);
    expect(p.startOn).toBe(false); // question 1: OFF, as the OO-1's
    expect([p.name, p.longName]).toEqual(["OO-2", "One Off Two"]);
  });

  test("the OO-2's card is src/oo2-card.json's: a .img.gz on the assets site, named without .gz, its two sha256s", () => {
    expect(OO2_CARD.url).toMatch(/^https:\/\/assets\.oneoffendeavors\.com\/oo-2\/[^?#]+\.img\.gz$/);
    expect(OO2_CARD.url.endsWith(`/${OO2_CARD.name}.gz`)).toBe(true);
    expect(OO2_CARD.gzipSha256).toMatch(/^[0-9a-f]{64}$/);
    expect(OO2_CARD.imageSha256).toMatch(/^[0-9a-f]{64}$/);
    expect(OO2_CARD.gzipSha256).not.toBe(OO2_CARD.imageSha256);
  });

  test("the keyboard and mouse: the USB card's block, the strip's Break and Display's keyboard note, per machine", () => {
    expect([PROFILES.oo1.usbIo, PROFILES.oo2.usbIo]).toEqual([0x580, 0xb000]); // $C580; $F8B000
    expect([PROFILES.oo1.breakKey, PROFILES.oo2.breakKey]).toEqual([false, true]);
    expect(PROFILES.oo1.keyboardNote).toBe("The USB card's keyboard is a US layout; on another layout, Terminal types yours");
    expect(PROFILES.oo2.keyboardNote).toBe("The USB card's keyboard is a US layout; on another layout, Terminal types yours");
  });

  test("the OO-2's credits: no GW-BASIC, demo card or Woz Monitor", () => {
    const oo2 = credits(PROFILES.oo2);
    expect(oo2.textContent).not.toMatch(/GW-BASIC|Woz|demo card|Apple/);
    expect(oo2.textContent).toContain("mos6502");
    const oo1 = credits(PROFILES.oo1);
    expect(oo1.textContent).toContain("GW-BASIC");
    expect(oo1.querySelector('[data-testid="credits-woz"]')).not.toBe(null);
  });
});

describe("storage per machine (question 2)", () => {
  afterEach(() => localStorage.clear());

  test("each machine's keys under its own prefix: nothing shared", () => {
    prefsFor("oo2").set("swr", "8388608");
    expect(localStorage.getItem("oo2.swr")).toBe("8388608");
    expect(localStorage.getItem("oo1.swr")).toBe(null);
    expect(prefs.get("swr")).toBe(null); // this build's (the OO-1's) doesn't see it
    prefs.set("swr", "1");
    expect(localStorage.getItem("oo1.swr")).toBe("1"); // the OO-1's keys as they always were
    expect(prefsFor("oo2").get("swr")).toBe("8388608");
    prefsFor("oo2").remove("swr");
    expect(localStorage.getItem("oo2.swr")).toBe(null);
    expect(localStorage.getItem("oo1.swr")).toBe("1");
  });
});

describe("the front panel at 24 bits", () => {
  const setup = () => {
    const port = new FakePort();
    const state = new PanelState(port, 24);
    const fp = frontPanel(state, {}, PROFILES.oo2);
    document.body.replaceChildren(fp.element);
    const q = <T extends Element>(sel: string) => fp.element.querySelector<T>(sel)!;
    const lamp = (name: string) => Number(q<HTMLElement>(`.lamp[data-lamp="${name}"]`).style.getPropertyValue("--b") || 0);
    return { port, state, fp, q, lamp };
  };

  test("24 switches and address lamps, six hex digits, the TOPRAM lamp, the OO-2's badge", () => {
    const { fp } = setup();
    expect(fp.element.querySelectorAll(".sr")).toHaveLength(24);
    expect(fp.element.querySelectorAll('.lamp[data-lamp^="A"]:not([data-lamp="AMODE"])')).toHaveLength(24);
    expect(fp.element.querySelector('.lamp[data-lamp="TOPRAM"]')).not.toBe(null);
    expect(fp.element.querySelector(".lg")?.textContent).toBe("OO-2");
    expect(fp.element.querySelector('.sr[data-bit="23"]')?.classList.contains("orange")).toBe(true);
    expect(fp.element.querySelector('.sr[data-bit="19"]')?.classList.contains("gold")).toBe(true);
    expect(fp.element.querySelector('[data-ctl="load"]')?.getAttribute("title")).toContain("24 bits");
  });

  test("switch 23 is A23: the port hears it, the readout has six digits", () => {
    const { port, q } = setup();
    q<HTMLButtonElement>('.sr[data-bit="23"]').click();
    q<HTMLButtonElement>('.sr[data-bit="0"]').click();
    expect(port.callsTo("setSwitches")).toEqual([[0x800000], [0x800001]]);
    expect(q('[data-testid="readout-swr"]').textContent).toBe("800001");
  });

  test("PanelState keeps 24 bits on the OO-2, 20 on the OO-1", () => {
    const wide = new PanelState(new FakePort(), 24);
    wide.restore({ swr: 0x1ffffff });
    expect(wide.switches.swr).toBe(0xffffff);
    const narrow = new PanelState(new FakePort());
    narrow.restore({ swr: 0xffffff });
    expect(narrow.switches.swr).toBe(0xfffff);
  });

  test("the lamps: A20-A23 glow, the latched cycle reads out in six digits; TOPRAM dark", () => {
    const { fp, lamp, q } = setup();
    const addr = Array(24).fill(0);
    for (const bit of [23, 22, 21, 20, 19, 18, 17, 16, 4]) addr[bit] = 1; // $FF0010
    const lights = { addr: Float32Array.from(addr), data: Float32Array.from([1, 0, 0, 0, 0, 0, 0, 1]), sync: 0, rwb: 1, vpb: 0, rdy: 0 };
    const base = { cycles: 0, powered: true, halted: true, stopped: false, irq: false, hz: 0, serialOut: new Uint8Array(0), regs: null, fixedHz: 0, apple: false, disk: null, sd: null, video: null, audio: null, soundRunning: false, keysQueued: 0, videoCard: null };
    fp.update({ ...base, lights });
    expect(lamp("A23")).toBe(1);
    expect(lamp("A20")).toBe(1);
    expect(lamp("TOPRAM")).toBe(0);
    expect(q('[data-testid="readout-addr"]').textContent).toBe("FF0010");
    expect(q('[data-testid="readout-data"]').textContent).toBe("81");
  });
});
