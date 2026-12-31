#!/bin/bash
# A measurement, not a test (issue 130): the speed figures of this checkout, on the machine it runs on.
# Native MHz (tools/bench/speed.cpp against the fast preset's test API), best of three, for one CPU on revision 5
# and revision 6, CPU 1 in WAI and two busy CPUs; then the web build's speed lines (apps/web/test/boot-oo2.mjs,
# OOE_MEASURE=1), three runs; with valgrind, callgrind's host instructions per cycle first. A settings line
# heads it all: kernel, CPU, docker. Run from the checkout's root:
#   tools/bench/speed.sh
# On the fleet's runner it asks for a quiet host, the whole run (gate scaffold 4: an ordinary job shares its build
# host with one other, and a figure taken beside it means nothing):
#   forge.py gate start ooe-6502 --ref BRANCH --sha SHA --cmd 'tools/bench/speed.sh' --quiet-host
# The job's log then says "quiet: the gate lock is held exclusive". A quiet job is still capped at 12 cores and
# 14 GB; the build below uses the cores the job's cgroup allows, not nproc's 24. Figures are reported, never pinned.
set -u
root=$(pwd)
cpu=$(lscpu 2>/dev/null | sed -n "s/^Model name: *//p" | head -1); [ -z "$cpu" ] || [ "$cpu" = "-" ] && cpu=$(sed -n "s/^model name\t*: //p" /proc/cpuinfo | head -1)
if command -v docker >/dev/null 2>&1 && dv=$(docker version --format '{{.Server.Version}}' 2>/dev/null); then
    dk="docker $dv"
else
    dk="no docker in this job"
fi
# the cores the job's cgroup allows (a gate job: 12 while nproc says 24); no cap at a desk: nproc
cores=$(nproc)
if [ -r /sys/fs/cgroup/cpu.max ] && read -r q p </sys/fs/cgroup/cpu.max && [ "$q" != max ] && [ "${p:-0}" -gt 0 ] 2>/dev/null; then
    c=$(((q + p - 1) / p)); [ "$c" -ge 1 ] && [ "$c" -lt "$cores" ] && cores=$c
fi
echo "settings: linux $(uname -r) on ${cpu:-an unknown CPU} using $dk; nproc $(nproc), cores $cores"
echo "commit: $(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo unknown)"
if command -v valgrind >/dev/null 2>&1; then echo "valgrind: $(valgrind --version)"; else echo "valgrind: none in this image (no instruction counts)"; fi
start=$SECONDS

echo "== native build"
cmake --preset fast >/dev/null 2>&1 && cmake --build --preset fast -j"$cores" --target emu_test_api >/dev/null 2>&1 ||
    { echo "native build failed"; exit 1; }
inc=""
for d in test_api session machine devices debug cpu6502 cpu65816 bus timebase emu_log; do inc="$inc -I$root/components/$d/include"; done
libs=$(find build/fast/components -name '*.a' | sort) # what emu_test_api's build made, in one group: any order
g++ -O2 -DBRANCH -std=c++17 tools/bench/speed.cpp $inc -I"$root/build/fast/variants/testhooks/include" \
    -Wl,--start-group $libs -Wl,--end-group \
    -o build/fast/speed || { echo "bench build failed"; exit 1; }
export MDIR=$(mktemp -d)
if command -v valgrind >/dev/null 2>&1; then
    # Host instructions per CPU-0 cycle (two busy CPUs: per cycle pair), by callgrind: 60 frames less none, over
    # 60 frames' cycles at 10.23 MHz (170,455 a frame).
    echo "== callgrind, host instructions per CPU-0 cycle (busy: per cycle pair)"
    for m in r5 r6 busy; do
        a=$(FRAMES=60 valgrind --tool=callgrind --callgrind-out-file=/dev/null build/fast/speed oo2/0.15 $m 2>&1 |
            sed -n 's/.*I *refs: *//p' | tr -d ,)
        z=$(FRAMES=0 valgrind --tool=callgrind --callgrind-out-file=/dev/null build/fast/speed oo2/0.15 $m 2>&1 |
            sed -n 's/.*I *refs: *//p' | tr -d ,)
        if [ -n "$a" ] && [ -n "$z" ]; then echo "ir $m $(( (a - z) / (60 * 170455) ))"; else echo "ir $m failed"; fi
    done
fi
echo "== native MHz, best of 3 (300 frames each)"
for m in r5 r6 wai busy; do
    best=0
    for i in 1 2 3; do
        v=$(build/fast/speed oo2/0.15 $m 2>/dev/null | awk '{print $2}')
        echo "  $m run $i: ${v:-failed}"
        best=$(python3 -c "print(max($best, ${v:-0}))")
    done
    echo "native $m $best"
done

echo "== web build"
if tools/web_build.sh build >/dev/null 2>&1; then
    echo "== web, boot-oo2 (node), 3 runs"
    for i in 1 2 3; do
        OOE_MEASURE=1 node apps/web/test/boot-oo2.mjs build/web/apps/web/oo2.mjs 2>&1 | grep -i "^speed" | sed "s/^/web run $i: /"
    done
else
    echo "web build failed"
fi
echo "speed.sh: $((SECONDS - start)) s"
