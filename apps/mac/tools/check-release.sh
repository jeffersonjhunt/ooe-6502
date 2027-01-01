#!/bin/bash
# The Mac app's bundle audit (docs/mac-releasing.md): fails the release on a problem, before anything is notarized or
# published. Run on the Mac, from apps/mac (the Makefile's export, check and check-notarized run it).
#
#   tools/check-release.sh --app <OOE6502.app> <build>   the app: version, universal, contents, notices, signature
#   tools/check-release.sh --dmg <dmg> <build>           the DMG's contents, its app as --app, and its signature
#   tools/check-release.sh --notarized <dmg>             after stapling: Gatekeeper on the DMG, the staple, and a run
#                                                        of the app from a quarantined copy, quit afterwards
#
# SIGN=adhoc (make adhoc) skips the signature's authority, its timestamp and the DMG's signature; everything else is
# checked the same.
set -uo pipefail
cd "$(dirname "$0")/.."
VERSION=${VERSION:-$(sed -n 's/^ *MARKETING_VERSION: *"\(.*\)"/\1/p' project.yml)}
TEAM=${TEAM:-$(cat .devteam 2>/dev/null || cat ../../.devteam 2>/dev/null)}
SIGN=${SIGN:-developer-id}
ROOT=../..
fail=0
# Every line it prints goes through tools/hide-team.sh: the team ID stays out of the audit's log (issue 171).
hide() { TEAM="$TEAM" tools/hide-team.sh; }
ok()  { echo "  ok   $*" | hide; }
bad() { echo "  FAIL $*" | hide; fail=1; }

# universal "<lipo -archs>": both arm64 and x86_64.
universal() { case " $1 " in *" arm64 "*) ;; *) return 1 ;; esac; case " $1 " in *" x86_64 "*) return 0 ;; esac; return 1; }

# check_app <app> <build number>
check_app() {
  local app=$1 build=$2 res="$1/Contents/Resources" info="$1/Contents/Info.plist" exe="$1/Contents/MacOS/OOE6502"
  echo "app: $app"
  [ -d "$app" ] || { bad "no app at $app"; return; }

  local v b; v=$(plutil -extract CFBundleShortVersionString raw "$info" 2>/dev/null); b=$(plutil -extract CFBundleVersion raw "$info" 2>/dev/null)
  [ "$v" = "$VERSION" ] && [ "$b" = "$build" ] && ok "version $v ($b)" || bad "version $v ($b), expected $VERSION ($build)"
  # The About box's statement (project.yml's NSHumanReadableCopyright, the panel's credits): the MIT License, the
  # trademarks and the source; and its title, the display name.
  local c; c=$(plutil -extract NSHumanReadableCopyright raw "$info" 2>/dev/null)
  case "$c" in *"Released under the MIT License."*"trademarks of One Off Endeavors, LLC"*"Source: https://"*) ok "the About box's statement" ;;
    *) bad "NSHumanReadableCopyright isn't the products' statement: '$c'" ;; esac
  local n; n=$(plutil -extract CFBundleDisplayName raw "$info" 2>/dev/null)
  [ "$n" = "One Off Emulator" ] && ok "the About box's title: $n" || bad "CFBundleDisplayName is '$n', not One Off Emulator"
  # The pre-release label (project.yml's OOE_PRERELEASE): said, so a beta built for trying and a release are told apart.
  local pre; pre=$(plutil -extract OOEPrerelease raw "$info" 2>/dev/null)
  [ -n "$pre" ] && ok "a pre-release: labelled '$pre' (the title and the About box say so)" || ok "no pre-release label: a release"
  # The menu bar's app menu title: the bundle name, localised (en.lproj/InfoPlist.strings), since the generated
  # CFBundleName is PRODUCT_NAME's, OOE6502.
  local strs="$res/en.lproj/InfoPlist.strings" sn sd
  sn=$(plutil -extract CFBundleName raw "$strs" 2>/dev/null); sd=$(plutil -extract CFBundleDisplayName raw "$strs" 2>/dev/null)
  [ "$sn" = "One Off Emulator" ] && [ "$sd" = "One Off Emulator" ] && ok "the menu bar's name: $sn (en.lproj)" \
    || bad "en.lproj/InfoPlist.strings names the app '$sn' / '$sd', not One Off Emulator"

  # Universal: the app's executable and every other Mach-O inside it.
  local archs; archs=$(lipo -archs "$exe" 2>/dev/null)
  universal "$archs" && ok "universal: lipo -archs: $archs" || bad "not universal: lipo -archs: '$archs'"
  local thin=0 machos=0 f
  while IFS= read -r -d '' f; do
    if file -b "$f" | grep -q 'Mach-O'; then
      machos=$((machos + 1))
      a=$(lipo -archs "$f" 2>/dev/null)
      universal "$a" || { thin=$((thin + 1)); echo "       thin: ${f#$app/} ($a)"; }
    fi
  done < <(find "$app" -type f -print0)
  [ "$thin" = 0 ] && ok "every Mach-O universal ($machos)" || bad "$thin Mach-O files not universal"

  # Nothing from a fixtures folder: no path inside the bundle names one.
  if find "$app" -iname '*fixture*' | grep -q .; then bad "a path in the bundle names fixtures"; else ok "no fixtures path"; fi

  # The kits: the OO-1 1.0 kit as the folder 1.0 and the OO-2 0.17 kit as 0.17, each the checkout's frozen kit
  # (tools/check_kit.py holds those to their MANIFESTs), and no other kit or ROM.
  diff -rq "$ROOT/oo1/1.0" "$res/1.0" >/dev/null 2>&1 && ok "kit oo1/1.0 as the checkout's" || bad "Resources/1.0 differs from oo1/1.0"
  diff -rq "$ROOT/oo2/0.17" "$res/0.17" >/dev/null 2>&1 && ok "kit oo2/0.17 as the checkout's" || bad "Resources/0.17 differs from oo2/0.17"
  local extra; extra=$(find "$app" \( -iname '*.rom' -o -iname '*.bin' -o -iname '*.machine' -o -iname '*.sparse' -o -iname '*.img' \
    -o -iname '*.dsk' -o -iname '*.woz' -o -iname '*.do' -o -iname '*.po' -o -iname '*.sid' -o -iname '*.gz' -o -iname '*.zip' \) \
    ! -path "$res/1.0/*" ! -path "$res/0.17/*" | wc -l | tr -d ' ')
  [ "$extra" = 0 ] && ok "no ROM, card, disk or tune outside the two kits" || bad "$extra ROM, card, disk or tune files outside the kits"
  # Resources holds only what project.yml puts there, and Xcode's own (the asset catalog, the package's bundles).
  local unknown="" e
  for e in "$res"/*; do
    e=${e##*/}
    case "$e" in
      1.0|0.17|licenses|LICENSE|TRADEMARKS.md|oo2-card.json|Assets.car|AppIcon.icns|*.bundle|en.lproj) ;;
      *) unknown="$unknown $e" ;;
    esac
  done
  # en.lproj: the app's localised name, nothing else.
  for e in "$res"/en.lproj/*; do
    [ -e "$e" ] || continue
    e=${e##*/}
    [ "$e" = InfoPlist.strings ] || unknown="$unknown en.lproj/$e"
  done
  [ -z "$unknown" ] && ok "Resources: the kits, the card's JSON, the notices, the localised name only" || { bad "Resources has more: $(echo $unknown)"; }
  # The card the app falls back on, for the kit it carries: oo2/0.17's (from 1.8: OODOS 2.18's; 2.16's for oo2/0.16 in 1.7, ooe-6502 issue 127;
  # 2.14's for oo2/0.14 in 1.6, oodos issue 183; 2.12's for oo2/0.12 in 1.5, 2.8's in 1.4, 2.4's before). Until that
  # card is published and named in oo2-card.json, this fails, so no release goes out with a card for another kit.
  grep -q '"kit": "oo2/0.17"' "$res/oo2-card.json" 2>/dev/null \
    && ok "the OODOS card: for kit oo2/0.17" || bad "oo2-card.json doesn't name an OODOS card for kit oo2/0.17"

  # The notices.
  local n missing=""
  for n in LICENSE TRADEMARKS.md licenses/mos6502_LICENSE licenses/minimp3_LICENSE 1.0/LICENSE-CC-BY-SA-4.0.txt \
           1.0/LICENSE-gwbasic.txt 0.17/LICENSE-CC-BY-SA-4.0.txt; do
    [ -s "$res/$n" ] || missing="$missing $n"
  done
  [ -z "$missing" ] && ok "notices in the app" || bad "notices missing from the app:$missing"

  # The signature: valid, the hardened runtime, no debugger entitlement; and for a release, Developer ID with a
  # secure timestamp.
  codesign --verify --deep --strict "$app" 2>/dev/null && ok "codesign --verify --deep --strict" || bad "the signature doesn't verify"
  local dv; dv=$(codesign -dvv "$app" 2>&1)
  if printf '%s' "$dv" | grep -q '^CodeDirectory.*flags=.*runtime'; then ok "hardened runtime"; else bad "no hardened runtime"; fi
  local ents; ents=$(codesign -d --entitlements - --xml "$app" 2>/dev/null | plutil -convert json -o - - 2>/dev/null || echo '{}')
  if printf '%s' "$ents" | grep -q 'get-task-allow'; then bad "carries get-task-allow"; else ok "no get-task-allow"; fi
  ok "entitlements: ${ents:-none}"
  if [ "$SIGN" = adhoc ]; then
    printf '%s' "$dv" | grep -q '^Signature=adhoc' && ok "ad-hoc signed (SIGN=adhoc: no authority checked)" || bad "SIGN=adhoc, but not ad-hoc signed"
  else
    local auth; auth=$(printf '%s' "$dv" | sed -n 's/^Authority=//p' | head -1)
    case "$auth" in "Developer ID Application: "*"($TEAM)") ok "signed $auth" ;; *) bad "signed by '${auth:-nothing}', not Developer ID Application for team ${TEAM:-?}" ;; esac
    printf '%s' "$dv" | grep -q '^Timestamp=' && ok "secure timestamp" || bad "no secure timestamp"
  fi
}

# check_dmg <dmg> <build>
check_dmg() {
  local dmg=$1 build=$2 mnt
  echo "dmg: $dmg"
  mnt=$(mktemp -d /tmp/ooe-dmg.XXXXXX)
  hdiutil attach -quiet -nobrowse -readonly -mountpoint "$mnt" "$dmg" || { bad "can't attach $dmg"; rmdir "$mnt"; return; }
  local want got
  want=$(printf '%s\n' "Applications" "LICENSE.txt" "TRADEMARKS.md" "One Off Emulator.app" "Third-Party Notices" \
    "Third-Party Notices/font_LICENSE-CC-BY-SA-4.0.txt" "Third-Party Notices/gwbasic_LICENSE.txt" \
    "Third-Party Notices/minimp3_LICENSE" "Third-Party Notices/mos6502_LICENSE" | sort)
  got=$(cd "$mnt" && find . -mindepth 1 -not -path './One Off Emulator.app/*' -not -name '.*' | sed 's|^\./||' | sort)
  [ "$got" = "$want" ] && ok "the DMG: the app, Applications, LICENSE.txt, TRADEMARKS.md, Third-Party Notices (4)" \
    || bad "the DMG holds: $(echo $got)"
  [ "$(readlink "$mnt/Applications")" = /Applications ] && ok "Applications links to /Applications" || bad "Applications isn't the link"
  cmp -s "$mnt/LICENSE.txt" "$ROOT/LICENSE" && cmp -s "$mnt/TRADEMARKS.md" "$ROOT/TRADEMARKS.md" \
    && ok "LICENSE.txt and TRADEMARKS.md as the checkout's" || bad "the DMG's LICENSE.txt or TRADEMARKS.md differs"
  check_app "$mnt/One Off Emulator.app" "$build"
  hdiutil detach -quiet "$mnt"; rmdir "$mnt" 2>/dev/null
  if [ "$SIGN" != adhoc ]; then
    local auth; auth=$(codesign -dvv "$dmg" 2>&1 | sed -n 's/^Authority=//p' | head -1)
    case "$auth" in "Developer ID Application: "*"($TEAM)") ok "the DMG signed $auth" ;; *) bad "the DMG signed by '${auth:-nothing}'" ;; esac
  fi
}

# check_notarized <dmg>: Gatekeeper's view of what a person downloads.
check_notarized() {
  local dmg=$1 mnt copy pid i
  echo "notarized: $dmg"
  spctl -a -vv -t open --context context:primary-signature "$dmg" 2>&1 | sed 's/^/       /' | hide
  spctl -a -t open --context context:primary-signature "$dmg" 2>/dev/null && ok "spctl accepts the DMG" || bad "spctl rejects the DMG"
  xcrun stapler validate "$dmg" >/dev/null 2>&1 && ok "stapler validate" || bad "no valid stapled ticket"
  mnt=$(mktemp -d /tmp/ooe-dmg.XXXXXX); copy=$(mktemp -d /tmp/ooe-quarantine.XXXXXX)
  copy=$(cd "$copy" && pwd -P)  # /tmp is /private/tmp: the path a process shows
  hdiutil attach -quiet -nobrowse -readonly -mountpoint "$mnt" "$dmg" || { bad "can't attach $dmg"; return; }
  ditto "$mnt/One Off Emulator.app" "$copy/One Off Emulator.app"
  hdiutil detach -quiet "$mnt"; rmdir "$mnt" 2>/dev/null
  xattr -w com.apple.quarantine "0081;$(printf '%x' "$(date +%s)");Safari;" "$copy/One Off Emulator.app"
  spctl -a -vv -t exec "$copy/One Off Emulator.app" 2>&1 | sed 's/^/       /' | hide
  spctl -a -t exec "$copy/One Off Emulator.app" 2>/dev/null && ok "spctl accepts the quarantined app" || bad "spctl rejects the quarantined app"
  # A quarantined app opened from where it lies runs from a random read-only copy (App Translocation), so the new
  # process is found by its name, and its path checked: the copy's, or a translocated "One Off Emulator.app".
  local before cmd
  before=$(pgrep -x OOE6502 | tr '\n' ' ')
  [ -z "$before" ] || { bad "an OOE6502 is already running (pids $before): quit it first"; return; }
  open -n "$copy/One Off Emulator.app"
  pid=""
  for i in $(seq 1 60); do pid=$(pgrep -nx OOE6502); [ -n "$pid" ] && break; sleep 1; done
  if [ -n "$pid" ]; then
    cmd=$(ps -o command= -p "$pid")
    case "$cmd" in
      */AppTranslocation/*"/One Off Emulator.app/Contents/MacOS/OOE6502") echo "       running translocated (App Translocation), as a download runs" ;;
      *"$copy/One Off Emulator.app/Contents/MacOS/OOE6502") ;;
      *) bad "the OOE6502 running isn't the quarantined copy: $cmd" ;;
    esac
    sleep 5
    kill -0 "$pid" 2>/dev/null && ok "the quarantined copy runs (pid $pid)" || bad "the quarantined copy quit after starting"
    kill "$pid" 2>/dev/null
    for i in $(seq 1 10); do kill -0 "$pid" 2>/dev/null || break; sleep 1; done
    kill -0 "$pid" 2>/dev/null && { kill -9 "$pid"; echo "       (killed)"; }
  else
    bad "the quarantined copy didn't start (a Gatekeeper prompt on the Mac's screen?)"
  fi
  # The copy is ours, in a folder mktemp made.
  rm -rf -- "${copy:?}/One Off Emulator.app"; rmdir "$copy"
}

case "${1:-}" in
  --app) check_app "${2:?app}" "${3:?build}" ;;
  --dmg) check_dmg "${2:?dmg}" "${3:?build}" ;;
  --notarized) check_notarized "${2:?dmg}" ;;
  *) echo "usage: tools/check-release.sh --app <app> <build> | --dmg <dmg> <build> | --notarized <dmg>"; exit 2 ;;
esac
[ "$fail" = 0 ] && echo "release check passed" || { echo "release check FAILED"; exit 1; }
