#!/bin/bash
# The Mac app's ROM scan (docs/mac-release.md): tools/release/romscan.py over the app, against the fixtures the
# site's pre-deploy scan takes (apple2e, disks, SIDs, rom_images: the protected ROMs, disks and tunes; not the CPU
# test suites), with a control that must be found. Run where the fixtures are (the Mac build has none), on the app
# copied from the DMG. Prints counts only: nothing from, and no name of, a protected file.
#
#   tools/release/mac-romscan.sh <OOE6502.app or a folder holding it> <test/host/fixtures>
#
# The control is the OO-2 0.11 kit's bios.rom, which the app carries, copied under a name of its own: the scan must
# find it, or it proves nothing. Exit 0 only for the control found and no fixture's bytes in the app.
set -uo pipefail
app=${1:?usage: mac-romscan.sh <app> <fixtures>}
fixtures=${2:?usage: mac-romscan.sh <app> <fixtures>}
here=$(cd "$(dirname "$0")" && pwd)
[ -d "$fixtures" ] || { echo "no fixtures folder at $fixtures"; exit 2; }
work=$(mktemp -d)
trap 'rm -f "$work/list" "$work/out" "$work/ooe-scan-control.rom"; rmdir "$work"' EXIT
cp "$here/../../oo2/0.11/bios.rom" "$work/ooe-scan-control.rom"
{ for d in apple2e disks SIDs rom_images; do [ -e "$fixtures/$d" ] && find -L "$fixtures/$d" -type f -print0; done; printf '%s\0' "$work/ooe-scan-control.rom"; } > "$work/list"
python3 -I "$here/romscan.py" "$work/list" "$app" > "$work/out"
st=$?
files=$(tr -cd '\0' < "$work/list" | wc -c | tr -d ' ')
control=$(grep -c ' ooe-scan-control\.rom$' "$work/out")
others=$(grep '^HIT ' "$work/out" | grep -vc ' ooe-scan-control\.rom$')
echo "protected files $((files - 1)), control hits $control, fixture hits $others"
[ "$st" = 0 ] && [ "$control" -ge 1 ] && [ "$others" = 0 ] && { echo "rom scan passed"; exit 0; }
echo "rom scan FAILED"; exit 1
