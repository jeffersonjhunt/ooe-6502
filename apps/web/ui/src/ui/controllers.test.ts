// @vitest-environment happy-dom
import { beforeEach, describe, expect, test } from "vitest";
import { FakePort } from "../port/fake-port";
import { PAD } from "../port/machine-port";
import { prefs } from "./dom";
import { ControllerSettings, controllerIds, defaultSetting, mapPad, padNumbers, setTarget } from "./controllers";
import { joysticks, type PadLike } from "./joysticks";

const $ = (el: HTMLElement, id: string) => el.querySelector<HTMLElement>(`[data-testid="${id}"]`)!;

/** A mocked Gamepad in the standard mapping: `pressed` button numbers. */
function pad(index: number, id: string, pressed: number[] = []): PadLike {
  return { index, id, connected: true, mapping: "standard", axes: [0, 0, 0, 0], buttons: Array.from({ length: 17 }, (_, i) => ({ pressed: pressed.includes(i) })) };
}
const SN30 = "8BitDo SN30 Pro (STANDARD GAMEPAD Vendor: 2dc8 Product: 6101)";
const XBOX = "Xbox Wireless Controller (STANDARD GAMEPAD Vendor: 045e Product: 02fd)";

function make() {
  const port = new FakePort({ pads: true });
  const pads: (PadLike | null)[] = [];
  const j = joysticks(port, () => pads);
  document.body.replaceChildren(j.element, j.controllers);
  /** The PAD bits last sent to each of the USB card's gamepads (null: unplugged or never). */
  const sent = () => {
    const last: (number | null)[] = [null, null, null, null];
    for (const [name, n, bits] of port.calls) {
      if (name === "setPad") last[n as number] = bits as number;
      if (name === "unplugPad") last[n as number] = null;
    }
    return last;
  };
  const pick = (testid: string, value: string) => {
    const s = $(j.controllers, testid) as HTMLSelectElement;
    s.value = value;
    s.dispatchEvent(new Event("change"));
  };
  return { port, pads, j, sent, pick };
}

beforeEach(() => {
  prefs.remove("controllers");
  document.body.replaceChildren();
});

describe("a pad's buttons on the USB card", () => {
  test("by place (the default), by letter, and remapped: the PAD bits sent are the mapping's", () => {
    const { pads, j, sent, pick } = make();
    pads[0] = pad(0, SN30, [1]); // its right face button
    j.poll();
    expect(sent()[0]).toBe(PAD.A); // by place: A is on the right
    pick("ctl-face", "letter");
    j.poll();
    expect(sent()[0]).toBe(PAD.B); // by letter: the right one is B
    pick("ctl-map-east", String(PAD.START));
    pads[0] = pad(0, SN30, [1, 0, 12]);
    j.poll();
    expect(sent()[0]).toBe(PAD.START | PAD.A | PAD.UP); // remapped; the bottom one is A by letter; the d-pad as ever
    pick("ctl-map-up", "0"); // none
    j.poll();
    expect(sent()[0]).toBe(PAD.START | PAD.A);
    $(j.controllers, "ctl-reset").click();
    j.poll();
    expect(sent()[0]).toBe(PAD.A | PAD.B | PAD.UP); // by place, no remap
    expect(prefs.get("controllers")).toBe("{}"); // nothing left to keep
  });

  test("the picture lights the pressed buttons, each named for what it is on the card", () => {
    const { pads, j } = make();
    pads[0] = pad(0, SN30, [1]);
    j.poll();
    const picture = $(j.controllers, "ctl-picture");
    expect(picture.getAttribute("aria-label")).toBe("The gamepad: pressed A");
    const east = picture.querySelector('[data-button="east"]')!;
    expect(east.classList.contains("on")).toBe(true);
    expect(east.textContent).toBe("A");
    expect(picture.querySelector('[data-button="south"]')!.classList.contains("on")).toBe(false);
    pads[0] = pad(0, SN30);
    j.poll();
    expect(east.classList.contains("on")).toBe(false);
    expect(picture.getAttribute("aria-label")).toBe("The gamepad: nothing pressed");
  });

  test("mapPad: the left stick's directions, and each pressed button's target", () => {
    const s = defaultSetting();
    setTarget(s, "r2", PAD.START);
    expect(mapPad(s, ["r2", "north"], PAD.LEFT)).toBe(PAD.START | PAD.X | PAD.LEFT);
    expect(mapPad(s, ["l3", "home"])).toBe(0); // no default
    setTarget(s, "r2", 0);
    expect(s.remap).toEqual({}); // its default again
  });
});

describe("which pad is which", () => {
  test("two pads set to gamepads 1 and 2 in either order, through a reconnect and a reload", () => {
    const { pads, j, sent, pick } = make();
    pads[0] = pad(0, SN30, [0]);
    pads[1] = pad(1, XBOX, [3]);
    j.poll();
    expect(sent()).toEqual([PAD.B, PAD.X, null, null]); // the lowest free, as before
    expect($(j.controllers, "ctl-pad-1-meta").textContent).toBe("Gamepad 1 · Joystick 1");
    expect($(j.controllers, "ctl-pad-2-meta").textContent).toBe("Gamepad 2 · Joystick 2");
    $(j.controllers, "ctl-pad-2").click();
    pick("ctl-gamepad", "0"); // the Xbox pad to gamepad 1: they swap
    expect(sent()).toEqual([PAD.X, PAD.B, null, null]);
    expect($(j.controllers, "ctl-pad-1-meta").textContent).toBe("Gamepad 2 · Joystick 1");
    expect($(j.controllers, "ctl-pad-2-meta").textContent).toBe("Gamepad 1 · Joystick 2");

    // A reconnect: the Xbox pad goes, another takes gamepad 1, and the Xbox pad back has it again.
    pads[1] = null;
    j.poll();
    pads[2] = pad(2, "Other Pad (STANDARD GAMEPAD Vendor: 0001 Product: 0002)", [2]);
    j.poll();
    expect(sent()).toEqual([PAD.Y, PAD.B, null, null]);
    pads[1] = pad(1, XBOX, [3]);
    j.poll();
    expect(sent()).toEqual([PAD.X, PAD.B, PAD.Y, null]);

    // A reload: the same, whichever the browser lists first.
    const again = make();
    again.pads[0] = pad(0, XBOX, [3]);
    again.pads[1] = pad(1, SN30, [0]);
    again.j.poll();
    expect(again.sent()).toEqual([PAD.X, PAD.B, null, null]);

    // And back the other way; None leaves a pad without one.
    $(again.j.controllers, "ctl-pad-2").click(); // the SN30 Pro
    again.pick("ctl-gamepad", "0");
    expect(again.sent()).toEqual([PAD.B, PAD.X, null, null]);
    $(again.j.controllers, "ctl-pad-1").click(); // the Xbox pad
    again.pick("ctl-gamepad", "none");
    expect(again.sent()).toEqual([PAD.B, null, null, null]);
    expect($(again.j.controllers, "ctl-pad-1-meta").textContent).toBe("No gamepad · Joystick 1");
  });

  test("a joystick set for a pad: the other swaps to the free one", () => {
    const { pads, j, pick } = make();
    pads[0] = pad(0, SN30);
    pads[1] = pad(1, XBOX);
    j.poll();
    pick("ctl-joystick", "1"); // the first pad, chosen at first, to joystick 2
    expect($(j.controllers, "ctl-pad-1-meta").textContent).toBe("Gamepad 1 · Joystick 2");
    expect($(j.controllers, "ctl-pad-2-meta").textContent).toBe("Gamepad 2 · Joystick 1");
    expect(j.element.querySelector('[data-testid="joy1-meta"]')!.textContent).toBe("Gamepad: Xbox Wireless Controller");
  });

  test("without the USB card's gamepads (the OO-1), its joystick alone: no Gamepad picker or button mapping, and a pad's row names its joystick", () => {
    const port = new FakePort({ pads: false });
    const pads: (PadLike | null)[] = [pad(0, SN30)];
    const j = joysticks(port, () => pads);
    j.poll();
    const mapping = ["ctl-gamepad", "ctl-face", "ctl-picture", "ctl-map", "ctl-reset"];
    for (const id of mapping) expect(j.controllers.querySelector(`[data-testid="${id}"]`), id).toBe(null);
    expect($(j.controllers, "ctl-joystick")).not.toBe(null);
    expect($(j.controllers, "ctl-pad-1-meta").textContent).toBe("Joystick 1");
    port.caps.pads = true; // another machine opened: one with them
    j.connected();
    j.poll();
    for (const id of mapping) expect(j.controllers.querySelector(`[data-testid="${id}"]`), id).not.toBe(null);
    expect($(j.controllers, "ctl-pad-1-meta").textContent).toBe("Gamepad 1 · Joystick 1");
  });

  test("no pad: the section says how one shows", () => {
    const { j } = make();
    j.poll();
    expect($(j.controllers, "ctl-empty").hidden).toBe(false);
    expect($(j.controllers, "ctl-detail").children).toHaveLength(0);
  });
});

describe("the model", () => {
  test("pads alike are told apart by the order they came in, and keep their identity while there", () => {
    const ids = controllerIds<number>();
    expect(ids([[7, "Pad"], [3, "Pad"], [5, "Other"]])).toEqual(["Pad", "Pad #2", "Other"]);
    expect(ids([[3, "Pad"], [5, "Other"]])).toEqual(["Pad #2", "Other"]);
    expect(ids([[3, "Pad"], [9, "Pad"]])).toEqual(["Pad #2", "Pad"]);
  });

  test("numbers: a set one wins; the automatic keep theirs, else the lowest free; none has none", () => {
    const n = padNumbers<string>(2);
    expect(n.update(["a", "b", "c"], (id) => (id === "a" ? "none" : "auto"))).toEqual([]);
    expect([n.number("a"), n.number("b"), n.number("c")]).toEqual([null, 0, 1]);
    expect(n.update(["a", "b", "c"], (id) => (id === "a" ? 0 : "auto"))).toEqual([0]); // a takes b's 0; c keeps 1; b waits
    expect([n.number("a"), n.number("b"), n.number("c")]).toEqual([0, null, 1]);
  });

  test("settings that can't be read are the defaults", () => {
    prefs.set("controllers", "not json");
    expect(new ControllerSettings().ids()).toEqual([]);
    prefs.set("controllers", JSON.stringify({ P: { gamepad: -1, joystick: 1, face: "letter", map: { east: PAD.START } } }));
    const s = new ControllerSettings().get("P");
    expect(s).toEqual({ gamepad: "none", joystick: 1, face: "letter", remap: { east: PAD.START } });
  });
});
