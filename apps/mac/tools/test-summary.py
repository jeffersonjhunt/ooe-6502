#!/usr/bin/env python3
"""A result bundle's counts and failures, one line each: what a run on the Mac runner prints after each scheme.

    python3 -I tools/test-summary.py RESULT.xcresult

Reads `xcrun xcresulttool get test-results summary`, and `... tests` for the names of the skipped tests, so a run that
passes by skipping says what it skipped (Xcode 16 and later). Exit 0 when the bundle says the tests
passed, 1 when it says they did not or cannot be read: a scheme whose tests never ran (a build that failed) has
no summary, and that is a failure too.
"""

import json
import subprocess
import sys


def skipped(path):
    """The skipped test cases' names, from the bundle's tree of tests; none when it cannot be read."""
    try:
        out = subprocess.run(["xcrun", "xcresulttool", "get", "test-results", "tests", "--path", path],
                             capture_output=True, text=True, check=True).stdout
        tree = json.loads(out)
    except (OSError, subprocess.CalledProcessError, ValueError):
        return []
    found, todo = [], list(tree.get("testNodes", []))
    while todo:
        node = todo.pop(0)
        if node.get("nodeType") == "Test Case" and node.get("result") == "Skipped":
            found.append(node.get("nodeIdentifier") or node.get("name", "?"))
        todo.extend(node.get("children", []))
    return found


def main(path):
    try:
        out = subprocess.run(["xcrun", "xcresulttool", "get", "test-results", "summary", "--path", path],
                             capture_output=True, text=True, check=True).stdout
        s = json.loads(out)
    except (OSError, subprocess.CalledProcessError, ValueError) as err:
        print(f"test-summary: {path}: no summary ({err.__class__.__name__}): the tests did not run")
        return 1
    n = {k: s.get(k, 0) for k in ("totalTestCount", "passedTests", "failedTests", "skippedTests", "expectedFailures")}
    print(f"test-summary: {path}: {s.get('result', '?')}: {n['totalTestCount']} tests, {n['passedTests']} passed, "
          f"{n['failedTests']} failed, {n['skippedTests']} skipped, {n['expectedFailures']} expected failures")
    for f in s.get("testFailures", []):
        text = " ".join(str(f.get("failureText", "")).split())
        print(f"test-summary:   FAILED {f.get('targetName', '?')} {f.get('testIdentifierString') or f.get('testName')}: "
              f"{text[:400]}")
    for name in skipped(path):
        print(f"test-summary:   skipped {name}")
    return 0 if s.get("result") == "Passed" and n["failedTests"] == 0 else 1


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1]))
