/**
 * The OO-1 workbench page: the toolbar, the CRT monitor, the status strip,
 * the front panel in its rack, and the right-hand drawer that Settings and
 * the debugger share (ui/drawer.ts). Everything talks to the machine
 * through one MachinePort.
 *
 * The monitor shows the screen and its input select: Terminal (the serial
 * terminal, the Text scene) or Display (the video card: the VGA scene, or
 * the Apple II scene in Apple II mode). It follows the machine
 * (ui/screen.ts): into Apple II mode, or a picture of a program's own on
 * the video card, and it switches to Display; back out, and to Terminal.
 * The strip under it has the machine's state and what is loaded; the
 * media themselves (the ROMs, the Disk II's drives, the SD card, a .sid
 * tune) are in Settings, with the joysticks, the phosphor and the credits.
 *
 * Built with VITE_HOME_URL set, the back link goes to that page. Built with
 * VITE_CATALOG_BASE set (the assets site's catalogs/), the media rows have
 * Catalog… (ui/catalog.ts); on this computer, ?catalog=URL sets it too.
 *
 * The page is one machine's, chosen at build time (VITE_MACHINE, src/machine.ts): the OO-1's, or the OO-2's. It
 * builds only what that machine's profile names: on the OO-2 there is no BIOS row, Apple II mode, Disk II or
 * catalog, and the front panel is 24 bits wide. On the OO-2 OODOS's debug lines (2.14's debug channel) are taken out
 * of COM1's bytes before the Terminal has them, to the debugger's Debug tab (src/debug/).
 *
 * On the OO-2 the Terminal is an xterm (crt/terminal.ts, ooe-6502 issue 64), for OODOS 2.14's full-screen programs on
 * COM1: its answers to OODOS's questions (its size, 80x30; the cursor's place) go back on COM1; the keys a terminal
 * sends (xtermKeyBytes: the arrows, Home, End, Insert, Delete, the page keys, F1-F12, Alt as Escape first), so F6 is
 * the machine's there and Ctrl+F6 leaves the screen; the mouse's reports while a program asks for them (a click, a
 * drag, the wheel on the cells); and Send Break, a break on COM1's line (Pause, Ctrl+Break, or Cmd+. on a Mac), which
 * OODOS takes as Break for COM1's program. The label under the screen says the terminal's character set, colours and
 * mouse.
 */

import "@fontsource/inter/400.css";
import "@fontsource/inter/500.css";
import "@fontsource/inter/600.css";
import "@fontsource/inter/800.css";
import "@fontsource/jetbrains-mono/400.css";
import "@fontsource/jetbrains-mono/600.css";
import "@fontsource/vt323/400.css";
import "./styles/base.css";
import "./styles/crt.css";
import "./styles/panel.css";
import "./styles/debugger.css";
import "./styles/drawer.css";

import { Crt, PHOSPHORS, type Scene } from "./crt/crt";
import { IS_MAC, keyBytes, leavesScreen, mouseBytes, pasteBytes, xtermKeyBytes, type MouseReport } from "./crt/keyboard";
import { keyStrip } from "./crt/key-strip";
import { screenKeys } from "./crt/screen-keys";
import { typeText, UsbKeyboard } from "./crt/usb-keyboard";
import { Terminal } from "./crt/terminal";
import { mhz, type FrameState, type MachinePort } from "./port/machine-port";
import { coreUrl, WasmPort } from "./port/wasm-port";
import { BEST_IN, chromium } from "./ui/browser";
import { focusStop, h, prefs, segmented } from "./ui/dom";
import { debuggerPane } from "./debugger/pane";
import { DebugLog, DebugSplitter, frameAt } from "./debug/channel";
import { debugView } from "./debug/view";
import { frontPanel } from "./panel/panel";
import { PanelState } from "./ui/panel-state";
import { toolbar } from "./ui/toolbar";
import { appleBar } from "./ui/apple-bar";
import { biosRow, keptBios, yoursLoaded } from "./ui/bios";
import { diskBar } from "./ui/disk-bar";
import { browserDiskStore } from "./ui/disk-store";
import { catalog as makeCatalog, catalogBase } from "./ui/catalog";
import { drawer, OVERLAY } from "./ui/drawer";
import { fitWidth } from "./ui/fit";
import { machineSource, ScreenFollow, type Screen } from "./ui/screen";
import { cpu1Row, phosphorPicker, settingsPanel, type SettingsSection } from "./ui/settings";
import { statusStrip } from "./ui/status-strip";
import { Speaker } from "./audio/speaker";
import { MACHINE } from "./machine";
import { soundButton } from "./ui/sound-button";
import { fetchDemoCard, fetchPublishedCard, sdBar } from "./ui/sd-bar";
import { sidBar } from "./ui/sid-bar";
import { joysticks } from "./ui/joysticks";

const TERMINAL_LABEL = "Terminal: click and type. F6 leaves the screen";
/** The OO-2's: an xterm on COM1, whose F6 is the machine's. */
const XTERM_LABEL = `Terminal on COM1: click and type. ${IS_MAC ? "Cmd+." : "Pause"} sends a break. Ctrl+F6 leaves the screen`;

function statusText(f: FrameState, clockLabel: string): string {
  if (!f.powered) return "POWER OFF";
  if (f.stopped) return "STOPPED (STP)";
  if (f.halted) return "HALTED";
  return `RUNNING · ${clockLabel}`;
}

/**
 * The terminal reads a keyboard; a touch screen brings up none for it. Say
 * so on a device with no fine pointer, once, rather than look broken.
 */
function touchNote(): HTMLElement[] {
  if (!matchMedia("(pointer: coarse)").matches || matchMedia("(any-pointer: fine)").matches) return [];
  if (prefs.get("touch-note") === "seen") return [];
  const ok = h("button", { class: "tbtn", type: "button" }, "OK");
  const note = h(
    "p",
    { class: "touch-note", role: "note", "data-testid": "touch-note" },
    "The terminal needs a keyboard: on a tablet, connect one. The front panel and the debugger work by touch.",
    ok,
  );
  ok.addEventListener("click", () => {
    prefs.set("touch-note", "seen");
    note.remove();
  });
  return [note];
}

/**
 * The emulator is tested in full on Chromium, and on WebKit as a best effort: say so, once, in any other
 * browser, as the touch note does.
 */
function browserNote(): HTMLElement[] {
  if (chromium(navigator) || prefs.get("browser-note") === "seen") return [];
  const ok = h("button", { class: "tbtn", type: "button" }, "OK");
  const note = h("p", { class: "touch-note", role: "note", "data-testid": "browser-note" }, BEST_IN, ok);
  ok.addEventListener("click", () => {
    prefs.set("browser-note", "seen");
    note.remove();
  });
  return [note];
}

/**
 * Whether the page starts the machine on. Off: the visitor's turn of the key is the cold start, and the click a
 * browser waits for before it plays sound, so the boot splash's tune is heard. The panel's key and the port both
 * start from this.
 */
const START_ON = MACHINE.startOn;
const ROWS = MACHINE.rows;

function start(root: HTMLElement, port: MachinePort): void {
  const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)").matches;
  const overlay = matchMedia(OVERLAY);
  const terminal = new Terminal();
  terminal.xterm = MACHINE.cpuBits === 24; // OODOS 2.14's full-screen programs on COM1 want an xterm
  const panel = new PanelState(port, MACHINE.panelBits);
  // The switches stay where they were left; the key starts at OFF (ui/panel-state.ts), as the port does (START_ON).
  panel.restore({ swr: Number(prefs.get("swr") ?? 0) || 0, key: START_ON ? "run" : "off" });
  // The OO-2's: OODOS's debug lines (2.14's debug channel) taken out of COM1's bytes, to the debugger's Debug tab.
  const debugLog = MACHINE.cpuBits === 24 ? new DebugLog() : null;
  const splitter = debugLog ? new DebugSplitter() : null;
  let key = panel.switches.key;
  panel.onChange((sw) => {
    prefs.set("swr", String(sw.swr));
    if (key === "off" && sw.key !== "off") {
      terminal.clear(); // power on: a fresh screen
      splitter?.reset();
    }
    key = sw.key;
  });

  const canvas = h("canvas", { "aria-hidden": "true" });
  const crt = new Crt(canvas, terminal, { reducedMotion });

  const debugTab = debugLog ? debugView(debugLog, { save: (name, text) => download(name, new TextEncoder().encode(text)) }) : undefined;
  const dbg = debuggerPane(port, { wide: MACHINE.cpuBits === 24, debug: debugTab });
  const speaker = new Speaker(port);
  const sound = soundButton(speaker, port.caps.audio && typeof AudioWorkletNode !== "undefined");
  // The site's catalog, if the build has one: nothing is fetched until Settings opens.
  const base = ROWS.catalog ? catalogBase(import.meta.env.VITE_CATALOG_BASE as string | undefined, location) : null;
  const cat = base ? makeCatalog({ base, host: location.hostname }) : null;
  const tune = sidBar(port, {
    soundOn: () => !speaker.on && (void sound.turnOn(), true),
    soundOff: () => sound.turnOff(),
    catalog: cat?.button,
  });
  const bar = toolbar(port, panel, {
    sound: sound.element,
    home: (import.meta.env.VITE_HOME_URL as string | undefined) || undefined,
  });
  const phosphor = phosphorPicker((p) => {
    crt.setPhosphor(p);
    document.documentElement.style.setProperty("--halo", PHOSPHORS[p].halo);
  });

  // While the machine is off (as the page starts it), the dark screen says how to turn it on.
  const powerHint = h(
    "div",
    { class: "power-hint", id: "power-hint", "data-testid": "power-hint", hidden: true },
    h("strong", {}, "Turn the key to RUN"),
    h("span", {}, `on the front panel, to power the ${MACHINE.name} on`),
  );
  // The screen as text, for screen readers and tests.
  const mirror = h("pre", { class: "sr-only", role: "log", "aria-live": "polite", "data-testid": "crt-text" });
  const glass = h(
    "div",
    {
      class: "mon-glass",
      tabindex: "0",
      role: "application",
      "aria-label": terminal.xterm ? XTERM_LABEL : TERMINAL_LABEL,
      "data-testid": "crt",
      "data-scene": "text",
    },
    canvas,
    h("div", { class: "halo" }),
    h("div", { class: "scan" }),
    h("div", { class: "vign" }),
    h("div", { class: "gl" }),
    powerHint,
  );
  // The keyboard is the serial terminal's on Terminal, and the USB card's on
  // Display: a monitor and a USB keyboard are a whole computer. The mouse is
  // the card's on VGA.
  // The serial card's joysticks: gamepads, and keys while Settings' Keys switch is on (ui/joysticks.ts).
  const sticks = joysticks(port, undefined, { open: (from) => openSettings("joysticks", from) });
  let scene: Scene = "text";
  const usbKeys = new UsbKeyboard((usage, down) => port.sendKey(usage, down), undefined, () => port.usbCapsLock());
  const onUsb = () => scene !== "text" && port.caps.usb;
  const onMouse = () => scene === "vga" && port.caps.usb;
  // The joysticks' keys, the USB keyboard's or the terminal's (crt/screen-keys.ts).
  const keys = screenKeys({
    sticks,
    usb: usbKeys,
    onUsb,
    serial: (bytes) => port.sendSerial(bytes),
    serialBytes: (k) => (terminal.xterm ? xtermKeyBytes(k, terminal.appCursor) : keyBytes(k)),
  });
  // The xterm's Send Break: Pause (Ctrl+Break is Cancel), or Cmd+. on a Mac, which has no Pause key.
  const sendsBreak = (e: KeyboardEvent) =>
    scene === "text" && terminal.xterm && (e.key === "Pause" || e.key === "Cancel" || (IS_MAC && e.metaKey && e.key === "."));
  // Tab and Escape are the machine's, so F6 is the way off the screen by keyboard; on Display's VGA picture, where F6
  // is the USB keyboard's (GW-BASIC's soft key), Ctrl+F6 or the key strip's Leave (crt/keyboard.ts, key-strip.ts).
  // Apple II mode keeps F6: the IIe's keyboard has none.
  const leave = (way: 1 | -1) => {
    if (!focusStop(glass, way)) glass.blur();
  };
  glass.addEventListener("keydown", (e) => {
    if (sendsBreak(e)) {
      e.preventDefault();
      if (!e.repeat) port.sendSerialBreak();
      return;
    }
    const way = leavesScreen(e, onMouse() || (scene === "text" && terminal.xterm));
    if (way) {
      e.preventDefault();
      return leave(way);
    }
    if (keys.down(e)) e.preventDefault();
  });
  glass.addEventListener("keyup", (e) => {
    if (keys.up(e)) e.preventDefault();
  });
  glass.addEventListener("blur", () => (usbKeys.releaseAll(), sticks.releaseKeys()));
  // The key strip under the screen, on Display: F1-F10 and Ins, for keys a browser or a Mac keeps (crt/key-strip.ts);
  // and on the OO-2, Break, OODOS 2.x's, which a Mac has no key for.
  const keyRow = keyStrip({
    breakKey: MACHINE.breakKey,
    tap: (usage, mods) => usbKeys.tap(usage, mods),
    leave: () => leave(1),
    focus: () => {
      if (document.activeElement !== glass) glass.focus();
    },
  });
  window.addEventListener("blur", () => (usbKeys.releaseAll(), sticks.releaseKeys()));

  // The USB mouse, on VGA: where the pointer is on the picture, in its 640x480.
  const vgaPoint = (e: MouseEvent) => {
    const r = canvas.getBoundingClientRect();
    return { x: Math.floor(((e.clientX - r.left) / r.width) * 640), y: Math.floor(((e.clientY - r.top) / r.height) * 480) };
  };
  const BUTTONS = (b: number) => b & 7; // the DOM's left, right, middle bits are HID's
  // With the mouse in absolute mode a program draws its own pointer from it (OOUI does), under the host's: the
  // host's is hidden over the screen then (crt.css, data-pointer), so one pointer shows.
  // The xterm's mouse, on Terminal while a program asks for its reports: the cell under it, the button held.
  let held: number | null = null;
  let heldAt = { col: -1, row: -1 };
  const termMouse = (e: MouseEvent): boolean => {
    if (scene !== "text" || !terminal.xterm || terminal.mouse === 0 || e.shiftKey) {
      held = null;
      return false;
    }
    const { x, y } = vgaPoint(e);
    const at = { col: Math.min(79, Math.max(0, Math.floor(x / 8))), row: Math.min(29, Math.max(0, Math.floor(y / 16))) };
    const mods = { alt: e.altKey, ctrl: e.ctrlKey };
    const send = (r: MouseReport) => {
      const bytes = mouseBytes(r, terminal.mouse, terminal.mouseSgr);
      if (bytes) port.sendSerial(bytes);
    };
    const button = e.button === 1 ? 1 : e.button === 2 ? 2 : 0;
    if (e.type === "mousedown") {
      held = button;
      send({ button, kind: "press", ...at, ...mods });
    } else if (e.type === "mouseup" && held !== null) {
      send({ button: held, kind: "release", ...at, ...mods });
      held = null;
    } else if (e.type === "mousemove" && held !== null && (at.col !== heldAt.col || at.row !== heldAt.row)) {
      send({ button: held, kind: "drag", ...at, ...mods });
    }
    heldAt = at;
    return true;
  };
  const mouse = (e: MouseEvent) => {
    if (termMouse(e)) {
      if (e.type === "mousedown") e.preventDefault(); // no text selection; the keys stay on the screen
      if (e.type === "mousedown") glass.focus();
      return;
    }
    const machine = onMouse();
    if (machine) port.sendMouse({ ...vgaPoint(e), buttons: BUTTONS(e.buttons) });
    if (machine && port.mouseAbsolute()) glass.dataset.pointer = "machine";
    else delete glass.dataset.pointer;
  };
  for (const type of ["mousemove", "mousedown", "mouseup"] as const) glass.addEventListener(type, mouse);
  glass.addEventListener(
    "wheel",
    (e) => {
      if (scene === "text" && terminal.xterm && terminal.mouse !== 0 && e.deltaY !== 0) {
        e.preventDefault();
        const { x, y } = vgaPoint(e);
        const bytes = mouseBytes({ button: e.deltaY < 0 ? 64 : 65, kind: "press", col: Math.min(79, Math.floor(x / 8)), row: Math.min(29, Math.floor(y / 16)) }, terminal.mouse, terminal.mouseSgr);
        if (bytes) port.sendSerial(bytes);
        return;
      }
      if (!onMouse()) return;
      e.preventDefault();
      port.sendMouse({ wheel: Math.sign(e.deltaY) });
    },
    { passive: false },
  );
  glass.addEventListener("contextmenu", (e) => {
    if (onMouse() || (scene === "text" && terminal.mouse !== 0)) e.preventDefault(); // the right button is the machine's
  });
  // A paste is typed on whichever keyboard the screen has: on the USB one,
  // its card holds each character until the machine has taken the last, so
  // a long one takes a while, and Stop typing drops the rest.
  let pasting = false;
  const stopTyping = h(
    "button",
    { class: "tbtn sm stop-typing", type: "button", hidden: true, title: "What the paste has not typed yet is dropped", "data-testid": "stop-typing" },
    "Stop typing",
  );
  stopTyping.addEventListener("click", () => {
    port.stopTyping();
    usbKeys.releaseAll();
    pasting = false;
    stopTyping.hidden = true;
    glass.focus();
  });
  glass.addEventListener("paste", (e) => {
    e.preventDefault();
    const text = e.clipboardData?.getData("text") ?? "";
    if (onUsb()) {
      usbKeys.releaseAll();
      typeText(text, (usage, down) => port.sendKey(usage, down), port.usbCapsLock());
      pasting = true;
    } else port.sendSerial(pasteBytes(text));
  });

  // The screen: Terminal or Display, following the machine (ui/screen.ts).
  // Display is the Apple II scene in Apple II mode, VGA otherwise.
  let apple = false;
  const saved: Screen = prefs.get("screen") === "display" ? "display" : "terminal";
  const follow = new ScreenFollow(saved, "terminal", { keep: (s) => prefs.set("screen", s), forget: () => prefs.remove("screen") });
  const sceneFor = (s: Screen): Scene => (s === "terminal" ? "text" : apple ? "apple" : "vga");
  const monLabel = h("span", { class: "lbl mon-label", "data-testid": "mon-label" });
  // The xterm's state under the screen, as the Mac app's COM1 window's status bar says it.
  const termText = () =>
    `TERMINAL · COM1 · UTF-8 · 16 COLOURS · MOUSE ${terminal.mouse ? "ON" : "OFF"}${terminal.title ? ` · ${terminal.title.toUpperCase()} HAS COM1` : terminal.alternate ? " · A FULL-SCREEN PROGRAM HAS COM1" : ""}`;
  let vgaSize = "640×480"; // the video card's frame: 640x480, or its screen mode's (the OO-2's 800x600)
  const monText = (s: Scene) =>
    s === "text" ? (terminal.xterm ? termText() : "TERMINAL · THE SERIAL LINE") : `${s === "apple" ? "DISPLAY · APPLE IIe 560×384" : `DISPLAY · VGA ${vgaSize}`} · US KEYBOARD`;
  // The video card's frames are copied out only while its scene is showing.
  const showScene = (s: Scene) => {
    if (s !== scene) usbKeys.releaseAll();
    scene = s;
    glass.setAttribute(
      "aria-label",
      !onUsb()
        ? terminal.xterm
        ? XTERM_LABEL
        : TERMINAL_LABEL
        : s === "apple"
          ? "Apple IIe screen: click and type on the USB keyboard, a US layout. F6 leaves the screen"
          : "VGA screen: click and type on the USB keyboard, a US layout. Ctrl+F6, or Leave under the screen, leaves the screen",
    );
    keyRow.show(onMouse());
    crt.setScene(s);
    glass.dataset.scene = s;
    port.watchVideo(s !== "text");
    if (s === "text") crt.clearVideo();
    monLabel.textContent = monText(s);
    // The USB card makes characters from the keys as a US keyboard has them, as a real OO-1's does; the serial
    // terminal takes the browser's, in the visitor's own layout.
    monLabel.title = s === "text" ? "Your keyboard types in its own layout" : MACHINE.keyboardNote;
  };
  const screens = segmented<Screen>(
    "Screen",
    [
      { value: "terminal", text: "Terminal", title: "The serial terminal" },
      {
        value: "display",
        text: "Display",
        title: ROWS.appleRoms
          ? "The video card: VGA 640x480, or the IIe's picture in Apple II mode; its keyboard is the USB card's, a US layout"
          : "The video card: VGA 640x480; its keyboard is the USB card's, a US layout",
      },
    ],
    follow.screen,
    (s) => {
      follow.pick(s);
      applyScreen();
      glass.focus(); // the keyboard back on the screen, off the switch
    },
  );
  screens.element.dataset.testid = "screen-switch";
  const applyScreen = () => {
    screens.select(follow.screen);
    if (sceneFor(follow.screen) !== scene || !monLabel.textContent) showScene(sceneFor(follow.screen));
  };
  applyScreen();

  const appleRoms = ROWS.appleRoms
    ? appleBar(port, {
        started: () => {
          follow.follow("display"); // the Apple's picture, without waiting for the frame that says so
          applyScreen();
          glass.focus(); // the IIe's keyboard
        },
        typed: () => glass.focus(),
        catalog: cat?.button,
      })
    : null;
  const download = (name: string, bytes: Uint8Array) => {
    const url = URL.createObjectURL(new Blob([new Uint8Array(bytes)], { type: "application/octet-stream" }));
    const a = h("a", { href: url, download: name });
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 10_000);
  };
  /** Settings at a section; `from`: what opened it, where focus goes back to (else the toolbar's button). */
  const openSettings = (at: SettingsSection, from?: HTMLElement) => {
    const head = settings.at(at);
    drawer_.show("settings", { at: head, from });
    drawer_.element.scrollTop = head.offsetTop - 12; // the drawer scrolls, not the page
  };
  const store = browserDiskStore();
  const drives = ROWS.disk && appleRoms ? [0, 1].map((d) => diskBar(port, store, download, { bootNeeds: appleRoms.bootNeeds, open: (from) => openSettings("disk", from), catalog: cat?.button }, d)) : [];
  const card = sdBar(port, download, window, { open: (from) => openSettings("sd", from), catalog: cat?.button, hint: MACHINE.sdHint });
  const bios = ROWS.bios ? biosRow(() => location.reload(), {
    atRisk: () => {
      const sd = card.unsaved();
      return [
        ...(sd ? [`the SD card's writes to ${sd} aren't saved (Save keeps them)`] : []),
        ...drives.flatMap((d, i) => (d.busy() ? [`drive ${i + 1} is at work, and what it writes may be lost`] : [])),
      ];
    },
    leaving: () => card.waive(),
    open: (from) => openSettings("roms", from),
    catalog: cat?.button,
  }) : null;
  const cpu1 = MACHINE.cpuBits === 24 ? cpu1Row(port) : null; // the OO-2's: the dual-816 card's CPU 1 (ooe-6502 issue 114)
  const settings = settingsPanel({
    roms: [...(bios ? [bios.element] : []), ...(appleRoms ? [appleRoms.element] : [])],
    drives: drives.map((d) => d.element),
    sd: card.element,
    sound: tune.element,
    joysticks: sticks.element,
    controllers: sticks.controllers,
    phosphor,
    cpu1: cpu1?.element,
  });
  settings.show("joysticks", ROWS.joysticks && port.caps.joysticks); // false until the machine is open
  settings.show("controllers", ROWS.joysticks && port.caps.joysticks);
  settings.show("roms", !!(bios || appleRoms)); // the OO-2's page has neither
  settings.show("disk", drives.length > 0);
  settings.show("sd", ROWS.sd);
  settings.show("sound", ROWS.sid);
  if (cat) settings.element.append(cat.sheet);

  const monitor = h("div", { class: "mon" }, glass, keyRow.element, h("div", { class: "mon-foot" }, monLabel, screens.element));
  const strip = statusStrip({
    pills: [...drives.map((d) => d.pill), card.pill, tune.pill],
    trailing: [sticks.pill, ...(bios ? [bios.quiet] : []), stopTyping, ...(appleRoms ? [appleRoms.resets] : [])],
    load: (from) => openSettings(bios || appleRoms ? "roms" : "sd", from),
  });

  const rack = frontPanel(panel, { startedByHand: () => glass.focus() }, MACHINE); // the keyboard on the screen, off the key
  const about = h("button", { class: "linkish", type: "button", "data-testid": "about-link" }, "About and credits");
  about.addEventListener("click", () => openSettings("about", about));
  const note = h("p", { class: "page-note" }, MACHINE.note, about);
  const bench = h("section", { class: "bench" }, ...browserNote(), ...touchNote(), h("div", { class: "mon-col" }, monitor, strip.element), fitWidth(rack.element), note, mirror);
  const drawer_ = drawer(
    {
      // Opening Settings reads the catalog's indexes (at most once a minute); closing it closes the catalog's sheet.
      settings: { element: settings.element, button: bar.settings, label: "Settings", shown: (o) => (o ? cat?.refresh() : cat?.close()) },
      debugger: { element: dbg.element, button: bar.debug, label: "Debugger", shown: (o) => dbg.setOpen(o) },
    },
    { focusBack: bar.focusBack, overlay, behind: [bar.element, bench] },
  );
  settings.header.append(drawer_.closers.settings);
  dbg.head.append(drawer_.closers.debugger);
  root.append(bar.element, h("main", { class: "wrap" }, bench, drawer_.element));
  // The toolbar's height, for the drawer's (drawer.css): it changes as the row folds.
  new ResizeObserver(() => document.body.style.setProperty("--tb-h", `${bar.element.offsetHeight}px`)).observe(bar.element);
  drawer_.restore(); // the debugger, if it was left open

  let clockLabel = ""; // the machine's own clock, once connect() says it; then what it runs at
  let nativeHz = 0; // the machine's own clock, for the debug lines' frames (its cycles in 60ths of a second)
  let mirrored = "";
  let lastMirror = 0;
  let wasPowered = false; // the page starts the machine off
  port.onFrame((f) => {
    const size = f.video ? `${f.video.width}×${f.video.height}` : vgaSize;
    if (f.apple !== apple || size !== vgaSize) {
      apple = f.apple;
      vgaSize = size;
      crt.setApple(f.apple);
      strip.signal.textContent = f.apple ? "APPLE IIe" : `VGA ${vgaSize}`;
      monLabel.textContent = monText(scene); // the label under the screen follows the mode too (ooe-6502 issue 54)
    }
    // The video card's splash covering the screen (SPLASH bit 0), on the glass as data-splash: the page's own
    // readout of it, which the e2e waits on before it looks for the BIOS's screen. Set only on a change.
    const splashing = !!f.videoCard && (f.videoCard.splash & 1) === 1;
    if ((glass.dataset.splash === "on") !== splashing) glass.dataset.splash = splashing ? "on" : "off";
    // The machine's source changed (or Display's scene did, with Apple II mode): follow it.
    if (follow.machine(machineSource(f)) || sceneFor(follow.screen) !== scene) applyScreen();
    if (pasting && !f.keysQueued) pasting = false;
    const typing = pasting && f.keysQueued >= 40; // not for a line or two
    if (stopTyping.hidden === typing) stopTyping.hidden = !typing; // set only on a change: no restyle a frame
    appleRoms?.update(f);
    for (const d of drives) d.update(f);
    card.update(f);
    speaker.feed(f);
    sound.update();
    tune.update(f);
    sticks.poll();
    strip.update(f.powered);
    if (f.serialOut.length) {
      let out = f.serialOut;
      if (splitter && debugLog) {
        const got = splitter.split(out, frameAt(f.cycles, nativeHz));
        out = got.terminal;
        if (got.lines.length || splitter.setting !== debugLog.setting) {
          debugLog.append(got.lines);
          debugLog.setting = splitter.setting;
          debugTab?.refresh();
        }
      }
      if (out.length) {
        terminal.write(out);
        const replies = terminal.takeReplies(); // its answers to what OODOS asked, as a terminal types them
        if (replies.length) port.sendSerial(replies);
        if (scene === "text" && terminal.xterm && monLabel.textContent !== termText()) monLabel.textContent = termText();
      }
      bios?.spoke();
    }
    if (f.video) crt.setVideo(f.video);
    else if (!f.powered && wasPowered) crt.clearVideo(); // the monitor loses its signal
    if (f.powered && !wasPowered) bios?.poweredOn(); // a BIOS of your own's time to speak starts now
    if (powerHint.hidden === !f.powered) {
      powerHint.hidden = f.powered;
      if (f.powered) glass.removeAttribute("aria-describedby");
      else glass.setAttribute("aria-describedby", "power-hint");
    }
    wasPowered = f.powered;
    crt.setPowered(f.powered);
    bar.update(f);
    rack.update(f);
    dbg.update(f);
    if (f.hz > 0) clockLabel = mhz(f.hz);
    strip.status.textContent = statusText(f, clockLabel);
    const now = performance.now();
    crt.draw(now);
    if (now - lastMirror > 250) {
      lastMirror = now;
      const text = terminal.text();
      if (text !== mirrored) mirror.textContent = mirrored = text;
    }
  });

  // The core threw: the machine is gone until a reload, and the screen says so rather than freeze on RUNNING.
  port.onFail((why) => {
    strip.status.textContent = "CRASHED";
    const mine = bios?.mine ? `${yoursLoaded(bios.mine)}.\r` : ""; // it may be why
    terminal.write(new TextEncoder().encode(`\r\rThe emulator stopped: ${why}\rReload the page to start it again.\r${mine}`));
    crt.draw(performance.now());
    mirror.textContent = mirrored = terminal.text();
  });

  // Keep the canvas's pixels matched to the glass on this display; a move
  // to another display, or zooming, fires resize too.
  const fit = () => crt.resize(canvas.getBoundingClientRect().width, devicePixelRatio || 1);
  new ResizeObserver(fit).observe(canvas);
  window.addEventListener("resize", fit);
  void document.fonts.load("20px VT323").then(() => crt.fontsReady());
  port
    .connect()
    .then(async (opened) => {
      bios?.connected(opened.bios);
      cpu1?.connected(opened.cpu1Socket ?? false);
      bar.nativeClock(opened.hz); // the machine file's clock
      nativeHz = opened.hz;
      bar.setSpeeds(opened.speeds); // and its speeds (its `speeds` line, else 1.02 MHz, Native and Max)
      clockLabel ||= mhz(opened.hz);
      sticks.connected(); // the machine says whether it has the joystick ports
      keyRow.show(onMouse()); // and whether it has the USB card
      settings.show("joysticks", ROWS.joysticks && port.caps.joysticks);
      settings.show("controllers", ROWS.joysticks && port.caps.joysticks);
      await appleRoms?.restore(); // a power cycle, if a cartridge was kept: before the panel's state goes out
      await card.connected(); // the SD row, shown with the machine still off
      // The demo card in the slot, fresh each visit, so power-on boots OODOS; ?sd=empty leaves the slot empty. Not
      // waited for: the page starts without it, a power-on before it arrives is the Woz Monitor (no card), and a card
      // the visitor inserts first stays in (demo() says why it failed, if it does).
      if (MACHINE.card === "demo" && new URLSearchParams(location.search).get("sd") !== "empty")
        void card.demo(() => fetchDemoCard(coreUrl("demo-card.img.gz", document.baseURI, import.meta.env.VITE_CORE_VERSION as string | undefined)));
      // The OO-2's: OODOS's card from the site, the same way, put in only if its sha256 is the one pinned (W5).
      else if (MACHINE.card && MACHINE.card !== "demo" && new URLSearchParams(location.search).get("sd") !== "empty") {
        const published = MACHINE.card;
        void card.demo(() => fetchPublishedCard(published), {
          name: published.name,
          hint: "OODOS's card, from this site and checked: power-on boots OODOS from it. Eject it for the ROM's monitor, or Insert… a card of your own",
          failed: "OODOS's card didn't load, so power-on is the ROM's monitor",
        });
      }
      panel.applyAll();
      port.setLights(true);
      sound.restore(); // left on last time: it plays from the first click or key
      dbg.connect();
      glass.focus();
      await Promise.all(drives.map((d) => d.restore())); // the disks kept from last time, which stay in through power cycles: last, as IndexedDB can be slow to answer
    })
    .catch((err: unknown) => {
      strip.status.textContent = "NO MACHINE";
      const why = String(err instanceof Error ? err.message : err);
      // A BIOS of the owner's that won't open: say how to get the page's own back.
      const mine = bios?.mine ? `\rYour BIOS, ${bios.mine.name}, did not start. Settings, ROMs: Use built-in.\r` : "";
      terminal.write(new TextEncoder().encode(`\r${why}\r${mine}`));
      crt.draw(performance.now());
      mirror.textContent = terminal.text();
    });
}

const port = new WasmPort({
  bios: ROWS.bios ? keptBios()?.bytes : undefined,
  powered: START_ON,
  core: MACHINE.core,
  machine: MACHINE.machineFile,
  cpuBits: MACHINE.cpuBits,
  ioSize: MACHINE.ioSize,
  usbIo: MACHINE.usbIo,
  caps: { cartridge: ROWS.appleRoms, disk: ROWS.disk },
});
// For the page's e2e tests (e2e/oo2/oodos.ts, screen()): the OO-2's screen as text, read from the video card. Read
// only, and nothing a visitor sees: on OODOS 2.13 and later the screen's shell no longer echoes to COM1, the Terminal.
Object.defineProperty(window, "ooeScreenText", { value: () => port.screenText() });
start(document.getElementById("app")!, port);
// For the page's e2e tests too (e2e/ui.ts): what the machine has done, so a test waits on the machine, never on the
// clock (ooe-6502 issue 85). Read only, and nothing a visitor sees. frame(): the frames the page has drawn since it
// opened (this listener runs after the page's own), the last one's figures, the machine's own clock (Apple II mode's,
// else native mode's), and how many of the port's speed windows have ended; io(): I/O registers as peekIo reads them, with no bus cycle, so a read changes nothing; cpu(): memory as
// the CPU would read it now, the same way; cells(): the OO-2's text screen as screenCells() reads it from the video
// card, each cell's character and attribute; usbIo: where the USB card's registers are in I/O space.
const seen = { frames: 0, cycles: 0, powered: false, halted: false, apple: false, keysQueued: 0, hz: 0, clockHz: 0, speedWindows: 0 };
port.onFrame((f) => {
  Object.assign(seen, { cycles: f.cycles, powered: f.powered, halted: f.halted, apple: f.apple, keysQueued: f.keysQueued, hz: f.hz });
  seen.clockHz = f.fixedHz || port.nativeHz(); // the machine's own clock: Apple II mode's, else native mode's
  seen.speedWindows = port.speedWindows;
  ++seen.frames;
});
Object.defineProperty(window, "ooeTest", {
  value: Object.freeze({
    frame: () => ({ ...seen }),
    io: async (offset: number, length = 1) => Array.from(await port.readMemory(offset, length, "io")),
    cpu: async (addr: number, length = 1) => Array.from(await port.readMemory(addr, length, "cpu")),
    cells: () => Array.from(port.screenCells()),
    usbIo: MACHINE.usbIo,
  }),
});
