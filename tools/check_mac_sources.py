#!/usr/bin/env python3
"""The Mac app's Swift package against CMake (apps/mac/README.md): run as test_mac_sources.

    python3 -I tools/check_mac_sources.py --build build/fast

The Mac builds the core with Swift Package Manager from Package.swift, at the top of the repository, which
lists its C++ sources by hand (`let cxxSources = [...]`): SPM can't read a CMakeLists.txt. This holds that
list to CMake's, from the build's capi/capi_sources.tsv (components/capi/CMakeLists.txt writes it at configure
time: each library's folder, sources and links). It walks the links from ooe_capi, so the libraries are the
ones the C API really links, and fails on a link the file doesn't describe; then the two lists must be the
same files. A source CMake generates is the Mac's copy in apps/mac/Core, and each copy there must be the build's
own generated file, byte for byte (the plain variant's emu_build_config.h and layout symbol,
apple1_machine.inc from machines/apple1.machine, and ooap_firmware.inc from the vendored ooap/<release>/ap.mc).

Exit 0 when they agree; 1, with what to change, when they don't; 77 (CTest's skip) without the build's file.
"""

import argparse
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACKAGE = os.path.join(ROOT, "Package.swift")
MAC_CORE = "apps/mac/Core"
SKIP = 77

# The build's generated files and the Mac's copies of them (repository paths).
GENERATED = {
    "variants/plain/include/emu_build_config.h": f"{MAC_CORE}/gen/emu_build_config.h",
    "variants/plain/emu_layout_guard.cpp": f"{MAC_CORE}/emu_layout_guard.cpp",
    "components/machine/gen/apple1_machine.inc": f"{MAC_CORE}/gen/apple1_machine.inc",
    "components/devices/gen/ooap_firmware.inc": f"{MAC_CORE}/gen/ooap_firmware.inc",
}


def read_table(path):
    """capi_sources.tsv: {target: (folder, [sources], [links])}."""
    table = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line:
                continue
            target, folder, sources, links = (line.split("\t") + ["", "", ""])[:4]
            split = lambda s: [x for x in s.split(",") if x]
            table[target] = (folder, split(sources), split(links))
    return table


def link_name(link):
    """A link's target name: $<LINK_ONLY:x> is x; anything with a path or a flag isn't a target."""
    m = re.fullmatch(r"\$<LINK_ONLY:([^>]+)>", link)
    return m.group(1) if m else link


def cmake_sources(build, table, problems):
    """The repository paths of every source of ooe_capi and what it links, generated ones as the Mac's copies."""
    seen, todo, out = set(), ["ooe_capi"], set()
    generated = {os.path.normpath(os.path.join(build, k)): v for k, v in GENERATED.items()}
    while todo:
        target = todo.pop()
        if target in seen:
            continue
        seen.add(target)
        if target not in table:
            problems.append(f"ooe_capi links {target}, which components/capi/CMakeLists.txt doesn't describe: "
                            f"add it to capi_libraries there, and its sources to Package.swift")
            continue
        folder, sources, links = table[target]
        for s in sources:
            path = os.path.normpath(s if os.path.isabs(s) else os.path.join(folder, s))
            if not path.endswith((".cpp", ".cc", ".c")):
                continue
            if path in generated:
                out.add(generated[path])
            elif path.startswith(ROOT + os.sep):
                out.add(os.path.relpath(path, ROOT).replace(os.sep, "/"))
            else:
                problems.append(f"{target} builds {path}, which is neither in the repository nor a generated file "
                                f"this check knows (GENERATED in {os.path.relpath(__file__, ROOT)})")
        for link in links:
            name = link_name(link)
            if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
                todo.append(name)
    return out


def package_sources(text):
    """The string literals of Package.swift's `let cxxSources = [...]`, or None if it has none."""
    m = re.search(r"\blet\s+cxxSources(?:\s*:\s*\[String\])?\s*=\s*\[(.*?)\]", text, re.S)
    if not m:
        return None
    body = re.sub(r"//[^\n]*", "", m.group(1))
    return re.findall(r'"([^"\\]*)"', body)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--build", required=True, help="a CMake build tree of this repository")
    args = parser.parse_args()
    build = os.path.abspath(args.build)
    tsv = os.path.join(build, "capi", "capi_sources.tsv")
    if not os.path.exists(tsv):
        print(f"SKIP: {tsv} is not there (configure the build first)")
        return SKIP

    problems = []
    want = cmake_sources(build, read_table(tsv), problems)
    with open(PACKAGE, encoding="utf-8") as f:
        listed = package_sources(f.read())
    if listed is None:
        problems.append("Package.swift has no `let cxxSources = [...]`")
        listed = []
    have = set(listed)
    for dup in sorted({s for s in listed if listed.count(s) > 1}):
        problems.append(f"Package.swift lists {dup} twice")
    for s in sorted(want - have):
        problems.append(f"CMake builds {s} for the C API; add it to Package.swift's cxxSources")
    for s in sorted(have - want):
        problems.append(f"Package.swift's cxxSources has {s}, which CMake doesn't build for the C API; take it out")
    for s in sorted(have):
        if not os.path.isfile(os.path.join(ROOT, s)):
            problems.append(f"Package.swift's cxxSources has {s}, which isn't there")

    for gen, copy in GENERATED.items():
        made = os.path.join(build, gen)
        mine = os.path.join(ROOT, copy)
        if not os.path.isfile(made):
            problems.append(f"the build has no {gen}")
            continue
        with open(made, "rb") as a:
            ours = a.read()
        try:
            with open(mine, "rb") as b:
                theirs = b.read()
        except OSError:
            theirs = None
        if ours != theirs:
            problems.append(f"{copy} isn't the build's {gen}: cp {made} {mine}")

    for p in problems:
        print(f"check_mac_sources: {p}")
    if problems:
        return 1
    print(f"check_mac_sources: Package.swift's {len(have)} C++ sources are CMake's for ooe_capi, "
          f"and apps/mac/Core's {len(GENERATED)} copies are the build's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
