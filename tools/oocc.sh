#!/bin/sh
# oocc.sh: oocc's ca65 and ld65, the assembler and linker test_disasm's round trips use (ooe-6502 issue 135). oocc is
# fetched from the forge at the commit in tools/oocc.pin, built (`make bin`) once per pin and kept in the cache, and
# the folder of its tools is printed. Never on PATH, and no stock cc65 is needed.
#
#   oocc.sh                 the folder (bin/ca65, bin/ld65), built the first time
#
# Where from, the first that is there (as oodos's tools/toolchain/sibling.sh):
#   SIBLING_URL          where the repositories are: oocc is put after it. An address, or a folder of checkouts
#   origin's address     with ooe-6502 replaced by oocc: at a desk, with the login this checkout uses
#   GITHUB_SERVER_URL    and the owner's part of GITHUB_REPOSITORY, which the fleet's Actions runner gives every step of
#                        a job: a job's clone has no origin, and oocc is the same owner's on the same server
# No address is written in this repository. The cache is ${XDG_CACHE_HOME:-~/.cache}/ooe-6502/oocc-PIN. The pin is
# a commit on oocc's main: today the tag oocc-1.15.0.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
pin=$(tr -d '[:space:]' < "$here/oocc.pin")
case $pin in
    *[!0-9a-f]* | '') echo "oocc.sh: tools/oocc.pin holds no commit id" >&2; exit 1 ;;
esac
[ ${#pin} -eq 40 ] || { echo "oocc.sh: tools/oocc.pin holds no whole commit id" >&2; exit 1; }
cache=${XDG_CACHE_HOME:-$HOME/.cache}/ooe-6502
dir=$cache/oocc-$pin

if [ ! -f "$dir/.built" ]; then
    if [ -n "${SIBLING_URL:-}" ]; then
        url=${SIBLING_URL%/}/oocc
    elif o=$(git -c safe.directory='*' -C "$root" remote get-url origin 2>/dev/null); then
        url=$(echo "$o" | sed 's#/ooe-6502\(\.git\)*$#/oocc.git#')
    elif [ -n "${GITHUB_SERVER_URL:-}" ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
        url=$GITHUB_SERVER_URL/${GITHUB_REPOSITORY%/*}/oocc.git
    else
        echo "oocc.sh: no origin, and no GITHUB_SERVER_URL and GITHUB_REPOSITORY (a job's): set SIBLING_URL" >&2
        exit 1
    fi
    mkdir -p "$cache"
    # built beside the cache's folder, then moved into place: two builds at once never share a half-built one
    work=$(mktemp -d "$cache/oocc-$pin.XXXXXX")
    echo "oocc.sh: oocc $pin from $url" >&2
    if ! { git init -q --bare "$work/git" &&
        GIT_TERMINAL_PROMPT=0 git -C "$work/git" fetch -q --depth 1 "$url" "$pin" &&
        mkdir "$work/src" && git -C "$work/git" archive --format=tar "$pin" | tar xf - -C "$work/src"; } >&2
    then
        echo "oocc.sh: no oocc $pin from $url" >&2
        rm -rf "$work"
        exit 1
    fi
    if ! make -C "$work/src" -j"$(nproc 2>/dev/null || echo 4)" bin > "$work/build.log" 2>&1; then
        tail -n 30 "$work/build.log" >&2
        echo "oocc.sh: oocc $pin didn't build" >&2
        rm -rf "$work"
        exit 1
    fi
    mkdir "$work/bin"
    for t in ca65 ld65; do
        "$work/src/bin/$t" --version 2>&1 | grep -q '(oocc)' || {
            echo "oocc.sh: oocc $pin built no $t of oocc's" >&2; rm -rf "$work"; exit 1; }
        cp "$work/src/bin/$t" "$work/bin/$t"
    done
    rm -rf "$work/git" "$work/src"
    echo "$pin" > "$work/.built"
    if ! mv -T "$work" "$dir" 2>/dev/null; then
        [ -f "$dir/.built" ] || { echo "oocc.sh: can't put oocc at $dir" >&2; exit 1; }
        rm -rf "$work"                  # (another build put it there first)
    fi
fi
echo "$dir"
