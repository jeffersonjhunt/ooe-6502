#!/usr/bin/env python3
"""The perf ledger's update (docs/testing.md, "The perf ledger"): rerun the cases that record a cost, rewrite
test/perf.json from what they printed, and say what moved.

    tools/perf_ledger.py update [--build DIR] [--suite SUITE[:CASE] ...]

A suite says what a code path cost with perf_record() (test/host/perf_ledger.h), which prints a line
`PERF name value unit [case]` and compares it with the ledger, never failing. This runs, from the fast build
(default build/fast), each case the ledger names, alone (OOE_TEST_CASES), at the machine file's clock
(EMU_TEST_CPU_TICKS unset), and each --suite SUITE (whole) or SUITE:CASE: a new perf_record() is taken in by
naming its case once. The ledger is then those runs' figures, one entry a line, sorted by name; an entry a case it names no
longer prints is dropped, and said. A suite that fails has its figures left as they were. The diff of
test/perf.json is the review.
"""

import argparse
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEDGER = os.path.join(ROOT, "test", "perf.json")
ABOUT = ("What code paths cost, recorded by the suites' perf_record() and compared, never asserted "
         "(docs/testing.md, \"The perf ledger\"). Written by tools/perf_ledger.py update; review its diff.")
LINE = re.compile(r"^\s*PERF (\S+) (-?\d+) (\S+) \[([^\]]*)\]")


def read_ledger():
    if not os.path.exists(LEDGER):
        return {}
    with open(LEDGER, encoding="utf-8") as f:
        return {e["name"]: e for e in json.load(f)["entries"]}


def write_ledger(entries):
    rows = [json.dumps({k: e[k] for k in ("name", "value", "unit", "suite", "case")})
            for _, e in sorted(entries.items())]
    with open(LEDGER, "w", encoding="utf-8") as f:
        f.write("{\n  \"about\": %s,\n  \"entries\": [\n" % json.dumps(ABOUT))
        f.write(",\n".join("    " + r for r in rows))
        f.write("\n  ]\n}\n")


def run(build, suite, cases):
    """[(name, value, unit, case)] that the suite printed, or None if it failed."""
    exe = os.path.join(build, "test", "host", suite)
    if not os.path.exists(exe):
        sys.exit(f"perf_ledger: no {exe}: build it first (cmake --build {build} --target {suite})")
    env = dict(os.environ)
    for var in ("OOE_TEST_LIST", "OOE_TEST_SHARD", "OOE_TEST_EXCEPT", "EMU_TEST_CPU_TICKS"):
        env.pop(var, None)
    env["OOE_TEST_CASES"] = ",".join(sorted(cases)) if cases else ""
    print(f"perf_ledger: {suite}" + (f" ({', '.join(sorted(cases))})" if cases else " (every case)"), flush=True)
    p = subprocess.run([exe], cwd=os.path.dirname(exe), env=env, capture_output=True, text=True)
    if p.returncode != 0:
        print(f"perf_ledger: {suite} failed (exit {p.returncode}): its figures not taken", file=sys.stderr)
        sys.stderr.write(p.stdout[-2000:])
        return None
    return [(m[1], int(m[2]), m[3], m[4]) for m in map(LINE.match, p.stdout.splitlines()) if m]


def update(args):
    old = read_ledger()
    plan = {}  # suite -> set of cases (empty: the whole suite)
    for e in old.values():
        plan.setdefault(e["suite"], set()).add(e["case"])
    for s in args.suite:
        suite, _, case = s.partition(":")
        if not case:
            plan[suite] = set()  # the whole suite
        elif suite not in plan or plan[suite]:
            plan.setdefault(suite, set()).add(case)
    new = dict(old)
    for suite, cases in sorted(plan.items()):
        got = run(args.build, suite, cases)
        if got is None:
            continue
        seen = set()
        for name, value, unit, case in got:
            seen.add(name)
            new[name] = {"name": name, "value": value, "unit": unit, "suite": suite, "case": case}
        for name, e in old.items():
            if e["suite"] == suite and (not cases or e["case"] in cases) and name not in seen:
                print(f"  dropped {name}: {suite} no longer records it")
                del new[name]
    for name in sorted(set(old) | set(new)):
        a, b = old.get(name), new.get(name)
        if a and b and a["value"] != b["value"]:
            print(f"  {name}: {a['value']} -> {b['value']} {b['unit']} ({b['value'] - a['value']:+d})")
        elif b and not a:
            print(f"  {name}: new, {b['value']} {b['unit']}")
    write_ledger(new)
    print(f"perf_ledger: {len(new)} entries in {os.path.relpath(LEDGER, ROOT)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    u = sub.add_parser("update", help="rerun the recording cases and rewrite test/perf.json")
    u.add_argument("--build", default=os.path.join(ROOT, "build", "fast"))
    u.add_argument("--suite", action="append", default=[], help="SUITE or SUITE:CASE to run too (a new perf_record)")
    args = ap.parse_args()
    update(args)


if __name__ == "__main__":
    main()
