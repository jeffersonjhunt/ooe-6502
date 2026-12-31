#!/usr/bin/env python3
"""Paths to test labels to suites (hw/testing.md, "The plan", items 2-4), from tools/test-map.txt.

    tools/test_map.py check [--build DIR]          every path git tracks is mapped; the map's labels are real
    tools/test_map.py select --build DIR --out D [--base REV] [--] PATH...
                                                   the suites PATH... choose, for tools/check.sh changed;
                                                   REV, the commit they changed from, for the rule blocks
    tools/test_map.py entries [--build DIR] SUITE...  each suite's CTest entries (a split suite has several)
    tools/test_map.py names --build DIR --out D NAME...
                                                   the suites and steps NAME... choose, for tools/check.sh NAME...
                                                   (a job on the runner, whose clone has no history to diff)

DIR is a configured CMake build of the emulator with its tests (default build/fast): the suites
and their labels are read from it (ctest --show-only=json-v1). `select` prints which path chose which labels
and which suites, and writes to D: suites (the CTest names chosen, one a line), sanitize (those of them
that are the emulator's own: the label emu), steps (the steps beyond ctest: web), labels and cxx (1 if a path is the emulator's C++ or its build, else 0). It fails on a path no rule
maps, so a change can't go unexamined. Its last line, `names: ...`, is the same choice as words `names` takes
(and D/names holds them): what whoever starts a run on the runner passes it.

A NAME is a label a suite carries (test/host/CMakeLists.txt, "Labels"), a suite (test_NAME) or one of its CTest
entries, or one of WORDS, below. `names` writes the same files to D as `select` does. A name that is none of
these is refused (exit 2, nothing written): never skipped.
"""

import argparse
import fnmatch
import json
import os
import re
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAP = os.path.join(REPO, "tools", "test-map.txt")
SPECIAL = {"all", "self", "web", "none", "blocks"}
# The label that marks the emulator's own suites (CPU, bus, machine, devices), the only ones the sanitizers
# run (hw/testing.md, item 4): a kind of suite, not a part, so no path chooses it.
EMU = "emu"
# Suites a change anywhere under these trees chooses, whatever its rule says: test_clock_literals
# (tools/clock_literals.py) looks at the code of every file in the repository for the CPU clock written as a
# number, so any of them can bring one in, a test's own file too. It is a git grep, under a second.
TREES = {"test_clock_literals": ("",)}
# Paths `check` holds to TREES: a card's header, the page, a suite's own file and a tool.
TREE_SAMPLES = ("components/devices/include/usb_card.h", "apps/web/ui/src/main.ts", "test/host/test_flash.cpp",
                "tools/mksndfw.py")
# The steps a label adds beyond its ctest suites.
STEPS = {"web": ["web"]}
# A slow share's entries (test/host/CMakeLists.txt, EMU_SLOW_<name>: <name>_slow_KofM): the diagnostics' long
# cases, re-proving frozen ROMs, run in the full check alone (the owner, 2026-12-18), so `select` never chooses
# them, and the labels they carry alone need no rule.
SLOW = re.compile(r"_slow_\d+of\d+$")
# The words `names` takes besides a label, a suite or an entry (tools/check.sh NAME...).
WORDS = {
    "all": "every suite, the emulator's own under the sanitizers too, and web: what a change to the core chooses",
    "native": "every suite, in the fast build (not the slow shares)",
    "sanitize": "those of the suites named that are the emulator's own (the label emu), under ASan/UBSan too",
    "web": "the WebAssembly build and its tests, vitest, the page builds, the e2e steps",
    "slow": "the slow shares (the long diagnostics' cases: the full check's alone)",
    "none": "no suite and no step: the kit's sums alone",
}


def die(msg):
    print(f"tools/test_map.py: {msg}", file=sys.stderr)
    sys.exit(1)


def read_map(path=MAP):
    rules = []
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            words = line.split()
            if len(words) < 2:
                die(f"{path}:{n}: a pattern and no labels")
            rules.append((n, words[0], words[1:]))
    return rules


def match(rules, path):
    """The first rule that matches path: (line, pattern, labels), or None."""
    for rule in rules:
        _, pattern, _ = rule
        if pattern.endswith("/") and path.startswith(pattern):
            return rule
        if not pattern.endswith("/") and fnmatch.fnmatchcase(path, pattern):
            return rule
    return None


def tracked():
    out = subprocess.run(["git", "-c", "safe.directory=*", "-C", REPO, "ls-files", "-z"],
                         check=True, capture_output=True).stdout
    return [p for p in out.decode().split("\0") if p]


def ctest_json(build):
    """ctest --show-only=json-v1 for a build, run on a copy of its CTestTestfile.cmake files: ctest writes
    Testing/Temporary/LastTest.log wherever it runs, even to list, and in the build itself that would clobber
    the log of a run in progress (this runs inside one, as a test) or just finished (tools/check.sh reads it).
    A path the listing gives inside the copy (a test's WORKING_DIRECTORY, by default the directory of its
    CTestTestfile.cmake) is put back into the build, since the copy is gone when this returns."""
    import shutil
    import tempfile
    build = os.path.abspath(build)
    with tempfile.TemporaryDirectory(prefix="ctest_json.") as tmp:
        for root, _, names in os.walk(build):
            if "CTestTestfile.cmake" in names:
                dest = os.path.join(tmp, os.path.relpath(root, build))
                os.makedirs(dest, exist_ok=True)
                shutil.copy(os.path.join(root, "CTestTestfile.cmake"), dest)
        out = subprocess.run(["ctest", "--test-dir", tmp, "--show-only=json-v1"],
                             check=True, capture_output=True, text=True).stdout
        copies = {tmp, os.path.realpath(tmp)}
    return _into_build(json.loads(out), copies, build)


# A test CMake registers, as it writes it into a CTestTestfile.cmake: add_test([=[NAME]=] "COMMAND" "ARG"...).
_ADD_TEST = re.compile(r'^\s*add_test\(\[(=*)\[(.*?)\]\1\]((?:\s+"(?:[^"\\]|\\.)*")*)\)\s*$')


def registered(build):
    """{test name: [command words]} of the add_test lines in a build's CTestTestfile.cmake files (a line in
    another form is left out: its entry keeps what ctest says)."""
    found = {}
    for root, _, names in os.walk(os.path.abspath(build)):
        if "CTestTestfile.cmake" not in names:
            continue
        with open(os.path.join(root, "CTestTestfile.cmake"), encoding="utf-8") as f:
            for line in f:
                m = _ADD_TEST.match(line)
                if m:
                    words = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(3))
                    found[m.group(2)] = [re.sub(r'\\(.)', r'\1', w) for w in words]
    return found


def _into_build(doc, copies, build):
    """doc with every string that is a path in one of the directories `copies` made a path in build instead."""
    if isinstance(doc, dict):
        return {k: _into_build(v, copies, build) for k, v in doc.items()}
    if isinstance(doc, list):
        return [_into_build(v, copies, build) for v in doc]
    if isinstance(doc, str):
        for copy in copies:
            if doc == copy:
                return build
            if doc.startswith(copy + os.sep):
                return os.path.join(build, doc[len(copy) + 1:])
    return doc


def suites(build, doc=None):
    """{ctest name: (set of labels, [command words])} from a configured build (or its ctest_json, doc)."""
    if not os.path.isdir(build):
        die(f"{build}: no build there (cmake --preset fast first)")
    found = {}
    # ctest leaves out the command of an entry whose binary isn't built yet, so which suite such an entry runs
    # would hang on what was built (test_dormann's entries, named for their images, were no suite at all in a
    # build only configured): such an entry's command is the one its CTestTestfile.cmake registers.
    commands = registered(build)
    for t in (doc or ctest_json(build))["tests"]:
        labels = set()
        for prop in t.get("properties", []):
            if prop["name"] == "LABELS":
                labels = set(prop["value"])
        found[t["name"]] = (labels, t.get("command") or commands.get(t["name"], []))
    if not found:
        die(f"{build}: ctest lists no tests")
    return found


def stem(word):
    return os.path.splitext(os.path.basename(word))[0]


def named_for(tests, name):
    """The CTest entries of the suite named `name`: those whose command runs test/host's `name` binary or script."""
    # ctest leaves out a command whose binary isn't built yet: such an entry is the suite by its own name.
    return {t for t, (_, cmd) in tests.items() if any(stem(w) == name for w in cmd) or (not cmd and t == name)}


def resolve(tests, path, labels, base=None, names=None):
    """(the labels, the suites) a rule's labels choose for path; base, the commit `blocks` reads the path's
    changed lines against (None: `blocks` is `all`). names, a set: the words that make the same choice when
    given to `names` are added to it (pick, below)."""
    all_labels = set().union(*(l for l, _ in tests.values()))
    chosen_labels, chosen = set(), set()
    names = set() if names is None else names
    for label in labels:
        if label == "none":
            continue
        if label == "blocks":
            got = blocks_suites(tests, path, base)
            if got is not None:
                chosen_labels |= got[0]
                chosen |= got[1]
                names |= got[1] | ({"web"} & got[0])
                continue
            label = "all"
        if label == "all":
            chosen_labels |= (all_labels - {EMU}) | {"web"}
            chosen |= set(tests)
            names |= {"native", "web"}
        elif label == "self":
            chosen |= named_for(tests, stem(path))
            if named_for(tests, stem(path)):
                names.add(stem(path))
            if stem(path) in web_suites():
                chosen_labels.add("web")  # the web preset runs it too (tools/web_build.sh)
                names.add("web")
        elif label.startswith("test_"):
            chosen |= named_for(tests, label)
            names.add(label)
            if label in web_suites():
                chosen_labels.add("web")
                names.add("web")
        else:
            chosen_labels.add(label)
            chosen |= {t for t, (l, _) in tests.items() if label in l}
            names.add(label)
    for suite, trees in TREES.items():
        if path.startswith(trees):
            chosen |= tree_suite(tests, suite)
            names.add(suite)
    return chosen_labels, chosen


def tree_suite(tests, suite):
    """A TREES suite's CTest entries: by its own name (a script's entry is named for the suite, not its file)."""
    return named_for(tests, suite) | ({suite} & set(tests))


def _cmake(path):
    with open(os.path.join(REPO, path), encoding="utf-8") as f:
        return "\n".join(line.split("#", 1)[0] for line in f)


HOST_CMAKE = "test/host/CMakeLists.txt"
WEB_CMAKE = "apps/web/CMakeLists.txt"

# --- `blocks`: the suites whose definitions a change to the host tests' CMakeLists.txt touches -------------
# (hw/testing.md, item 9). The file is read as CMake reads it, a command a statement. A statement at the top
# level that defines one suite and nothing else belongs to that suite: emu_add_test(X), emu_add_test_exe(X),
# set(EMU_SPLIT_X ...) and the other selection variables, emu_suite_properties(X ...),
# set_tests_properties(X PROPERTIES ...), add_dependencies(X ...), target_*(X ...), add_test(NAME X ...); and
# a line `X "labels"` of the labels table, set(EMU_TEST_LABELS ...). A comment or blank line goes with the
# statement after it. Anything else is shared: the functions, a statement inside an if, foreach or function
# (the web preset's list among them), a variable, a build step, find_package, the labels table's head and its
# tail. A changed line there, or a text that doesn't parse, chooses every suite, as `all` does.
BLOCK_OPEN = {"if", "foreach", "while", "function", "macro", "block"}
BLOCK_CLOSE = {"endif", "endforeach", "endwhile", "endfunction", "endmacro", "endblock"}
SUITE_NAME = re.compile(r"test_\w+")
SUITE_VAR = re.compile(r"EMU_(?:SPLIT_ALONE|SPLIT|SLOW_SPLIT|SLOW_LABEL|SLOW)_(test_\w+)")
LABEL_LINE = re.compile(r"\s*(test_\w+)\s+\"[^\"]*\"\s*(#.*)?")
# Test properties that tie one suite's entries to another's: a statement setting one is shared.
COUPLING = re.compile(r"FIXTURES_\w+|DEPENDS|RESOURCE_LOCK|RESOURCE_GROUPS|RUN_SERIAL")
ONE_SUITE_FIRST = {"emu_add_test", "emu_add_test_exe", "emu_suite_properties", "add_dependencies",
                   "target_compile_definitions", "target_compile_options", "target_link_libraries",
                   "target_link_options", "target_include_directories"}


def cmake_statements(text):
    """The statements of a CMake text: [(first line, last line, depth, command, words, flat)], lines counted
    from 1; depth, the blocks (if, foreach, function...) it is inside; words, its arguments with each quoted
    one as "" and comments left out; flat, False if an argument holds a parenthesis outside quotes or a quoted
    one runs over a line end. None if it doesn't parse (a bracket argument or comment, a parenthesis or quote
    left open, a block not closed)."""
    bracket = re.compile(r"#?\[=*\[")
    word = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
    out, i, n, line, depth = [], 0, len(text), 1, 0
    while i < n:
        c = text[i]
        if c == "\n":
            line += 1
            i += 1
        elif c in " \t\r":
            i += 1
        elif c == "#":
            if bracket.match(text, i):
                return None
            j = text.find("\n", i)
            i = n if j < 0 else j
        else:
            m = word.match(text, i)
            if not m:
                return None
            cmd, i = m.group(0).lower(), m.end()
            while i < n and text[i] in " \t":
                i += 1
            if i >= n or text[i] != "(":
                return None
            first, nest, flat, args = line, 1, True, []
            i += 1
            while nest:
                if i >= n:
                    return None
                c = text[i]
                if c == "\n":
                    line += 1
                    args.append(" ")
                elif c == '"':
                    j = i + 1
                    while j < n and text[j] != '"':
                        j += 2 if text[j] == "\\" else 1
                    if j >= n:
                        return None
                    if "\n" in text[i:j]:
                        flat = False
                        line += text.count("\n", i, j)
                    args.append('""')
                    i = j
                elif c == "#" or c == "[":
                    if bracket.match(text, i):
                        return None
                    if c == "#":
                        j = text.find("\n", i)
                        if j < 0:
                            return None
                        i = j - 1
                    else:
                        args.append(c)
                elif c == "(":
                    nest += 1
                    flat = False
                elif c == ")":
                    nest -= 1
                elif c == "\\":
                    args.append(text[i:i + 2])
                    i += 1
                else:
                    args.append(c)
                i += 1
            if cmd in BLOCK_CLOSE:
                depth -= 1
                if depth < 0:
                    return None
            out.append((first, line, depth, cmd, "".join(args).split(), flat))
            if cmd in BLOCK_OPEN:
                depth += 1
    return out if depth == 0 else None


def statement_suites(cmd, words, depth, flat):
    """The one suite a statement defines, as {name}; None if the statement is shared."""
    if depth or not flat or not words:
        return None
    first = words[0]
    if cmd in ("emu_add_test", "emu_add_test_exe") and len(words) != 1:
        return None
    if cmd in ("set_tests_properties", "emu_suite_properties") and any(COUPLING.fullmatch(w) for w in words):
        return None  # it ties the suite to others' entries (a fixture, an order, a lock): shared
    if cmd in ONE_SUITE_FIRST:
        return {first} if SUITE_NAME.fullmatch(first) else None
    if cmd == "set":
        m = SUITE_VAR.fullmatch(first)
        return {m.group(1)} if m else None
    if cmd == "set_tests_properties":
        return {first} if len(words) > 1 and words[1] == "PROPERTIES" and SUITE_NAME.fullmatch(first) else None
    if cmd == "add_test" and len(words) > 1 and words[0] == "NAME" and SUITE_NAME.fullmatch(words[1]):
        return {words[1]}
    return None


def line_owners(text):
    """For each line of a CMake text (index 0 is line 1), the suites it belongs to ({name}), or None if it is
    shared; None for the whole text if it doesn't parse."""
    stmts = cmake_statements(text)
    if stmts is None:
        return None
    lines = text.split("\n")
    owners = [None] * len(lines)
    # The web preset reads the file down to the end of its if(EMSCRIPTEN) block (its return()): every statement
    # to there is the web build's as well as the native one's, so shared. No such block: the whole text shared.
    web_end = None
    for k, (first, last, depth, cmd, words, flat) in enumerate(stmts):
        if cmd == "if" and depth == 0 and words == ["EMSCRIPTEN"]:
            web_end = next((s[1] for s in stmts[k + 1:] if s[3] == "endif" and s[2] == 0), None)
            break
    if web_end is None:
        return None
    done = 0  # the lines before this are given
    for first, last, depth, cmd, words, flat in stmts:
        own = statement_suites(cmd, words, depth, flat) if first > web_end else None
        owners[done:first - 1] = [own] * (first - 1 - done)  # the comments and blank lines before it
        if cmd == "set" and words and words[0] == "EMU_TEST_LABELS" and depth == 0 and flat:
            for k in range(first - 1, last):
                m = LABEL_LINE.fullmatch(lines[k])
                owners[k] = {m.group(1)} if m else None  # the head, and the line that closes it, shared
        else:
            owners[first - 1:last] = [own] * (last - first + 1)
        done = last
    return owners  # the lines after the last statement: None


def cmake_blocks(old, new):
    """The suites whose definitions differ between two texts of the host tests' CMakeLists.txt, from the lines
    that differ (difflib, as a diff finds them: a removed line read in the old text, an added one in the new);
    None, so every suite, if a changed line is shared, either text is missing or doesn't parse, or none
    differs."""
    import difflib
    if old is None or new is None:
        return None
    old_own, new_own = line_owners(old), line_owners(new)
    if old_own is None or new_own is None:
        return None
    a, b = old.split("\n"), new.split("\n")
    chosen = set()
    for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
        if tag == "equal":
            continue
        for own in old_own[i1:i2] + new_own[j1:j2]:
            if own is None:
                return None
            chosen |= own
    return chosen or None


def at_base(base, path):
    """path's text at commit base, or None if it isn't there."""
    r = subprocess.run(["git", "-c", "safe.directory=*", "-C", REPO, "show", f"{base}:{path}"],
                       capture_output=True)
    return r.stdout.decode("utf-8") if r.returncode == 0 else None


def in_tree(path):
    """path's text in the work tree, or None if it isn't there."""
    try:
        with open(os.path.join(REPO, path), encoding="utf-8") as f:
            return f.read()
    except OSError:
        return None


def blocks_suites(tests, path, base, texts=None):
    """`blocks` for path against commit base: (the labels, the CTest entries). The entries: those of the suites
    its changed lines define, and test_test_map's (it reads the labels table and the web preset's list). The
    labels: those entries' own (so the steps outside ctest that run them still run), and web if the web preset runs one of them.
    None, so every suite, if base is None, cmake_blocks says every suite, or a suite it names has no entry in
    this build (a target named test_ that is no suite). texts: (old, new) in place of the commit's and the work
    tree's (the selftest)."""
    if base is None:
        return None
    old, new = texts if texts else (at_base(base, path), in_tree(path))
    names = cmake_blocks(old, new)
    if not names:
        return None
    got = set()
    for name in names:
        entries = named_for(tests, name) | ({name} & set(tests))
        if not entries:
            return None
        got |= entries
    got |= {"test_test_map"} & set(tests)
    labels = set().union(*(tests[t][0] for t in got)) - {EMU}
    if {stem(w) for t in got for w in tests[t][1]} & web_suites():
        labels.add("web")  # the web preset runs one of them too
    return labels, got


# A host tests' CMakeLists.txt in small, with each kind of statement `blocks` reads: the selftests' sample, so they
# check `blocks` itself and not what the real file holds today.
SAMPLE_CMAKE = """\
function(emu_add_test name)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${EMU_TEST_ENV_CLEAR}"
            SKIP_RETURN_CODE 77 TIMEOUT 120) # a hang fails, not stalls
endfunction()

if(EMSCRIPTEN)
    foreach(name test_backplane test_oodos_card)
        emu_add_test(${name})
    endforeach()
    target_compile_definitions(test_backplane PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    return()
endif()

emu_add_test(test_lcd)
emu_add_test(test_oodos_e2e)
set_tests_properties(test_oodos_e2e PROPERTIES TIMEOUT 600)
# Its cases in three.
set(EMU_SPLIT_test_bios_sd 3)
emu_add_test(test_bios_sd)
emu_add_test(test_oodos_card)
target_compile_definitions(test_oodos_card PRIVATE EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd")
set(EMU_TEST_ROMS "${CMAKE_CURRENT_LIST_DIR}/roms")
emu_add_test(test_disasm)
if(EMU_CA65 AND EMU_LD65)
    target_compile_definitions(test_disasm PRIVATE EMU_CA65="${EMU_CA65}" EMU_LD65="${EMU_LD65}")
endif()
emu_add_test(test_trace_diff)

set(EMU_TEST_LABELS
    test_lcd                    "emu lcd"
    test_oodos_e2e              "oodos"
    test_bios_sd                "bios sd"
    test_oodos_card             "oodos bios sd"
    test_disasm                 "debug"
    test_trace_diff             "debug"
)
"""


def selftest_cmake_blocks():
    """`blocks` on doctored copies of SAMPLE_CMAKE (check runs it): a line of one suite's definition chooses that
    suite alone, a shared line every suite. The number of problems."""
    text = SAMPLE_CMAKE
    if line_owners(text) is None:
        print("blocks: the sample doesn't parse")
        return 1
    problems = 0

    def edit(pairs, want, why):
        nonlocal problems
        new = text
        for old, rep in pairs:
            if text.count(old) != 1:
                print(f"blocks: {why}: {old!r} isn't in the sample once")
                problems += 1
                return
            new = new.replace(old, rep)
        got = cmake_blocks(text, new)
        if got != want:
            print(f"blocks: {why}: chose {' '.join(sorted(got)) if got else 'every suite'}, "
                  f"want {' '.join(sorted(want)) if want else 'every suite'}")
            problems += 1

    demos = ("set_tests_properties(test_oodos_e2e PROPERTIES TIMEOUT 600)",
             "set_tests_properties(test_oodos_e2e PROPERTIES TIMEOUT 900)")
    body = ("SKIP_RETURN_CODE 77 TIMEOUT 120) # a hang fails, not stalls",
            "SKIP_RETURN_CODE 77 TIMEOUT 121) # a hang fails, not stalls")
    i = text.find("set(EMU_SPLIT_test_bios_sd ")
    split = text[i:text.index("\n", i)] if i >= 0 else "set(EMU_SPLIT_test_bios_sd "
    # One suite's lines: its properties, its split, its line in the labels table, a suite registered.
    edit([demos], {"test_oodos_e2e"}, "test_oodos_e2e's TIMEOUT")
    edit([(split, split + " # a comment")], {"test_bios_sd"}, "test_bios_sd's split")
    edit([('    test_trace_diff             "debug"', '    test_trace_diff             "debug sd"')],
         {"test_trace_diff"}, "test_trace_diff's labels")
    edit([("emu_add_test(test_lcd)\n", "emu_add_test(test_lcd)\nemu_add_test(test_lcd2)\n")], {"test_lcd2"},
         "a suite registered")
    # Shared lines: emu_add_test's body (alone, and with one suite's line), the web preset's block, the
    # test ROMs' folder, the labels table's head, a parenthesis left open.
    edit([body], None, "emu_add_test's body")
    edit([body, demos], None, "emu_add_test's body and test_oodos_e2e's TIMEOUT")
    edit([("    target_compile_definitions(test_backplane PRIVATE EMU_MACHINE_DIR=",
           "    target_compile_definitions(test_backplane PRIVATE EMU_X=1 EMU_MACHINE_DIR=")], None,
         "the if(EMSCRIPTEN) block")
    edit([("    target_compile_definitions(test_disasm PRIVATE EMU_CA65=",
           "    target_compile_definitions(test_disasm PRIVATE EMU_X=1 EMU_CA65=")], None,
         "test_disasm's line inside an if (the tools it needs found or not)")
    edit([('set(EMU_TEST_ROMS "', 'set(EMU_TEST_ROMS  "')], None, "the test ROMs' folder")
    edit([("set(EMU_TEST_LABELS\n", "set(EMU_TEST_LABELS # the table\n")], None, "the labels table's head")
    edit([("emu_add_test(test_lcd)\n", "emu_add_test(test_lcd\n")], None, "a parenthesis left open")
    # Above the end of the if(EMSCRIPTEN) block the web preset reads too: a suite's line there is shared.
    edit([("\nif(EMSCRIPTEN)\n", "\nemu_add_test(test_lcd2)\nif(EMSCRIPTEN)\n")], None,
         "a suite registered above if(EMSCRIPTEN)")
    edit([("\nif(EMSCRIPTEN)\n", "\nset(EMU_SPLIT_test_via 2)\nif(EMSCRIPTEN)\n")], None,
         "a suite split above if(EMSCRIPTEN)")
    # A property that ties a suite to others' entries (a fixture, an order, a lock).
    edit([(demos[0], demos[0][:-1] + " RESOURCE_LOCK card)")], None, "test_oodos_e2e given a RESOURCE_LOCK")
    return problems + selftest_blocks_suites(text)


def selftest_blocks_suites(text):
    """blocks_suites' own rules, on a made-up build: the steps of the suites chosen, test_test_map added, and
    every suite for a suite with no entry or no base. The number of problems."""
    problems = 0
    tests = {"test_oodos_card": ({"oodos", "bios", "sd"}, ["/b/test_oodos_card"]),
             "test_bios_sd_1of3": ({"bios", "sd"}, ["/b/test_bios_sd"]),
             "test_bios_sd_cases": ({"bios", "split"}, ["python3", "check_split.py", "/b", "/b/test_bios_sd"]),
             "test_lcd": ({"emu", "lcd"}, ["/b/test_lcd"]),
             "test_test_map": ({"tools"}, ["python3", "test_map.py", "check"])}
    card = "\ntarget_compile_definitions(test_oodos_card PRIVATE"
    demos = "set_tests_properties(test_oodos_e2e PROPERTIES TIMEOUT 600)"
    i = text.find("set(EMU_SPLIT_test_bios_sd ")
    split = text[i:text.index("\n", i)] if i >= 0 else "set(EMU_SPLIT_test_bios_sd "
    for old in (card, demos, split):
        if text.count(old) != 1:
            print(f"blocks_suites: {old!r} isn't in the sample once")
            problems += 1
    if problems:
        return problems

    def run(old, new, base, why, check):
        nonlocal problems
        kept = _texts.get(HOST_CMAKE)
        _texts[HOST_CMAKE] = text  # web_suites(): the sample's list
        try:
            got = blocks_suites(tests, HOST_CMAKE, base, (text, text.replace(old, new)))
        finally:
            if kept is None:
                _texts.pop(HOST_CMAKE, None)
            else:
                _texts[HOST_CMAKE] = kept
        msg = check(got)
        if msg:
            print(f"blocks_suites: {why}: {msg}")
            problems += 1

    def steps(got):
        return {x for l in got[0] if l in STEPS for x in STEPS[l]}

    run(card, card + " EMU_X=1", "base", "test_oodos_card's definitions",
        lambda g: "chose every suite" if g is None else
        (None if g[1] == {"test_oodos_card", "test_test_map"} and steps(g) == {"web"}
         else f"chose {sorted(g[1])}, steps {sorted(steps(g))}; want test_oodos_card test_test_map, web (the web preset runs it)"))
    run(split, split + " # a comment", "base", "test_bios_sd's split",
        lambda g: None if g and g[1] == {"test_bios_sd_1of3", "test_bios_sd_cases", "test_test_map"}
        else f"chose {sorted(g[1]) if g else 'every suite'}; want its share, its _cases and test_test_map")
    run(demos, demos.replace("600", "900"), "base", "a suite with no entry in the build",
        lambda g: None if g is None else f"chose {sorted(g[1])}, want every suite")
    run(card, card + " EMU_X=1", None, "no base",
        lambda g: None if g is None else f"chose {sorted(g[1])}, want every suite")
    return problems
_texts = {}  # check --web-cmake/--host-cmake: another text for one of those (a doctored copy, to see it fail)


def web_suites():
    """The suites the web preset builds and runs under node: the list in test/host/CMakeLists.txt's
    if(EMSCRIPTEN) block."""
    text = _texts.get(HOST_CMAKE) or _cmake(HOST_CMAKE)
    if "if(EMSCRIPTEN)" not in text:
        return set()
    block = text[text.index("if(EMSCRIPTEN)"):]
    m = re.search(r"foreach\(name\s+([^)]*)\)", block)
    return set(m.group(1).split()) if m else set()


def web_inputs(paths):
    """The tracked paths in oo1.wasm, the page's core: every file of the libraries it links, in the closure
    of target_link_libraries from apps/web/CMakeLists.txt's oo1, and every machines/ file those CMake files
    or apps/web's embed. Read from the CMake files, so a library or an embedded file added there is held to
    the map's `web` without a word here. Returns (paths, the libraries, problems): a derivation that finds
    nothing (no suites, no closure, no emu_session in it, a library linked with no add_library) is a problem,
    not a pass."""
    problems = []
    libs = {}  # emu_x: (its component directory, the emu_ libraries it links)
    for p in paths:
        if re.fullmatch(r"components/[^/]+/CMakeLists.txt", p):
            text = _cmake(p)
            # A library built once a variant (cmake/variants.cmake) is named by emu_variant_target(VAR emu_x ${v}):
            # read as its plain name, the one oo1 links.
            names = dict(re.findall(r"emu_variant_target\((\w+)\s+(emu_\w+)\s+\$\{v\}\)", text))
            text = re.sub(r"\$\{(\w+)\}", lambda m: names.get(m.group(1), m.group(0)), text)
            for name in re.findall(r"add_library\((emu_\w+)", text):
                libs[name] = (os.path.dirname(p) + "/", set())
            for name, args in re.findall(r"target_link_libraries\((emu_\w+)([^)]*)\)", text):
                if name in libs:
                    libs[name][1].update(re.findall(r"\bemu_\w+", args))
    web = _texts.get(WEB_CMAKE) or _cmake(WEB_CMAKE)
    todo = set()
    for args in re.findall(r"target_link_libraries\(oo1([^)]*)\)", web):
        todo |= set(re.findall(r"\bemu_\w+", args))
    seen = set()
    while todo:
        lib = todo.pop()
        if lib in seen:
            continue
        if lib not in libs:
            problems.append(f"{lib}: linked into oo1's closure, but no component CMakeLists.txt has its add_library")
            seen.add(lib)
            continue
        seen.add(lib)
        todo |= libs[lib][1]
    if not seen:
        problems.append(f"{WEB_CMAKE}: no target_link_libraries(oo1 emu_...) found, so no link closure")
    elif "emu_session" not in seen:
        problems.append(f"oo1's link closure ({' '.join(sorted(seen))}) has no emu_session")
    if not web_suites():
        problems.append(f"{HOST_CMAKE}: no suite list in its if(EMSCRIPTEN) block")
    dirs = {libs[l][0] for l in seen if l in libs}
    texts = [web] + [_cmake(d + "CMakeLists.txt") for d in dirs]
    machines = {m for t in texts for m in re.findall(r"\$\{PROJECT_SOURCE_DIR\}/(machines/[\w.-]+)", t)}
    out = {p for p in paths if any(p.startswith(d) for d in dirs) and not p.endswith("CMakeLists.txt")}
    out |= {p for p in paths if p in machines}
    out |= {f"test/host/{n}.cpp" for n in web_suites()} & set(paths)
    return out, sorted(seen), problems


def is_cxx(path):
    """The emulator's C++, or what builds it: what the sanitizer build checks."""
    if path.startswith(("apps/web/", "tools/", "oo1/")):
        return False
    return path.endswith((".cpp", ".h", ".hpp", ".cc", "CMakeLists.txt", ".cmake", "CMakePresets.json"))


def examined_nothing(words, chosen, labels, path):
    """True if a path's rule (its words) chose no suite and no step for it, so the branch's checks examined
    nothing for it: a self rule for a suite no CMake file registers, a label no suite carries. A path gone from
    the work tree (deleted, as a removed suite's file is) needs nothing examined: its removal is checked by
    whatever its rule's labels chose, or by none."""
    if set(words) == {"none"} or chosen or any(x in STEPS for x in labels):
        return False
    return os.path.exists(os.path.join(REPO, path))


def needs_rule(path):
    """True if a path must match a rule: every path in the work tree. A path gone from it (deleted, as a removed
    folder's files are) needs none, so the map needn't keep a rule that matches nothing tracked (the owner,
    2026-11-24)."""
    return os.path.exists(os.path.join(REPO, path))


def selftest_examined_nothing():
    """examined_nothing's and needs_rule's rules on a path that is there and one that isn't (check runs it): the
    number of problems."""
    problems = 0
    for path, want in (("tools/test_map.py", True), ("test/host/no_such_folder_gone/gone.s", False)):
        if needs_rule(path) != want:
            print(f"needs_rule: {path} should be {want}")
            problems += 1
    for path, want in (("tools/test_map.py", True), ("test/host/test_no_such_suite_gone.cpp", False)):
        if examined_nothing(["self"], set(), set(), path) != want:
            print(f"examined_nothing: {path} (a self rule, no suite) should be {want}")
            problems += 1
    if examined_nothing(["none"], set(), set(), "tools/test_map.py"):
        print("examined_nothing: a none rule examines nothing by choice")
        problems += 1
    return problems


def cmd_check(args):
    rules = read_map(args.map)
    paths = tracked()
    bad = [p for p in paths if match(rules, p) is None]
    for p in bad:
        print(f"unmapped: {p}")
    used = set()
    for p in paths:
        r = match(rules, p)
        if r:
            used.add(r[0])
    problems = len(bad) + selftest_examined_nothing() + selftest_cmake_blocks()
    for n, pattern, _ in rules:
        if n not in used:
            print(f"{args.map}:{n}: {pattern} matches no tracked path")
            problems += 1
    if args.build:
        doc = ctest_json(args.build)
        tests = suites(args.build, doc)
        all_labels = set().union(*(l for l, _ in tests.values()))
        for t, (l, _) in sorted(tests.items()):
            if not l:
                print(f"{t}: no labels")
                problems += 1
        # Each entry's working directory is one that is there: tools/test_coverage.py runs the suites in
        # them, and a listing that left them in ctest_json's copy of the build named a directory gone.
        for t in doc["tests"]:
            wd = {p["name"]: p["value"] for p in t.get("properties", [])}.get("WORKING_DIRECTORY")
            if wd is None or not os.path.isdir(wd):
                print(f"{t['name']}: its working directory {wd} is not there")
                problems += 1
        chosen_by_map = set()
        for n, pattern, labels in rules:
            for label in labels:
                if label in SPECIAL:
                    continue
                if label == EMU:
                    print(f"{args.map}:{n}: {EMU} is a kind of suite, not a part a path can choose")
                    problems += 1
                    continue
                if label.startswith("test_"):
                    if not named_for(tests, label):
                        print(f"{args.map}:{n}: {label} is no suite")
                        problems += 1
                elif label not in all_labels:
                    print(f"{args.map}:{n}: {label} is no suite's label")
                    problems += 1
                chosen_by_map.add(label)
        slow_only = {l for l in all_labels if all(SLOW.search(t) for t, (ls, _) in tests.items() if l in ls)}
        # `names` (tools/check.sh NAME...): a word that is nothing is refused, never skipped; each of WORDS is taken.
        if pick(tests, ["no_such_name"])[3] != ["no_such_name"] or pick(tests, sorted(WORDS))[3]:
            print("names: an unknown word must be refused, and each of WORDS taken")
            problems += 1
        for label in sorted(all_labels - chosen_by_map - slow_only - {EMU}):
            print(f"label {label}: no path chooses it, but a suite carries it")
            problems += 1
        # A change under a tree TREES names chooses its suite, whatever the path's rule (a sample of each kind).
        for suite in TREES:
            if not tree_suite(tests, suite):
                print(f"TREES: {suite} is no suite")
                problems += 1
                continue
            for p in TREE_SAMPLES:
                r = match(rules, p)
                if r and not resolve(tests, p, r[2])[1] & tree_suite(tests, suite):
                    print(f"{p}: its change doesn't choose {suite} (TREES)")
                    problems += 1
        for p in paths:
            r = match(rules, p)
            if r and "self" in r[2] and not named_for(tests, stem(p)):
                print(f"{p}: self, but no suite is named {stem(p)}")
                problems += 1
    # Everything in the page's core, or run by the web preset's tests, must choose `web` (or `all`).
    for opt, key in ((args.web_cmake, WEB_CMAKE), (args.host_cmake, HOST_CMAKE)):
        if opt:
            with open(opt, encoding="utf-8") as f:
                _texts[key] = "\n".join(line.split("#", 1)[0] for line in f)
    inputs, libs, derive_problems = web_inputs(paths)
    for msg in derive_problems:
        print(msg)
        problems += 1
    for p in sorted(inputs):
        r = match(rules, p)
        if not r:
            continue
        words = set(r[2])
        named = stem(p) in web_suites() and "self" in words
        if not (words & {"web", "all"} or named):
            print(f"{p}: in oo1.wasm or the web preset's tests ({' '.join(libs)}), but its rule ({r[1]}) doesn't choose web")
            problems += 1
    print(f"{len(paths)} tracked paths, {len(rules)} rules, {len(inputs)} in the web build, {problems} problem(s)")
    return 1 if problems else 0


def cmd_select(args):
    rules = read_map(args.map)
    tests = suites(args.build)
    if not args.paths:
        die("no paths")
    labels, chosen, unmapped, chose_nothing, cxx = set(), set(), [], [], False
    names = set()
    print("paths, and the labels and suites each chose:")
    for p in args.paths:
        r = match(rules, p)
        if r is None:
            if not needs_rule(p):
                print(f"  {p}: deleted, no rule: nothing to examine")
                continue
            unmapped.append(p)
            print(f"  {p}: NOT IN THE MAP")
            continue
        n, pattern, words = r
        l, s = resolve(tests, p, words, args.base, names)
        labels |= l
        chosen |= s
        # A rule of `all` is the whole gate, the sanitizer tier too, whatever the path (R146-1: a pin, a tool every
        # suite depends on): its words are `native sanitize web`, as for the emulator's C++.
        cxx = cxx or is_cxx(p) or "all" in words
        what = " ".join(words)
        nothing = examined_nothing(words, s, l, p)
        if nothing:
            chose_nothing.append(p)
        gone = "" if os.path.exists(os.path.join(REPO, p)) else ": deleted"
        print(f"  {p}: {what} (line {n}, {pattern}): {len(s)} suite(s){': NOTHING' if nothing else gone}")
        if "blocks" in words:
            got = blocks_suites(tests, p, args.base)
            got = got[1] if got is not None else None
            print(f"    blocks: {'the definitions of ' + ' '.join(sorted(got)) if got is not None else 'a shared line (or no --base): every suite'}")
    if unmapped:
        print(f"{len(unmapped)} path(s) not in {args.map}: add a rule for each", file=sys.stderr)
        return 1
    slow = {t for t in chosen if SLOW.search(t)}
    if slow:
        chosen -= slow
        print(f"left to the full check: {' '.join(sorted(slow))} (a slow share)")
    if chose_nothing:
        print(f"{len(chose_nothing)} path(s) whose rule chose no suite and no step: register the suite "
              f"(emu_add_test, a line in the labels table) or fix the rule", file=sys.stderr)
        return 1
    sanitize = sorted(t for t in chosen if EMU in tests[t][0]) if cxx else []
    steps = sorted({step for l in labels if l in STEPS for step in STEPS[l]})
    print(f"labels: {' '.join(sorted(labels)) or '(none)'}")
    print(f"suites ({len(chosen)}): {' '.join(sorted(chosen)) or '(none)'}")
    if cxx:
        print(f"under the sanitizers ({len(sanitize)}): {' '.join(sanitize) or '(none)'}")
    else:
        print("under the sanitizers: none (no path is the emulator's C++)")
    print(f"steps beyond ctest: {' '.join(steps) or '(none)'}")
    # The same choice as words for `names` (tools/check.sh NAME..., a run on the runner): every suite says it all.
    if sanitize:
        names.add("sanitize")
    if "native" in names:
        names &= set(WORDS)
    # (the slow shares are left to the full check, above: neither an entry of theirs nor a label of their own)
    slow_own = {l for t in tests if SLOW.search(t) for l in tests[t][0]} - \
               {l for t in tests if not SLOW.search(t) for l in tests[t][0]}
    names = sorted(n for n in names if not SLOW.search(n) and n not in slow_own) or ["none"]
    # Held here, where the words are made: they choose what the paths chose, or a run on the runner would test
    # something else than `changed` does at a desk.
    if pick(tests, names) != (chosen, sanitize, steps, []):
        die(f"the names ({' '.join(names)}) do not make the choice the paths made: `names` and `select` disagree")
    print(f"names: {' '.join(names)}")
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "names"), "w", encoding="utf-8") as f:
        f.write(" ".join(names) + "\n")
    # The labels the chosen entries carry: what decides the tools they need (an eater suite is chosen by
    # via, acia, lcd and self as well as by eater).
    entry_labels = sorted(set().union(*(tests[t][0] for t in chosen)) if chosen else set())
    for name, items in (("suites", sorted(chosen)), ("sanitize", sanitize), ("steps", steps),
                        ("labels", sorted(labels)), ("entry_labels", entry_labels)):
        with open(os.path.join(args.out, name), "w", encoding="utf-8") as f:
            f.write("".join(f"{i}\n" for i in items))
    with open(os.path.join(args.out, "cxx"), "w", encoding="utf-8") as f:
        f.write("1\n" if cxx else "0\n")
    return 0


def pick(tests, words):
    """(the suites, those of them under the sanitizers, the steps) the words choose; the words that are no label,
    suite, entry or one of WORDS."""
    all_labels = set().union(*(l for l, _ in tests.values()))
    slow = {t for t in tests if SLOW.search(t)}
    chosen, exact, unknown = set(), set(), []
    for w in words:
        if w in ("all", "native"):
            chosen |= set(tests)
        elif w in WORDS:
            pass
        elif w in all_labels:
            got = {t for t, (l, _) in tests.items() if w in l}
            chosen |= got
            if got <= slow:
                exact |= got  # a label the slow shares alone carry (diagslow) names them
        elif named_for(tests, w) or w in tests:
            chosen |= named_for(tests, w)
            exact |= {w} & set(tests)
        else:
            unknown.append(w)
    # A slow share runs when `slow` says so or it is named itself, as an entry or by a label of its own: never
    # by its suite or another label.
    chosen = (chosen - slow) | exact | (slow if "slow" in words else set())
    sanitize = sorted(t for t in chosen if EMU in tests[t][0]) if {"all", "sanitize"} & set(words) else []
    steps = ["web"] if {"all", "web"} & set(words) else []
    return chosen, sanitize, steps, unknown


def cmd_names(args):
    """What the names choose, written to --out as `select` writes it (suites, sanitize, steps)."""
    tests = suites(args.build)
    chosen, sanitize, steps, unknown = pick(tests, args.names)
    if unknown:
        print(f"tools/test_map.py: no label, suite, entry or word: {' '.join(unknown)}", file=sys.stderr)
        print(f"  the words: {'; '.join(f'{w} ({d})' for w, d in WORDS.items())}", file=sys.stderr)
        print(f"  the labels: {' '.join(sorted(set().union(*(l for l, _ in tests.values()))))}", file=sys.stderr)
        print("  a suite: test_NAME (ctest --preset fast -N lists the entries)", file=sys.stderr)
        return 2
    print(f"named: {' '.join(args.names)}")
    print(f"suites ({len(chosen)}): {' '.join(sorted(chosen)) or '(none)'}")
    print(f"under the sanitizers ({len(sanitize)}): {' '.join(sanitize) or '(none)'}")
    print(f"steps beyond ctest: {' '.join(steps) or '(none)'}")
    os.makedirs(args.out, exist_ok=True)
    for name, items in (("suites", sorted(chosen)), ("sanitize", sanitize), ("steps", steps)):
        with open(os.path.join(args.out, name), "w", encoding="utf-8") as f:
            f.write("".join(f"{i}\n" for i in items))
    return 0


def cmd_entries(args):
    """The CTest entries of each suite named: its own, or its split's parts and _cases."""
    tests = suites(args.build)
    bad = 0
    for name in args.names:
        got = named_for(tests, name) | ({name} if name in tests else set())
        if not got:
            print(f"tools/test_map.py: {name} is no suite in {args.build}", file=sys.stderr)
            bad = 1
        for t in sorted(got):
            print(t)
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check")
    c.add_argument("--build")
    c.add_argument("--map", default=MAP, help="another map (a broken copy, to see the check fail)")
    c.add_argument("--web-cmake", help="another text for apps/web/CMakeLists.txt (likewise)")
    c.add_argument("--host-cmake", help="another text for test/host/CMakeLists.txt (likewise)")
    s = sub.add_parser("select")
    s.add_argument("--map", default=MAP)
    s.add_argument("--build", default=os.path.join(REPO, "build", "fast"))
    s.add_argument("--out", required=True)
    s.add_argument("--base", help="the commit the paths changed from (check.sh changed: the merge base), for blocks")
    s.add_argument("paths", nargs="*")
    e = sub.add_parser("entries")
    e.add_argument("--build", default=os.path.join(REPO, "build", "fast"))
    e.add_argument("names", nargs="+")
    n = sub.add_parser("names")
    n.add_argument("--build", default=os.path.join(REPO, "build", "fast"))
    n.add_argument("--out", required=True)
    n.add_argument("names", nargs="+")
    args = ap.parse_args()
    return {"check": cmd_check, "select": cmd_select, "entries": cmd_entries, "names": cmd_names}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
