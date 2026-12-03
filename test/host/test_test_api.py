#!/usr/bin/env python3
"""The test API as a consumer outside the tree takes it (phase B, B-5's done-check).

  test_test_api.py BUILD_DIR KIT CXX BUILD_TYPE GENERATOR

test_api_consumer/ is a project of its own: boot_kit.cpp boots the OO-1 kit to the BIOS monitor through
ooe/test_api.h and drives it there (the serial line, the USB keyboard, the screen's text, memory both ways, a
break at one of the kit's labels, the SD slot). It is built twice, each the way a consumer would:

  cmake   find_package(ooe-6502 COMPONENTS test_api) against BUILD_DIR's package, ooe::test_api linked
  make    its Makefile, with ooe-test-api.pc from BUILD_DIR/pkgconfig (pkg-config itself if it is here, else
          a reader of the file's own, given to make as PKG_CONFIG)

and each build's boot_kit run on KIT. Neither passes -DEMU_FAULT_HOOKS or names a library.
"""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CONSUMER = os.path.join(HERE, "test_api_consumer")


def pc_reader():
    """A stand-in for `pkg-config --cflags|--libs NAME`, enough for ooe-test-api.pc: a script for make to run."""
    return r'''import os, re, sys
args = [a for a in sys.argv[1:] if not a.startswith("--")]
want = [a for a in sys.argv[1:] if a in ("--cflags", "--libs")]
path = None
for d in os.environ.get("PKG_CONFIG_PATH", "").split(os.pathsep):
    if d and os.path.exists(os.path.join(d, args[0] + ".pc")):
        path = os.path.join(d, args[0] + ".pc")
        break
if path is None:
    sys.exit("no " + args[0] + ".pc on PKG_CONFIG_PATH")
var, field = {}, {}
for line in open(path):
    line = line.rstrip("\n")
    if not line or line.startswith("#"):
        continue
    m = re.match(r"^([A-Za-z_][A-Za-z0-9_.]*)\s*([=:])\s*(.*)$", line)
    if not m:
        continue
    value = re.sub(r"\$\{([^}]+)\}", lambda x: var[x.group(1)], m.group(3))
    (var if m.group(2) == "=" else field)[m.group(1)] = value
out = []
for w in want:
    out.append(field.get("Cflags" if w == "--cflags" else "Libs", ""))
print(" ".join(out))
'''


def run(cmd, **kw):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw)
    return r.returncode, r.stdout


def main():
    if len(sys.argv) != 6:
        print(__doc__)
        return 2
    build, kit, cxx, build_type, generator = sys.argv[1:]
    failed = 0
    with tempfile.TemporaryDirectory(prefix="ooe-test-api-") as tmp:
        # 1. CMake: the build tree's package.
        out = os.path.join(tmp, "cmake")
        steps = [
            ["cmake", "-S", CONSUMER, "-B", out, "-G", generator, "-DCMAKE_CXX_COMPILER=" + cxx,
             "-DCMAKE_BUILD_TYPE=" + build_type, "-Dooe-6502_DIR=" + build],
            ["cmake", "--build", out],
            [os.path.join(out, "boot_kit"), kit],
        ]
        for cmd in steps:
            rc, text = run(cmd)
            if rc != 0 or cmd[0].endswith("boot_kit"):
                print(text)
            if rc != 0:
                print("FAIL (cmake consumer): %s exited %d" % (" ".join(cmd), rc))
                failed += 1
                break
        else:
            print("ok   the cmake consumer (find_package(ooe-6502 COMPONENTS test_api)) booted the kit")

        # 2. Make: the pkg-config file.
        out = os.path.join(tmp, "make")
        os.mkdir(out)
        if shutil.which("pkg-config"):
            pkg_config = "pkg-config"
        else:
            reader = os.path.join(tmp, "pc_reader.py")
            with open(reader, "w") as f:
                f.write(pc_reader())
            pkg_config = "%s -I %s" % (sys.executable, reader)
        steps = [
            ["make", "-C", CONSUMER, "PKG_CONFIG=" + pkg_config, "PKG_CONFIG_PATH=" + os.path.join(build, "pkgconfig"),
             "OUT=" + out, "CXX=" + cxx],
            [os.path.join(out, "boot_kit"), kit],
        ]
        for cmd in steps:
            rc, text = run(cmd)
            if rc != 0 or cmd[0].endswith("boot_kit"):
                print(text)
            if rc != 0:
                print("FAIL (make consumer): %s exited %d" % (" ".join(cmd), rc))
                failed += 1
                break
        else:
            print("ok   the make consumer (ooe-test-api.pc, by %s) booted the kit"
                  % ("pkg-config" if pkg_config == "pkg-config" else "the test's own .pc reader"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
