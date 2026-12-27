/**
 * The Bus trace tab: the latest bus cycles in the bus spy's terms
 * (docs/BUS_TRACE.md): cycle, the physical address after the north bridge,
 * the CPU's address, data, read or write, and SYNC / VPB. I/O-hole cycles
 * are tinted and name their module; fetches are bright. The same cycles the
 * panel's lamps average.
 *
 * On a 65C816 machine (the OO-2, W4) the CPU's address is 24 bits, shown as bank:address ("FF:04B5"), the physical
 * address six digits, and the I/O cycles are the CPU's $F80000-$F8FFFF (bank $F8), each 4 KB block a module's.
 *
 * With the dual-816 card's CPU 1 fitted (a row's cpuNo, ooe-6502 issue 114) a first column names the CPU of each cycle,
 * and its cycle is that CPU's own count.
 */

import type { TraceRow } from "../port/machine-port";
import { h } from "../ui/dom";
import { hex } from "./breakpoints";

export const TRACE_ROWS = 64;

/** An I/O cycle: the OO-1's I/O hole ($C000-$C7FF), or, `wide`, the OO-2's bank $F8. */
export function isIo(row: TraceRow, wide = false): boolean {
  if (wide) return row.bank === 0xf8;
  return row.cpu >= 0xc000 && row.cpu < 0xc800;
}

/** The CPU's address as the trace writes it: four digits, or `wide`, bank:address. */
export function cpuText(row: TraceRow, wide = false): string {
  return wide ? `${hex(row.bank ?? 0, 2)}:${hex(row.cpu, 4)}` : hex(row.cpu, 4);
}

export function traceView(wide = false) {
  const body = h("tbody", { "data-testid": "trace-rows" });
  const heads = (two: boolean) => [...(two ? ["cpu#"] : []), "cycle", "phys", "cpu", "data", "r/w", "sig"].map((t) => h("th", {}, t));
  const headRow = h("tr", {}, ...heads(false));
  let two = false; // the CPU column: CPU 1 fitted
  const scroller = h("div", { class: "trace" }, h("table", {}, h("thead", {}, headRow), body));
  const element = h(
    "div",
    { class: "sec" },
    h("h4", {}, "Bus trace ", h("em", {}, "newest last; recorded only while this tab is open")),
    scroller,
  );

  const show = (rows: TraceRow[]) => {
    const atBottom = scroller.scrollTop + scroller.clientHeight >= scroller.scrollHeight - 4;
    const fitted = rows.length > 0 && rows[0].cpuNo !== undefined;
    if (fitted !== two) {
      two = fitted;
      headRow.replaceChildren(...heads(two));
    }
    body.replaceChildren(
      ...rows.map((r, i) => {
        const io = isIo(r, wide);
        const sig = [r.sync ? "SYNC" : "", r.vpb ? "VPB" : "", io ? `I/O m${r.module.toString(16).toUpperCase()}` : ""]
          .filter(Boolean)
          .join(" ");
        const cls = [r.sync ? "f" : "", io ? "io" : "", i === rows.length - 1 ? "last" : ""].filter(Boolean).join(" ");
        return h(
          "tr",
          { class: cls || undefined },
          ...(two ? [h("td", {}, String(r.cpuNo ?? 0))] : []),
          h("td", {}, String(r.cycle)),
          h("td", {}, hex(r.physical, wide ? 6 : 5)),
          h("td", {}, cpuText(r, wide)),
          h("td", {}, hex(r.data, 2)),
          h("td", {}, r.write ? "W" : "R"),
          h("td", { class: r.sync ? "s" : undefined }, sig),
        );
      }),
    );
    if (atBottom) scroller.scrollTop = scroller.scrollHeight;
  };
  return { element, show };
}
