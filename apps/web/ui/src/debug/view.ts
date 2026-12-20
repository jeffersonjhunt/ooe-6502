/**
 * The Debug tab (ooe-6502 issue 63, the owner's option A; the Mac app's Debug window, DebugView.swift): OODOS's debug
 * lines, which the page takes out of COM1's bytes (channel.ts), so the Terminal shows the shell without them. It is a
 * tab of the debugger's drawer on the OO-2's page.
 *
 * Each line is its frame (the machine's own time, its 60ths of a second since power-on: never the clock's), its
 * process ("-" for OODOS's own) and program (from OODOS 2.14's marker, oodos issue 182) and its level's letter, then its text, coloured by its level: errors red, warnings
 * yellow, info as it is, debug cyan, trace dim. Above the lines: the levels shown (E W I D T, each a toggle), the
 * program (all, or one process), Find (the lines holding the text, case not minded), Pause (the lines keep coming,
 * but the view stops following them), Clear (the log) and Save… (the lines shown, as text). Below: the levels shown,
 * the machine's DEBUG setting (as its marker last said it), the lines kept and the lines OODOS said it dropped.
 *
 * The log is kept while the tab isn't showing; the tab takes the new lines as they come (refresh()), and is rebuilt
 * only when the choice of lines changes.
 */

import { h } from "../ui/dom";
import { allLevels, fileText, grouped, LEVEL_NAMES, LEVELS, letter, levelsShown, matches, OODOS_PID, rowPrefix, settingCommand, type DebugFilter, type DebugLine, type DebugLog } from "./channel";

export interface DebugViewOptions {
  /** Save…: the file's name and its text. */
  save: (name: string, text: string) => void;
}

export function debugView(log: DebugLog, options: DebugViewOptions) {
  const filter: DebugFilter = { levels: allLevels(), pid: null, find: "" };
  let paused = false;
  let shown = false;

  const levelButtons = LEVELS.map((l) => {
    const b = h(
      "button",
      { type: "button", class: `dlv l${l}`, "data-level": letter(l), "aria-pressed": "true", title: `${LEVEL_NAMES[l - 1]} lines` },
      letter(l),
    );
    b.addEventListener("click", () => {
      if (filter.levels.has(l)) filter.levels.delete(l);
      else filter.levels.add(l);
      b.setAttribute("aria-pressed", String(filter.levels.has(l)));
      rebuild();
    });
    return b;
  });
  const program = h("select", { "data-testid": "debug-program", "aria-label": "Program" });
  program.addEventListener("change", () => {
    filter.pid = program.value === "" ? null : Number(program.value);
    rebuild();
  });
  const find = h("input", { type: "search", placeholder: "Find", "aria-label": "Find", "data-testid": "debug-find" });
  find.addEventListener("input", () => {
    filter.find = find.value;
    rebuild();
  });
  const pause = h("button", { type: "button", class: "tbtn sm", "aria-pressed": "false", "data-testid": "debug-pause", title: "Stop following the new lines (they keep coming)" }, "Pause");
  pause.addEventListener("click", () => {
    paused = !paused;
    pause.setAttribute("aria-pressed", String(paused));
    pause.textContent = paused ? "Resume" : "Pause";
    pause.title = paused ? "Follow the new lines again" : "Stop following the new lines (they keep coming)";
    if (!paused) rows.scrollTop = rows.scrollHeight;
    footer();
  });
  const clear = h("button", { type: "button", class: "tbtn sm", "data-testid": "debug-clear", title: "Forget the lines kept" }, "Clear");
  clear.addEventListener("click", () => {
    log.clear();
    rebuild();
  });
  const save = h("button", { type: "button", class: "tbtn sm", "data-testid": "debug-save", title: "Save the lines shown as text" }, "Save…");
  save.addEventListener("click", () => options.save("debug.txt", fileText(log.lines.filter((l) => matches(filter, l)))));

  const rows = h("div", { class: "dlog-rows", role: "log", "aria-label": "Debug lines", "data-testid": "debug-lines" });
  const foot = h("p", { class: "dlog-foot", "data-testid": "debug-footer" });
  const element = h(
    "div",
    { class: "sec dlog", "data-testid": "debug" },
    h(
      "div",
      { class: "dlog-bar" },
      h("div", { class: "dlv-group", role: "group", "aria-label": "Levels shown" }, ...levelButtons),
      h("label", { class: "dlog-prog" }, "Program ", program),
      find,
      pause,
      clear,
      save,
    ),
    rows,
    foot,
  );

  /** The log's lines shown, counted from the first ever kept (a line that went off the top doesn't move it). */
  let shownTo = 0;
  let builtRemoved = -1;

  const rowFor = (l: DebugLine): HTMLElement => {
    return h(
      "div",
      { class: `dlog-row l${l.level}`, "data-index": "" },
      h("span", { class: "dlog-pre" }, rowPrefix(l)),
      h("span", { class: "dlog-l" }, `${letter(l.level)}  `),
      h("span", { class: "dlog-t" }, l.text),
    );
  };

  const programs = () => {
    const pids = [...log.processes];
    if (filter.pid !== null && !pids.includes(filter.pid)) pids.push(filter.pid);
    const title = (pid: number) => {
      const name = log.names.get(pid);
      return name ? `${name} (${pid})` : pid === OODOS_PID ? "OODOS (1)" : `Process ${pid}`;
    };
    const want = ["", ...pids.map((pid) => `${pid}:${title(pid)}`)];
    const have = [...program.options].map((o) => (o.value ? `${o.value}:${o.textContent}` : ""));
    if (want.join() === have.join()) return;
    program.replaceChildren(
      h("option", { value: "" }, "All"),
      ...pids.map((pid) => h("option", { value: String(pid) }, title(pid))),
    );
    program.value = filter.pid === null ? "" : String(filter.pid);
  };

  function footer(): void {
    const n = log.lines.filter((l) => matches(filter, l)).length;
    const lines = n === log.lines.length ? `${grouped(n)} lines` : `${grouped(n)} of ${grouped(log.lines.length)} lines`;
    const setting = log.setting ? ` · ${settingCommand(log.setting)} on the machine` : "";
    foot.textContent = `Shown: ${levelsShown(filter.levels)}${setting} · ${lines}, ${grouped(log.dropped)} dropped${paused ? " · paused" : ""}`;
  }

  /** The lines the choice picks, from the start. */
  function rebuild(): void {
    rows.replaceChildren();
    shownTo = log.removed;
    builtRemoved = log.removed;
    refresh(true);
  }

  /** The new lines added (and those gone off the top of the log taken away); the view at the bottom unless paused. */
  function refresh(force = false): void {
    if (!shown && !force) return;
    if (log.removed < builtRemoved || shownTo < log.removed || shownTo > log.removed + log.lines.length) return rebuild();
    const follow = !paused && rows.scrollTop + rows.clientHeight >= rows.scrollHeight - 4;
    while (rows.firstElementChild && Number((rows.firstElementChild as HTMLElement).dataset.index) < log.removed) rows.firstElementChild.remove();
    builtRemoved = log.removed;
    const end = log.removed + log.lines.length;
    const add: HTMLElement[] = [];
    for (let i = shownTo; i < end; ++i) {
      const l = log.lines[i - log.removed];
      if (!matches(filter, l)) continue;
      const r = rowFor(l);
      r.dataset.index = String(i);
      add.push(r);
    }
    if (add.length) rows.append(...add);
    shownTo = end;
    programs();
    footer();
    if (follow || (force && !paused)) rows.scrollTop = rows.scrollHeight;
  }

  /** Shown or hidden (the debugger's tab, its drawer): it draws only while shown, and catches up when shown again. */
  function setShown(on: boolean): void {
    shown = on;
    if (on) refresh();
  }

  rebuild();
  return { element, refresh: () => refresh(), setShown };
}
