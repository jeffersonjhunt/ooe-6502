// @vitest-environment happy-dom
import { beforeEach, describe, expect, test } from "vitest";
import { FakePort } from "../port/fake-port";
import { debuggerPane } from "../debugger/pane";
import { DebugLog, type DebugLevel, type DebugLine } from "./channel";
import { debugView } from "./view";

const at = (frame: number, level: DebugLevel, pid: number, text: string): DebugLine => ({ frame, level, pid, text });

function setup() {
  const log = new DebugLog();
  const saved: [string, string][] = [];
  const view = debugView(log, { save: (name, text) => saved.push([name, text]) });
  document.body.replaceChildren(view.element);
  view.setShown(true);
  const q = <T extends Element>(sel: string) => view.element.querySelector<T>(sel)!;
  const rows = () => [...view.element.querySelectorAll<HTMLElement>(".dlog-row")].map((r) => r.textContent);
  const add = (...lines: DebugLine[]) => {
    log.append(lines);
    view.refresh();
  };
  return { log, view, saved, q, rows, add };
}

describe("the Debug tab", () => {
  beforeEach(() => localStorage.clear());

  test("each line: its frame, process and letter, then its text, coloured by its level; the footer counts them", () => {
    const { q, rows, add } = setup();
    add(at(4812, 3, 5, "opened NOTICE.TXT"), at(4905, 1, 5, "write failed"), at(4906, 2, 1, "-- 3 debug lines dropped"));
    expect(rows()).toEqual(["frame 4,812  5   I  opened NOTICE.TXT", "frame 4,905  5   E  write failed", "frame 4,906  -   W  -- 3 debug lines dropped"]);
    expect([...document.querySelectorAll(".dlog-row")].map((r) => r.className)).toEqual(["dlog-row l3", "dlog-row l1", "dlog-row l2"]);
    expect(q('[data-testid="debug-footer"]').textContent).toBe("Shown: every level · 3 lines, 3 dropped");
  });

  test("a level's button hides its lines and shows them again", () => {
    const { q, rows, add } = setup();
    add(at(1, 3, 5, "info"), at(2, 4, 5, "debug"));
    q<HTMLButtonElement>('[data-level="D"]').click();
    expect(q('[data-level="D"]').getAttribute("aria-pressed")).toBe("false");
    expect(rows()).toEqual(["frame 1  5   I  info"]);
    expect(q('[data-testid="debug-footer"]').textContent).toBe("Shown: E W I T · 1 of 2 lines, 0 dropped");
    q<HTMLButtonElement>('[data-level="D"]').click();
    expect(rows().length).toBe(2);
  });

  test("the program picks one process's lines; Find the lines holding the text", () => {
    const { q, rows, add } = setup();
    add(at(1, 3, 5, "EDIT opened"), at(2, 3, 7, "GAME loaded"), at(3, 2, 1, "-- 1 debug line dropped"));
    const program = q<HTMLSelectElement>('[data-testid="debug-program"]');
    expect([...program.options].map((o) => o.textContent)).toEqual(["All", "Process 5", "Process 7", "OODOS (1)"]);
    program.value = "7";
    program.dispatchEvent(new Event("change"));
    expect(rows()).toEqual(["frame 2  7   I  GAME loaded"]);
    program.value = "";
    program.dispatchEvent(new Event("change"));
    const find = q<HTMLInputElement>('[data-testid="debug-find"]');
    find.value = "opened";
    find.dispatchEvent(new Event("input"));
    expect(rows()).toEqual(["frame 1  5   I  EDIT opened"]);
  });

  test("paused, the lines keep coming", () => {
    const { q, rows, add } = setup();
    add(at(1, 3, 5, "a"));
    q<HTMLButtonElement>('[data-testid="debug-pause"]').click();
    add(at(2, 3, 5, "b"));
    expect(rows().length).toBe(2);
    expect(q('[data-testid="debug-pause"]').textContent).toBe("Resume");
    expect(q('[data-testid="debug-footer"]').textContent).toContain("· paused");
  });

  test("Clear forgets the lines; Save… gives the lines shown as text", () => {
    const { q, rows, add, saved, log } = setup();
    add(at(1, 1, 5, "e"), at(2, 5, 5, "t"));
    q<HTMLButtonElement>('[data-level="T"]').click();
    q<HTMLButtonElement>('[data-testid="debug-save"]').click();
    expect(saved).toEqual([["debug.txt", "frame 1  5   E  e\n"]]);
    q<HTMLButtonElement>('[data-testid="debug-clear"]').click();
    expect(rows()).toEqual([]);
    expect(log.lines.length).toBe(0);
  });

  test("lines that come while it isn't showing are there when it shows", () => {
    const { view, rows, add } = setup();
    view.setShown(false);
    add(at(1, 3, 5, "while hidden"));
    expect(rows()).toEqual([]);
    view.setShown(true);
    expect(rows()).toEqual(["frame 1  5   I  while hidden"]);
  });

  test("lines gone off the top of the log go from the tab too", () => {
    const log = new DebugLog(2);
    const view = debugView(log, { save: () => {} });
    view.setShown(true);
    log.append([at(1, 3, 5, "a"), at(2, 3, 5, "b")]);
    view.refresh();
    log.append([at(3, 3, 5, "c")]);
    view.refresh();
    expect([...view.element.querySelectorAll(".dlog-t")].map((e) => e.textContent)).toEqual(["b", "c"]);
  });

  test("the debugger has a Debug tab only when given the view, and shows it only while that tab is open", () => {
    expect(debuggerPane(new FakePort()).element.querySelector('[data-tab="log"]')).toBeNull();
    let shown = false;
    const pane = debuggerPane(new FakePort(), { debug: { element: document.createElement("div"), setShown: (on) => (shown = on) } });
    pane.setOpen(true);
    pane.element.querySelector<HTMLButtonElement>('[data-tab="log"]')!.click();
    expect(shown).toBe(true);
    pane.setOpen(false);
    expect(shown).toBe(false);
  });
});
