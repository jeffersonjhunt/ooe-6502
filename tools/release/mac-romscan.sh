#!/bin/bash
# The Mac app's ROM scan (docs/mac-release.md, "The ROM scan"): tools/release/romscan.py over the app, against the
# fixtures the site's pre-deploy scan takes (apple2e, disks, SIDs, rom_images: the protected ROMs, disks and tunes;
# not the CPU test suites), with a control that must be found. Run where the fixtures are (the Mac build has none),
# on the app copied from the DMG or the archive, with the archive's dSYM. Prints counts only: nothing from, and no
# name of, a protected file.
#
#   tools/release/mac-romscan.sh <folder holding OOE6502.app> <the dSYM's DWARF/OOE6502> <test/host/fixtures>
#
# A match is accepted only where the owner accepted that kind (tools/release/mac-romscan-exempt.txt): its 64 bytes
# wholly inside one of those regions of the executable (tools/release/mac_regions.py). A match anywhere else, in any
# file of the app, fails the scan. The control is the OO-2 0.12 kit's bios.rom, which the app carries, copied under
# a name of its own: the scan must find it, or it proves nothing.
set -uo pipefail
app=${1:?usage: mac-romscan.sh <app folder> <dwarf> <fixtures>}
dwarf=${2:?usage: mac-romscan.sh <app folder> <dwarf> <fixtures>}
fixtures=${3:?usage: mac-romscan.sh <app folder> <dwarf> <fixtures>}
here=$(cd "$(dirname "$0")" && pwd)
[ -d "$fixtures" ] || { echo "no fixtures folder at $fixtures"; exit 2; }
exe=$(cd "$app" && find . -path '*/Contents/MacOS/OOE6502' -type f | sed 's|^\./||' | head -1)
[ -n "$exe" ] || { echo "no OOE6502.app/Contents/MacOS/OOE6502 under $app"; exit 2; }
work=$(mktemp -d)
trap 'rm -f "$work/list" "$work/out" "$work/at" "$work/ooe-scan-control.rom"; rmdir "$work"' EXIT
cp "$here/../../oo2/0.12/bios.rom" "$work/ooe-scan-control.rom"
{ for d in apple2e disks SIDs rom_images; do [ -e "$fixtures/$d" ] && find -L "$fixtures/$d" -type f -print0; done
  printf '%s\0' "$work/ooe-scan-control.rom"; } > "$work/list"
python3 -I "$here/romscan.py" "$work/list" "$app" --offsets > "$work/out"
st=$?
files=$(tr -cd '\0' < "$work/list" | wc -c | tr -d ' ')
control=$(grep '^HIT ' "$work/out" | grep -c ' ooe-scan-control\.rom$')
pairs=$(grep '^HIT ' "$work/out" | grep -vc ' ooe-scan-control\.rom$')
# AT <offset> <n> <file>: the executable's go to the regions' check; any other file's is outside every region.
awk -v exe="$exe" '$1 == "AT" { f = $0; sub(/^AT [0-9]+ [0-9]+ /, "", f); if (f == exe) print }' "$work/out" > "$work/at"
elsewhere=$(awk -v exe="$exe" '$1 == "AT" { f = $0; sub(/^AT [0-9]+ [0-9]+ /, "", f); if (f != exe) n++ } END { print n + 0 }' "$work/out")
echo "protected files $((files - 1)), control hits $control, fixture pairs $pairs"
python3 -I "$here/mac_regions.py" "$app/$exe" "$dwarf" "$here/mac-romscan-exempt.txt" "$work/at"
rst=$?
echo "matched windows in other files $elsewhere"
[ "$st" = 0 ] && [ "$rst" = 0 ] && [ "$control" -ge 1 ] && [ "$elsewhere" = 0 ] && { echo "rom scan passed"; exit 0; }
echo "rom scan FAILED"; exit 1
