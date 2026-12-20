import { describe, expect, test } from "vitest";
import { DebugLog, DebugSplitter, allLevels, settingCommand, droppedCount, fileText, frameAt, levelsShown, matches, row, type DebugLevel, type DebugLine } from "./channel";

const ESC = "\x1b";
const ST = "\x1b\\";
const bytes = (s: string) => new TextEncoder().encode(s);
const text = (b: Uint8Array) => new TextDecoder().decode(b);

/** A debug line on COM1 as OODOS sends it (oodos's test_oo2_debug's line()): marker, letter, colour, text, reset, CR LF. */
function marked(l: string, pid: number, t: string): string {
  const colour: Record<string, string> = { E: "[31m", W: "[33m", D: "[36m", T: "[2m" };
  return `${ESC}_d;${l};${pid}${ST}${l} ${colour[l] ? ESC + colour[l] : ""}${t}${colour[l] ? ESC + "[0m" : ""}\r\n`;
}

const at = (frame: number, level: DebugLevel, pid: number, t: string): DebugLine => ({ frame, level, pid, text: t });

describe("DebugSplitter", () => {
  test("a marked line comes out of COM1 whole, with its level, process and text; the shell's lines either side stay", () => {
    const s = new DebugSplitter();
    const got = s.split(bytes(`A:\\> DIR\r\n${marked("E", 5, "write failed")}NOTICE.TXT\r\n`), 7);
    expect(text(got.terminal)).toBe("A:\\> DIR\r\nNOTICE.TXT\r\n");
    expect(got.lines).toEqual([at(7, 1, 5, "write failed")]);
  });

  test("each level's letter, colour and reset are taken off, I's with none", () => {
    const s = new DebugSplitter();
    const got = s.split(bytes(["E", "W", "I", "D", "T"].map((l, i) => marked(l, 9, `lvl ${i + 1}`)).join("")), 0);
    expect(got.terminal.length).toBe(0);
    expect(got.lines.map((l) => [l.level, l.text])).toEqual([1, 2, 3, 4, 5].map((n) => [n, `lvl ${n}`]));
  });

  test("a line cut between two reads anywhere comes out the same", () => {
    const all = bytes(`one\r\n${marked("W", 12, "line 118 longer than 255, cut")}two\r\n`);
    for (let cut = 0; cut <= all.length; ++cut) {
      const s = new DebugSplitter();
      const a = s.split(all.subarray(0, cut), 1);
      const b = s.split(all.subarray(cut), 2);
      expect(text(a.terminal) + text(b.terminal)).toBe("one\r\ntwo\r\n");
      expect([...a.lines, ...b.lines].map((l) => [l.level, l.pid, l.text])).toEqual([[2, 12, "line 118 longer than 255, cut"]]);
    }
  });

  test("while a full-screen program has COM1, the line inside the APC string: nothing reaches its screen", () => {
    const s = new DebugSplitter();
    // oodos issue 182's form: the program's name, then the text, all after the fourth ";" (a ";" in it kept).
    const got = s.split(bytes(`${ESC}[5;1Hx${ESC}_d;W;7;GAME;tab\there; and more${ST}${ESC}[0m`), 3);
    expect(text(got.terminal)).toBe(`${ESC}[5;1Hx${ESC}[0m`);
    expect(got.lines).toEqual([{ ...at(3, 2, 7, "tab\there; and more"), name: "GAME" }]);
  });

  // Guards the Debug tab's program column and footer (oodos issue 182): the line's marker names its program, and the
  // setting's marker is taken out of COM1 and kept, the last one the setting now.
  test("the marker names the program, and the setting's marker is taken out and kept", () => {
    const s = new DebugSplitter();
    const got = s.split(bytes(`A:\\> ${ESC}_s;COM1;T${ST}${ESC}_d;W;12;EDIT${ST}W ${ESC}[33mlow on memory${ESC}[0m\r\nok\r\n`), 4);
    expect(text(got.terminal)).toBe("A:\\> ok\r\n");
    expect(got.lines).toEqual([{ ...at(4, 2, 12, "low on memory"), name: "EDIT" }]);
    expect(s.setting).toEqual({ destination: "COM1", level: 5 });
    expect(settingCommand(s.setting!)).toBe("DEBUG COM1 TRACE");
    s.split(bytes(`${ESC}_s;OFF;I${ST}`), 5);
    expect(settingCommand(s.setting!)).toBe("DEBUG OFF");
    const log = new DebugLog();
    log.append(got.lines);
    expect(log.names.get(12)).toBe("EDIT");
    expect(row(got.lines[0])).toBe("frame 4  12 EDIT      W  low on memory");
    expect(text(s.split(bytes(`${ESC}_s;com1;T${ST}`), 6).terminal)).toBe(`${ESC}_s;com1;T${ST}`); // not a setting's
  });

  test("a program's own colour in its text is taken out", () => {
    const s = new DebugSplitter();
    const got = s.split(bytes(`${ESC}_d;I;4${ST}I ${ESC}[35mpink${ESC}[0m plain\r\n`), 0);
    expect(got.lines[0].text).toBe("pink plain");
  });

  test("another APC string, other escape codes and a marker that isn't a debug line's reach COM1 as they came", () => {
    const keep = `${ESC}_hello${ST}${ESC}[31mred${ESC}[0m${ESC}_d;X;5${ST}${ESC}_d;I;x${ST}${ESC}7${ESC}8\\`;
    const s = new DebugSplitter();
    const got = s.split(bytes(keep), 0);
    expect(text(got.terminal)).toBe(keep);
    expect(got.lines).toEqual([]);
  });

  test("UTF-8 in a line is read as such", () => {
    const s = new DebugSplitter();
    expect(s.split(bytes(marked("I", 5, "menu File ▸ Save")), 0).lines[0].text).toBe("menu File ▸ Save");
  });
});

describe("DebugLog", () => {
  test("counts what OODOS said it dropped, from its own warning", () => {
    const log = new DebugLog();
    log.append([at(1, 2, 1, "-- 3 debug lines dropped"), at(2, 2, 5, "-- 4 debug lines dropped"), at(3, 2, 1, "-- 1 debug line dropped")]);
    expect(log.dropped).toBe(4); // process 5's is a program's line, not OODOS's
    expect(droppedCount(at(0, 3, 1, "-- 3 debug lines dropped"))).toBeNull(); // not a warning
  });

  test("keeps at most its cap, the oldest going first; knows the processes in the order they came", () => {
    const log = new DebugLog(3);
    log.append([at(1, 3, 5, "a"), at(2, 3, 7, "b"), at(3, 3, 5, "c"), at(4, 3, 1, "d")]);
    expect(log.lines.map((l) => l.text)).toEqual(["b", "c", "d"]);
    expect(log.removed).toBe(1);
    expect(log.processes).toEqual([5, 7, 1]);
    log.clear();
    expect([log.lines.length, log.removed, log.dropped, log.processes.length]).toEqual([0, 0, 0, 0]);
  });
});

describe("the filter and the rows", () => {
  const lines = [at(1, 1, 5, "Write failed"), at(2, 3, 5, "opened NOTICE.TXT"), at(3, 4, 7, "level 2 loaded"), at(4, 5, 7, "tick")];

  test("by level, by process and by text found, case not minded", () => {
    const shown = (levels: DebugLevel[], pid: number | null, find: string) =>
      lines.filter((l) => matches({ levels: new Set(levels), pid, find }, l)).map((l) => l.frame);
    expect(shown([1, 2, 3], null, "")).toEqual([1, 2]);
    expect(shown([1, 2, 3, 4, 5], 7, "")).toEqual([3, 4]);
    expect(shown([1, 2, 3, 4, 5], null, "WRITE")).toEqual([1]);
    expect(shown([4], 5, "")).toEqual([]);
  });

  test("the footer says which levels show", () => {
    expect(levelsShown(allLevels())).toBe("every level");
    expect(levelsShown(new Set([1, 2, 3]))).toBe("info and above");
    expect(levelsShown(new Set([1]))).toBe("errors only");
    expect(levelsShown(new Set([1, 4]))).toBe("E D");
    expect(levelsShown(new Set())).toBe("none");
  });

  test("a row: the frame with its thousands marked, the process (OODOS's as -), the letter, the text", () => {
    expect(row(at(4812, 3, 5, "opened NOTICE.TXT, 212 lines"))).toBe("frame 4,812  5   I  opened NOTICE.TXT, 212 lines");
    expect(row(at(4906, 2, 1, "-- 3 debug lines dropped"))).toBe("frame 4,906  -   W  -- 3 debug lines dropped");
    expect(fileText([at(1, 1, 12, "x"), at(1234567, 5, 123, "y")])).toBe("frame 1  12  E  x\nframe 1,234,567  123 T  y\n");
  });

  test("the frame is the machine's 60ths of a second, from its cycles", () => {
    expect(frameAt(0, 8_000_000)).toBe(0);
    expect(frameAt(8_000_000, 8_000_000)).toBe(60);
    expect(frameAt(133_334, 8_000_000)).toBe(1);
    expect(frameAt(5, 0)).toBe(0);
  });
});
