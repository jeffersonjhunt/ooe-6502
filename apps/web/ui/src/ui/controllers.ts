/**
 * Settings' Controllers (ooe-6502 issue 65): which gamepad is which of the
 * OO-2's four and of the serial card's two joysticks, and what each of its
 * buttons is on the USB card's pad. The Mac app has the same model
 * (apps/mac/Kit/Controllers.swift); ui/joysticks.ts reads the pads through it.
 *
 * A pad is known by its identity: the browser's Gamepad.id, which carries
 * the vendor and product numbers where the browser puts them (Chrome:
 * "Name (STANDARD GAMEPAD Vendor: 045e Product: 02fd)"; Firefox:
 * "045e-02fd-Name"; Safari often the name alone), and no browser gives a
 * serial. So two pads of the same model are told apart only by the order
 * they came in: the first is its id, the second its id and " #2"
 * (controllerIds), each kept until it goes.
 *
 * Each identity may have a setting, remembered in this browser:
 *  - its gamepad, 1-4 or None, and its joystick, 1-2 or None; unset
 *    (automatic), the lowest free number, as before, kept until it goes
 *    (padNumbers). A number set here is the pad's whenever it is connected:
 *    an automatic pad holding it moves to the lowest free one. Setting a pad
 *    to a number another pad has (set to it, or holding it now) gives that
 *    one what this one had: the two swap.
 *  - its face buttons, by place as on a SNES-style pad (the default and the
 *    card's own set: A right, B below, X above, Y left) or by letter, as an
 *    Xbox-style pad prints them (A below, B right, X left, Y above);
 *  - a remap: any of its buttons to one of the card's (A, B, X, Y, L, R,
 *    Start, Select, the d-pad) or none. Reset to default puts back by place
 *    and no remap. The left stick past half way is always the d-pad.
 * A pad outside the standard mapping has its buttons by number (its maker's
 * order), the first eight the card's A, B, X, Y, L, R, Select and Start by
 * default, as before; by place or by letter is the standard mapping's.
 * The joysticks read the pad as before: the mapping is the gamepad's.
 */

import { PAD } from "../port/machine-port";
import { h, prefs } from "./dom";

/** A standard-mapping pad's buttons by place (W3C's numbering), or a button's number on any other pad ("b4"). */
export const STANDARD_BUTTONS = [
  "south", "east", "west", "north", "l1", "r1", "l2", "r2", "select", "start", "l3", "r3", "up", "down", "left", "right", "home",
] as const;

const TITLES: Record<string, string> = {
  south: "Bottom face button", east: "Right face button", west: "Left face button", north: "Top face button",
  l1: "Left shoulder", r1: "Right shoulder", l2: "Left trigger", r2: "Right trigger",
  select: "Select (back, view)", start: "Start (menu)", l3: "Left stick press", r3: "Right stick press",
  up: "D-pad up", down: "D-pad down", left: "D-pad left", right: "D-pad right", home: "Home",
};

/** A button's name in the remap table: by place, since the letters printed on pads differ. */
export const buttonTitle = (b: string): string => TITLES[b] ?? `Button ${Number(b.slice(1)) + 1}`;

/** The card's buttons a pad's can be, in the order offered. */
export const OO2_BUTTONS: readonly (readonly [number, string])[] = [
  [PAD.A, "A"], [PAD.B, "B"], [PAD.X, "X"], [PAD.Y, "Y"], [PAD.L, "L"], [PAD.R, "R"], [PAD.START, "Start"], [PAD.SELECT, "Select"],
  [PAD.UP, "Up"], [PAD.DOWN, "Down"], [PAD.LEFT, "Left"], [PAD.RIGHT, "Right"],
];

/** "A Start", or "" for nothing pressed. */
export const describeOO2 = (bits: number): string => OO2_BUTTONS.filter(([b]) => bits & b).map(([, n]) => n).join(" ");

export type Face = "place" | "letter";
/** A number set for a pad: "auto" (the lowest free), "none", or n from 0. */
export type Slot = "auto" | "none" | number;

export interface ControllerSetting {
  gamepad: Slot;
  joystick: Slot;
  face: Face;
  /** The buttons changed from their default, to the card's bits (0: none). */
  remap: Record<string, number>;
}

export const defaultSetting = (): ControllerSetting => ({ gamepad: "auto", joystick: "auto", face: "place", remap: {} });

const FIRST_EIGHT = [PAD.A, PAD.B, PAD.X, PAD.Y, PAD.L, PAD.R, PAD.SELECT, PAD.START];

/** A button's default on the card, with these face buttons. */
export function defaultTarget(button: string, face: Face): number {
  const byPlace: Record<string, number> = { east: PAD.A, south: PAD.B, north: PAD.X, west: PAD.Y };
  const byLetter: Record<string, number> = { south: PAD.A, east: PAD.B, west: PAD.X, north: PAD.Y };
  const rest: Record<string, number> = {
    l1: PAD.L, r1: PAD.R, select: PAD.SELECT, start: PAD.START, up: PAD.UP, down: PAD.DOWN, left: PAD.LEFT, right: PAD.RIGHT,
  };
  if (/^b\d+$/.test(button)) return FIRST_EIGHT[Number(button.slice(1))] ?? 0;
  return (face === "letter" ? byLetter : byPlace)[button] ?? rest[button] ?? 0;
}

/** What a button is on the card now. */
export const target = (s: ControllerSetting, button: string): number => s.remap[button] ?? defaultTarget(button, s.face);

/** A button to one of the card's (or 0, none); its default clears the change. */
export function setTarget(s: ControllerSetting, button: string, bits: number): void {
  if (bits === defaultTarget(button, s.face)) delete s.remap[button];
  else s.remap[button] = bits;
}

/** The card's bits for what is pressed, and the left stick's directions (PAD's low four bits). */
export function mapPad(s: ControllerSetting, pressed: Iterable<string>, stick = 0): number {
  let bits = stick & 0x0f;
  for (const b of pressed) bits |= target(s, b);
  return bits;
}

const isDefault = (s: ControllerSetting) => s.gamepad === "auto" && s.joystick === "auto" && s.face === "place" && Object.keys(s.remap).length === 0;

/** Every remembered pad's setting, by identity, kept in this browser (the prefs key "controllers"). */
export class ControllerSettings {
  private byId = new Map<string, ControllerSetting>();

  constructor(private readonly kept = true) {
    if (!kept) return;
    try {
      const saved = JSON.parse(prefs.get("controllers") ?? "{}") as Record<string, Record<string, unknown>>;
      for (const [id, d] of Object.entries(saved)) this.byId.set(id, ControllerSettings.read(d));
    } catch {
      /* none kept, or unreadable: the defaults */
    }
  }

  private static read(d: Record<string, unknown>): ControllerSetting {
    const slot = (v: unknown): Slot => (typeof v === "number" ? (v < 0 ? "none" : v) : "auto");
    const s = defaultSetting();
    s.gamepad = slot(d.gamepad);
    s.joystick = slot(d.joystick);
    s.face = d.face === "letter" ? "letter" : "place";
    for (const [b, bits] of Object.entries((d.map as Record<string, number>) ?? {})) if (typeof bits === "number") setTarget(s, b, bits & 0xfff);
    return s;
  }

  private save(): void {
    if (!this.kept) return;
    const out: Record<string, Record<string, unknown>> = {};
    for (const [id, s] of this.byId) {
      const d: Record<string, unknown> = {};
      if (s.gamepad !== "auto") d.gamepad = s.gamepad === "none" ? -1 : s.gamepad;
      if (s.joystick !== "auto") d.joystick = s.joystick === "none" ? -1 : s.joystick;
      if (s.face !== "place") d.face = s.face;
      if (Object.keys(s.remap).length) d.map = { ...s.remap };
      out[id] = d;
    }
    prefs.set("controllers", JSON.stringify(out));
  }

  /** A copy of a pad's setting. */
  get(id: string): ControllerSetting {
    const s = this.byId.get(id) ?? defaultSetting();
    return { ...s, remap: { ...s.remap } };
  }

  /** Change a pad's setting, and keep it (nothing kept for one at the defaults). */
  update(id: string, change: (s: ControllerSetting) => void): void {
    const s = this.get(id);
    change(s);
    if (isDefault(s)) this.byId.delete(id);
    else this.byId.set(id, s);
    this.save();
  }

  /** The remembered identities. */
  ids(): string[] {
    return [...this.byId.keys()];
  }

  /**
   * Gamepad or joystick `slot` for `id`, which has number `current` now (null: none). Another pad with that number,
   * set to it or holding it now (`holder`), gets what `id` had: its number now if it was automatic, else its setting.
   */
  assign(key: "gamepad" | "joystick", id: string, slot: Slot, current: number | null, holder: string | null = null): void {
    const had = this.get(id)[key];
    if (typeof slot === "number" && slot !== had) {
      const theirs: Slot = had === "auto" ? (current ?? "auto") : had;
      const others = new Set([...this.byId].filter(([, s]) => s[key] === slot).map(([o]) => o));
      if (holder !== null) others.add(holder);
      others.delete(id);
      for (const o of others) this.update(o, (s) => (s[key] = theirs));
    }
    this.update(id, (s) => (s[key] = slot));
  }
}

/** Each connected pad's identity, by its handle: its id, or its id and " #k" for the k-th alike, kept until it goes. */
export function controllerIds<H>() {
  let ids = new Map<H, string>();
  return (present: readonly (readonly [H, string])[]): string[] => {
    const here = new Set(present.map(([hd]) => hd));
    ids = new Map([...ids].filter(([hd]) => here.has(hd)));
    return present.map(([hd, name]) => {
      const had = ids.get(hd);
      if (had !== undefined) return had;
      const taken = new Set(ids.values());
      let id = name;
      for (let k = 2; taken.has(id); ++k) id = `${name} #${k}`;
      ids.set(hd, id);
      return id;
    });
  };
}

/**
 * The numbers of the USB card's gamepads (count 4) or the joysticks (2): a pad set to a number has it whenever it is
 * there (the first listed, if two are); the others (automatic) take the lowest free one and keep it until they go
 * or a set one comes for it; "none", no number. One with no number free waits.
 */
export function padNumbers<ID>(count: number) {
  let numbers = new Map<ID, number>();
  return {
    number: (id: ID): number | null => numbers.get(id) ?? null,
    /** The pads there are now, and each one's setting. @returns the numbers that went from their pad, lowest first */
    update(present: readonly ID[], slot: (id: ID) => Slot = () => "auto"): number[] {
      const next = new Map<ID, number>();
      const taken = () => new Set(next.values());
      for (const id of present) {
        const s = slot(id);
        if (typeof s === "number" && s >= 0 && s < count && !taken().has(s)) next.set(id, s);
      }
      for (const id of present) {
        const had = numbers.get(id);
        if (!next.has(id) && slot(id) !== "none" && had !== undefined && !taken().has(had)) next.set(id, had);
      }
      for (const id of present) {
        if (next.has(id) || slot(id) === "none") continue;
        const free = [...Array(count).keys()].find((n) => !taken().has(n));
        if (free === undefined) break;
        next.set(id, free);
      }
      const gone = [...numbers].filter(([id, n]) => next.get(id) !== n).map(([, n]) => n);
      numbers = next;
      return gone.sort((a, b) => a - b);
    },
  };
}

/** A connected pad, as the pane shows it. */
export interface ControllerInfo {
  id: string;
  name: string;
  /** Its buttons: the standard mapping's by place, else by number. */
  buttons: readonly string[];
  standard: boolean;
  gamepad: number | null;
  joystick: number | null;
  pressed: ReadonlySet<string>;
  /** What the USB card's gamepad has from it now. */
  bits: number;
}

/** "Gamepad 1 · Joystick 2"; without the USB card's gamepads (the OO-1), the joystick alone. */
const summary = (c: ControllerInfo, pads: boolean) => {
  const n = c.joystick === null ? null : c.joystick + 1;
  if (!pads) return n === null ? "No joystick" : `Joystick ${n}`;
  return `${c.gamepad === null ? "No gamepad" : `Gamepad ${c.gamepad + 1}`} · ${n === null ? "no joystick" : `Joystick ${n}`}`;
};

const SVG = "http://www.w3.org/2000/svg";
const svg = (tag: string, attrs: Record<string, string | number>) => {
  const e = document.createElementNS(SVG, tag);
  for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, String(v));
  return e;
};
const SHORT: Record<number, string> = { [PAD.SELECT]: "Sel", [PAD.START]: "Sta", [PAD.UP]: "↑", [PAD.DOWN]: "↓", [PAD.LEFT]: "←", [PAD.RIGHT]: "→" };
const shortName = (bits: number) => SHORT[bits] ?? OO2_BUTTONS.find(([b]) => b === bits)?.[1] ?? "";

/** The standard pad's picture: where each button is, [x, y, w, h, round]. */
const KEYS: Record<string, readonly [number, number, number, number, boolean]> = {
  l1: [55, 5, 70, 18, false], l2: [145, 5, 40, 18, false], r2: [215, 5, 40, 18, false], r1: [275, 5, 70, 18, false],
  up: [72, 59, 26, 26, false], down: [72, 111, 26, 26, false], left: [46, 85, 26, 26, false], right: [98, 85, 26, 26, false],
  select: [148, 90, 44, 16, false], start: [208, 90, 44, 16, false], home: [189, 119, 22, 22, true],
  north: [300, 55, 30, 30, true], south: [300, 113, 30, 30, true], west: [271, 84, 30, 30, true], east: [329, 84, 30, 30, true],
};

/**
 * The Controllers section: the connected pads (a button each, its gamepad and joystick beneath its name), then the
 * chosen one's gamepad, joystick and face buttons, its picture (the buttons light while pressed, each named for
 * what it is on the card), the remap table and Reset to default. `assign` and `settings` are the pads' (joysticks.ts).
 * `hasPads`: whether the machine has the USB card's gamepads; without them (the OO-1) a pad's row names its joystick
 * alone and its detail is the Joystick picker only: no Gamepad picker, face buttons, picture, remap table or Reset.
 */
export function controllersPanel(
  settings: ControllerSettings,
  assign: (key: "gamepad" | "joystick", id: string, slot: Slot) => void,
  hasPads: () => boolean = () => true,
) {
  let pads: ControllerInfo[] = [];
  let chosen: string | null = null;
  /** What was last drawn: the machine's gamepads, and each pad's identity and numbers. */
  let shown = "";
  const list = h("div", { class: "ctl-list", role: "group", "aria-label": "Connected gamepads", "data-testid": "ctl-list" });
  const empty = h("p", { class: "row-note ctl-empty", "data-testid": "ctl-empty" }, "No gamepad connected. Press a button on one and it shows here.");
  const detail = h("div", { class: "ctl-detail", "data-testid": "ctl-detail" });
  const note = h(
    "p",
    { class: "ctl-note" },
    "Each is remembered in this browser by the pad, as the browser names it (with its vendor and product numbers where it gives them; no browser gives a serial number, so pads alike go by the order they came in). One not set here takes the lowest free number.",
  );
  const element = h("div", { class: "row-wrap ctl", "data-testid": "controllers" }, list, empty, detail, note);

  const select = (label: string, testid: string, options: [string, string][], value: string, onPick: (v: string) => void) => {
    const s = h("select", { "aria-label": label, "data-testid": testid }, ...options.map(([v, t]) => h("option", { value: v }, t)));
    s.value = value;
    s.addEventListener("change", () => onPick(s.value));
    return s;
  };
  const slotOptions = (count: number, now: number | null): [string, string][] => [
    ["auto", `Automatic (${now === null ? "none free" : now + 1})`],
    ...[...Array(count).keys()].map((n): [string, string] => [String(n), String(n + 1)]),
    ["none", "None"],
  ];
  const slotOf = (v: string): Slot => (v === "auto" || v === "none" ? v : Number(v));

  let picture: SVGSVGElement | null = null;
  const lights = new Map<string, Element>();
  const dots = new Map<string, HTMLElement>();

  const render = () => {
    list.replaceChildren(
      ...pads.map((c, i) => {
        const b = h(
          "button",
          { type: "button", class: "ctl-pad", "aria-pressed": String(c.id === chosen), "data-testid": `ctl-pad-${i + 1}` },
          h("span", { class: "name" }, c.name),
          h("span", { class: "meta", "data-testid": `ctl-pad-${i + 1}-meta` }, summary(c, hasPads())),
        );
        b.addEventListener("click", () => {
          chosen = c.id;
          render();
        });
        return b;
      }),
    );
    empty.hidden = pads.length > 0;
    const c = pads.find((p) => p.id === chosen);
    lights.clear();
    dots.clear();
    picture = null;
    if (!c) {
      detail.replaceChildren();
      return;
    }
    const s = settings.get(c.id);
    const change = (f: (s: ControllerSetting) => void) => {
      settings.update(c.id, f);
      render();
    };
    const picks = h("div", { class: "ctl-picks" });
    const withPads = hasPads();
    if (withPads)
      picks.append(h("label", {}, "Gamepad ", select("Gamepad", "ctl-gamepad", slotOptions(4, c.gamepad), String(s.gamepad), (v) => assign("gamepad", c.id, slotOf(v)))));
    picks.append(
      h("label", {}, "Joystick ", select("Joystick", "ctl-joystick", slotOptions(2, c.joystick), String(s.joystick), (v) => assign("joystick", c.id, slotOf(v)))),
    );
    const stickNote = h("p", { class: "ctl-note" }, "The left stick is always the d-pad. The joysticks read the pad as before: the d-pad or the left stick, any face button fire.");
    // Without the USB card's gamepads (the OO-1) the button mapping does nothing: its joystick assignment alone.
    if (!withPads) {
      detail.replaceChildren(picks, stickNote);
      light(c);
      return;
    }
    if (c.standard)
      picks.append(
        h(
          "label",
          {},
          "Face buttons ",
          select("Face buttons", "ctl-face", [["place", "By place (SNES: A right, B below)"], ["letter", "By letter (Xbox: A below, B right)"]], s.face, (v) =>
            change((x) => (x.face = v as Face)),
          ),
        ),
      );
    const parts: Node[] = [picks];
    if (c.standard) {
      picture = svg("svg", { viewBox: "0 0 400 150", role: "img", class: "ctl-picture", "data-testid": "ctl-picture" }) as SVGSVGElement;
      picture.append(svg("rect", { x: 10, y: 22, width: 380, height: 125, rx: 62, class: "ctl-body" }));
      for (const [b, [x, y, w, hh, round]] of Object.entries(KEYS)) {
        const g = svg("g", { class: "ctl-key", "data-button": b });
        g.append(svg("rect", { x, y, width: w, height: hh, rx: round ? w / 2 : 5 }));
        const t = svg("text", { x: x + w / 2, y: y + hh / 2 + 4, "text-anchor": "middle" });
        t.textContent = shortName(target(s, b));
        g.append(t);
        picture.append(g);
        lights.set(b, g);
      }
      parts.push(picture);
    }
    const rows = c.buttons.map((b) => {
      const dot = h("span", { class: "led disk-led", "aria-hidden": "true" });
      dots.set(b, dot);
      const pick = select(
        `${buttonTitle(b)} is`,
        `ctl-map-${b}`,
        [...OO2_BUTTONS.map(([bits, n]): [string, string] => [String(bits), n]), ["0", "None"]],
        String(target(s, b)),
        (v) => change((x) => setTarget(x, b, Number(v))),
      );
      return h("tr", {}, h("td", {}, dot, " ", buttonTitle(b)), h("td", {}, pick));
    });
    const table = h(
      "table",
      { class: "ctl-map", "data-testid": "ctl-map" },
      h("thead", {}, h("tr", {}, h("th", {}, "Its button"), h("th", {}, "On the OO-2's gamepad"))),
      h("tbody", {}, ...rows),
    );
    const reset = h("button", { type: "button", class: "tbtn", "data-testid": "ctl-reset" }, "Reset to default");
    reset.addEventListener("click", () => change((x) => ((x.face = "place"), (x.remap = {}))));
    parts.push(table, stickNote, reset);
    detail.replaceChildren(...parts);
    light(c);
  };

  /** The live part: lit buttons and what the card has. */
  const light = (c: ControllerInfo) => {
    for (const [b, g] of lights) g.classList.toggle("on", c.pressed.has(b));
    for (const [b, d] of dots) d.classList.toggle("on", c.pressed.has(b));
    picture?.setAttribute("aria-label", `The gamepad: ${c.bits ? `pressed ${describeOO2(c.bits)}` : "nothing pressed"}`);
    detail.dataset.pressed = describeOO2(c.bits);
  };

  return {
    element,
    /** The pads there are now: redrawn when which or their numbers change, else only the lights. */
    show(now: ControllerInfo[]) {
      const shape = `${hasPads()}\n\n` + now.map((c) => `${c.id}\n${c.gamepad}\n${c.joystick}`).join("\n\n");
      const changed = shape !== shown;
      shown = shape;
      pads = now;
      if (!pads.some((c) => c.id === chosen)) chosen = pads[0]?.id ?? null;
      if (changed) render();
      else {
        const c = pads.find((p) => p.id === chosen);
        if (c) light(c);
      }
    },
  };
}
