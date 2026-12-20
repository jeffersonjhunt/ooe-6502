/**
 * OODOS's debug lines, taken out of COM1's bytes for the Debug tab (ooe-6502 issue 63): the Mac app's
 * Kit/DebugChannel.swift, line for line.
 *
 * From OODOS 2.14 a program's debug lines (group $06, DBG_WRITE; oodos's programmer's guide, "Debugging a program")
 * come on COM1 between its own lines, each marked, so a program reading COM1 can take them out:
 *
 * - On a line of its own: the marker `ESC _ d ; L ; pid ; name ESC \` (an APC string, which a terminal drops: L the
 *   level's letter, pid the writer's process ID in decimal, name its program's, at most 8 characters, never a `;`;
 *   169's first form, without `; name`, is read too), then what a terminal shows: the letter and a space, the level's
 *   colour, the text, `ESC [ 0 m` (none for I), and CR LF.
 * - While a full-screen program has COM1's terminal: the whole line inside the APC string,
 *   `ESC _ d ; L ; pid ; name ; text ESC \` (the text all after the fourth `;`), so the program's screen is untouched.
 * - The machine's DEBUG setting (oodos issue 182), at the start and each time it is set: `ESC _ s ; dest ; L ESC \`,
 *   dest OFF, COM1, COM2 or FILE and L the level's letter; nothing visible after it. The splitter keeps the last
 *   (`setting`) for the Debug tab's footer.
 *
 * DebugSplitter takes COM1's bytes as they come (a line may be cut between two calls anywhere) and gives back what
 * COM1's terminal is to show, the debug lines taken out whole, and the lines themselves: level, process and text,
 * the escape codes and control characters taken out (a tab kept), stamped with the machine's frame (its own time,
 * never the clock's). Every other byte goes to the terminal as it came, another APC string too. A marker that isn't a
 * debug line's (an unknown letter, a process that isn't a number) goes to the terminal as it came.
 *
 * DebugLog keeps the lines (at most `cap`, the oldest going first), and the count of lines OODOS dropped, from its
 * own warning line (process 1): `W -- N debug lines dropped`. DebugFilter is the tab's choice of levels, process and
 * text to find; row() writes a line as the tab and its Save… do.
 */

/** A debug line's level, 1-5, the most important first: OODOS's DBG_ERROR to DBG_TRACE. */
export type DebugLevel = 1 | 2 | 3 | 4 | 5;
export const LEVELS: readonly DebugLevel[] = [1, 2, 3, 4, 5];
export const LETTERS = "EWIDT";
export const LEVEL_NAMES = ["error", "warning", "info", "debug", "trace"] as const;

export const letter = (l: DebugLevel): string => LETTERS[l - 1];

export interface DebugLine {
  /** The machine's frame when the line had come whole (its 60ths of a second since power-on). */
  frame: number;
  level: DebugLevel;
  /** The writer's process ID; 1 is OODOS's own. */
  pid: number;
  text: string;
  /** The writer's program, as its marker names it (OODOS 2.14, oodos issue 182: "EDIT"); "" if it names none. */
  name?: string;
}

/** The machine's DEBUG setting, from its marker: where the lines go (OFF, COM1, COM2, FILE) and the level let through. */
export interface DebugSetting {
  destination: string;
  level: DebugLevel;
}

/** As DEBUG would be typed for it: "DEBUG COM1 INFO", or "DEBUG OFF". */
export const settingCommand = (s: DebugSetting): string =>
  s.destination === "OFF" ? "DEBUG OFF" : `DEBUG ${s.destination} ${LEVEL_NAMES[s.level - 1].toUpperCase()}`;

/** OODOS's process ID: its own lines (the dropped lines' warning). */
export const OODOS_PID = 1;

/** For OODOS's warning, `-- N debug lines dropped`: N; else null. */
export function droppedCount(l: DebugLine): number | null {
  if (l.pid !== OODOS_PID || l.level !== 2) return null;
  const m = /^-- (\d+) debug lines? dropped/.exec(l.text);
  return m ? Number(m[1]) : null;
}

const ESC = 0x1b;
const APC = 0x5f; // _
const ST_END = 0x5c; // \
const LF = 0x0a;

type State = "ground" | "esc" | "apc" | "apcEsc" | "pass" | "passEsc" | "line";

export class DebugSplitter {
  /** The longest marker or line held back: past it, what is held goes on as it came. */
  static readonly MAX_HELD = 4096;
  private state: State = "ground";
  private apc: number[] = [];
  private line: number[] = [];
  private marker: { level: DebugLevel; pid: number; name: string } | null = null;
  /** The last DEBUG setting the machine said (null until it says one). */
  setting: DebugSetting | null = null;

  /** The start again, nothing held (the power cycled). */
  reset(): void {
    this.state = "ground";
    this.apc = [];
    this.line = [];
    this.marker = null;
    this.setting = null;
  }

  /** COM1's bytes: what its terminal shows, and the debug lines that came whole in them, at `frame`. */
  split(bytes: Uint8Array, frame: number): { terminal: Uint8Array; lines: DebugLine[] } {
    const out: number[] = [];
    const lines: DebugLine[] = [];
    for (const b of bytes) this.put(b, out, lines, frame);
    return { terminal: Uint8Array.from(out), lines };
  }

  private put(b: number, out: number[], lines: DebugLine[], frame: number): void {
    switch (this.state) {
      case "ground":
        if (b === ESC) this.state = "esc";
        else out.push(b);
        return;
      case "esc":
        if (b === APC) {
          this.state = "apc";
          this.apc = [];
        } else {
          out.push(ESC);
          this.state = "ground";
          this.put(b, out, lines, frame);
        }
        return;
      case "apc":
        if (b === ESC) {
          this.state = "apcEsc";
          return;
        }
        this.apc.push(b);
        if ((this.apc.length === 2 && !((this.apc[0] === 0x64 || this.apc[0] === 0x73) && this.apc[1] === 0x3b)) || this.apc.length > DebugSplitter.MAX_HELD)
          this.passOn(out); // not "d;" or "s;": another APC string, as it came
        return;
      case "apcEsc":
        if (b === ST_END) {
          this.state = "ground";
          this.ended(out, lines, frame);
        } else {
          // an ESC inside it, kept (no marker has one: it goes on as it came, at the end)
          this.state = "apc";
          this.apc.push(ESC, b);
          if (this.apc.length > DebugSplitter.MAX_HELD) this.passOn(out);
        }
        return;
      case "pass":
        out.push(b);
        if (b === ESC) this.state = "passEsc";
        return;
      case "passEsc":
        out.push(b);
        this.state = b === ESC ? "passEsc" : b === ST_END ? "ground" : "pass";
        return;
      case "line":
        this.line.push(b);
        if (b === LF || this.line.length > DebugSplitter.MAX_HELD) {
          if (this.marker)
            lines.push({ frame, level: this.marker.level, pid: this.marker.pid, text: shown(this.line, letter(this.marker.level)), ...named(this.marker.name) });
          this.marker = null;
          this.line = [];
          this.state = "ground";
        }
        return;
    }
  }

  private passOn(out: number[]): void {
    out.push(ESC, APC, ...this.apc);
    this.apc = [];
    this.state = "pass";
  }

  /** An APC string's end: a debug line's marker (or the whole line, full-screen's form), or another's string. */
  private ended(out: number[], lines: DebugLine[], frame: number): void {
    const s = this.apc;
    this.apc = [];
    // d ; L ; pid [; name [; text]], or s ; dest ; L
    const fields: number[][] = [[]];
    for (const b of s) {
      if (b === 0x3b && fields.length < 5) fields.push([]);
      else fields[fields.length - 1].push(b);
    }
    if (fields.length >= 3 && fields[0].length === 1 && fields[0][0] === 0x73 && fields[2].length === 1) {
      const lv = LETTERS.indexOf(String.fromCharCode(fields[2][0])) + 1;
      if (lv > 0 && fields[1].length > 0 && fields[1].every((c) => (c >= 0x41 && c <= 0x5a) || (c >= 0x30 && c <= 0x39))) {
        this.setting = { destination: String.fromCharCode(...fields[1]), level: lv as DebugLevel };
        return;
      }
    }
    const level = fields.length >= 3 && fields[1].length === 1 ? LETTERS.indexOf(String.fromCharCode(fields[1][0])) + 1 : 0;
    const digits = fields.length >= 3 && fields[2].length > 0 && fields[2].every((c) => c >= 0x30 && c <= 0x39);
    if (fields[0].length === 1 && fields[0][0] === 0x64 && level > 0 && digits) {
      const pid = Number(String.fromCharCode(...fields[2]));
      const name = fields.length >= 4 ? new TextDecoder().decode(Uint8Array.from(fields[3])) : "";
      if (fields.length === 5) lines.push({ frame, level: level as DebugLevel, pid, text: clean(fields[4]), ...named(name) });
      else {
        this.marker = { level: level as DebugLevel, pid, name };
        this.line = [];
        this.state = "line";
      }
      return;
    }
    out.push(ESC, APC, ...s, ESC, ST_END);
  }
}

/** A line's `name`, only where its marker named one. */
const named = (name: string): { name?: string } => (name ? { name } : {});

/** The visible line's text: escape codes and controls out, and its "L " (the letter and a space) off the front. */
export function shown(bytes: number[], l: string): string {
  const text = clean(bytes);
  return text.startsWith(l + " ") ? text.slice(2) : text;
}

/**
 * Bytes as text: an escape code (ESC and the character after it, or all of an ESC [ sequence to its final character)
 * and control characters taken out, but a tab; UTF-8, anything that isn't read as U+FFFD.
 */
export function clean(bytes: number[]): string {
  const kept: number[] = [];
  for (let i = 0; i < bytes.length; ++i) {
    const b = bytes[i];
    if (b === ESC) {
      ++i;
      if (i < bytes.length && bytes[i] === 0x5b) {
        ++i;
        while (i < bytes.length && !(bytes[i] >= 0x40 && bytes[i] <= 0x7e)) ++i;
      }
      continue;
    }
    if ((b < 0x20 && b !== 0x09) || b === 0x7f) continue;
    kept.push(b);
  }
  return new TextDecoder().decode(Uint8Array.from(kept));
}

/** The lines kept, and what OODOS said it dropped. */
export class DebugLog {
  lines: DebugLine[] = [];
  /** Lines that went off the top of the log (past `cap`), ever. */
  removed = 0;
  /** The lines OODOS said it dropped (its own warnings' counts) since the log was cleared. */
  dropped = 0;
  /** The processes that wrote a line, in the order each first did. */
  processes: number[] = [];
  /** Each process's program, as its latest line named it. */
  names = new Map<number, string>();
  /** The machine's DEBUG setting, as it last said it (kept through Clear: it is the machine's). */
  setting: DebugSetting | null = null;

  constructor(readonly cap = 20_000) {}

  append(add: DebugLine[]): void {
    if (!add.length) return;
    for (const l of add) {
      const n = droppedCount(l);
      if (n !== null) this.dropped += n;
      if (!this.processes.includes(l.pid)) this.processes.push(l.pid);
      if (l.name) this.names.set(l.pid, l.name);
    }
    this.lines.push(...add);
    if (this.lines.length > this.cap) {
      const over = this.lines.length - this.cap;
      this.lines.splice(0, over);
      this.removed += over;
    }
  }

  clear(): void {
    this.lines = [];
    this.removed = 0;
    this.dropped = 0;
    this.processes = [];
    this.names.clear();
  }
}

/** What the tab shows: the levels on, a process (null: all), and text to find (case not minded; empty: all). */
export interface DebugFilter {
  levels: Set<DebugLevel>;
  pid: number | null;
  find: string;
}

export const allLevels = (): Set<DebugLevel> => new Set(LEVELS);

export function matches(f: DebugFilter, l: DebugLine): boolean {
  return f.levels.has(l.level) && (f.pid === null || l.pid === f.pid) && (!f.find || l.text.toLowerCase().includes(f.find.toLowerCase()));
}

/** The levels shown, as the footer says them: "every level", "info and above", "none", or the letters. */
export function levelsShown(levels: Set<DebugLevel>): string {
  if (!levels.size) return "none";
  const top = Math.max(...levels) as DebugLevel;
  if (levels.size === top) return top === 5 ? "every level" : top === 1 ? "errors only" : `${LEVEL_NAMES[top - 1]} and above`;
  return LEVELS.filter((l) => levels.has(l)).map(letter).join(" ");
}

/** A number with its thousands marked by commas, whatever the locale: "4,812". */
export const grouped = (n: number): string => String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ",");

/** The process as the tab shows it: its ID, or "-" for OODOS's own. */
export const processText = (pid: number): string => (pid === OODOS_PID ? "-" : String(pid));

/** The process and its program as the tab shows them: "5 EDIT", or "5" for a line whose marker named none. */
export const programText = (l: DebugLine): string => (l.name ? `${processText(l.pid)} ${l.name}` : processText(l.pid));

/** A row's start, to its letter: the frame and the program's column (12 wide with a name, 3 without). */
export function rowPrefix(l: DebugLine): string {
  const p = programText(l);
  return `frame ${grouped(l.frame)}  ${p}${" ".repeat(Math.max(1, (l.name ? 13 : 4) - p.length))}`;
}

/** A line as the tab shows it and Save… writes it: "frame 4,812  5 EDIT       I  text", or "frame 4,812  5   I  text". */
export function row(l: DebugLine): string {
  return `${rowPrefix(l)}${letter(l.level)}  ${l.text}`;
}

/** The lines as a file: one a line, LF-ended. */
export const fileText = (lines: DebugLine[]): string => lines.map((l) => row(l) + "\n").join("");

/** The machine's frame at `cycles` on a machine of `hz`: its 60ths of a second since power-on. */
export const frameAt = (cycles: number, hz: number): number => (hz > 0 ? Math.floor((cycles * 60) / hz) : 0);
