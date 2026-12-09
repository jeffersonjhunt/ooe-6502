#!/bin/bash
# The web pages' ROM scan: tools/release/romscan.py over a page's build, against the protected fixtures (apple2e,
# disks, SIDs, rom_images: the owner's ROMs, disks and tunes; not the CPU test suites), with a control that must be
# found. The page's build runs it (apps/web/ui/vite.config.ts), so every build of a page is scanned where it is made,
# and the site only copies a scanned build (ooe-site's scripts/vendor-emulator.sh). Prints counts and the matching
# build files' names: nothing from, and no name of, a protected file.
#
#   tools/release/web-romscan.sh <the page's build folder> <test/host/fixtures> <control>
#
# The control is the kit ROM the page's core embeds (the OO-1's oo1/1.0/bios.rom, the OO-2's EMU_OO2_KIT bios.rom),
# copied under a name of its own: the scan must find it, or it proves nothing. A match is accepted only inside a byte
# run the owner accepted (tools/release/web-romscan-accepted.txt); any other match, in any file, fails the scan.
# Exits 0 when it passes, 1 when it fails, 2 when it can't run (no fixtures, no control).
set -uo pipefail
build=${1:?usage: web-romscan.sh <build> <fixtures> <control>}
fixtures=${2:?usage: web-romscan.sh <build> <fixtures> <control>}
control=${3:?usage: web-romscan.sh <build> <fixtures> <control>}
here=$(cd "$(dirname "$0")" && pwd)
[ -d "$build" ] || { echo "web-romscan: no build folder at $build"; exit 2; }
[ -f "$control" ] || { echo "web-romscan: no control at $control"; exit 2; }
for d in apple2e disks SIDs rom_images; do
    if [ ! -d "$fixtures/$d" ] || [ -z "$(ls -A "$fixtures/$d" 2>/dev/null)" ]; then
        echo "web-romscan: $fixtures/$d is missing or empty: the protected files aren't here, so the build can't be scanned"
        exit 2
    fi
done
work=$(mktemp -d)
trap 'rm -f "$work/list" "$work/out" "$work/ooe-scan-control.rom"; rmdir "$work"' EXIT
cp "$control" "$work/ooe-scan-control.rom"
{ for d in apple2e disks SIDs rom_images; do find -L "$fixtures/$d" -type f -print0; done
  printf '%s\0' "$work/ooe-scan-control.rom"; } > "$work/list"
python3 -I "$here/romscan.py" "$work/list" "$build" --accept "$here/web-romscan-accepted.txt" > "$work/out"
st=$?
files=$(tr -cd '\0' < "$work/list" | wc -c | tr -d ' ')
found=$(grep '^HIT ' "$work/out" | grep -c ' ooe-scan-control\.rom$')
pairs=$(grep '^HIT ' "$work/out" | grep -vc ' ooe-scan-control\.rom$')
echo "web-romscan: protected files $((files - 1)), control hits $found, matches $pairs"
# The build files with a match (HIT <build file> <protected file>: the build file's name only).
grep '^HIT ' "$work/out" | grep -v ' ooe-scan-control\.rom$' | awk '{print $2}' | sort | uniq -c | sed 's/^/  match in /'
[ "$st" = 0 ] && [ "$found" -ge 1 ] && [ "$pairs" = 0 ] && { echo "web-romscan: passed"; exit 0; }
echo "web-romscan: FAILED"
exit 1
