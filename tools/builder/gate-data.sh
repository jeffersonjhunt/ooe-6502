#!/bin/sh
# The owner's own fixtures (ROMs, disks, tunes), fetched into the builder image when it is built. Run by one RUN
# of tools/builder/Dockerfile, which mounts the three settings as files under /run/secrets for that RUN alone:
#
#   sh gate-data.sh fetch|skip DEST
#
# THE FIXTURES ARE PROTECTED (AGENTS.md): nothing here prints an address, a folder or a file's name. Every
# command that touches them has its output thrown away, there is no `set -x`, and a failure says which entry by
# its number in GATE_DATA and nothing more. The key is given to the client through this process's environment:
# it is in no argument, no file and no layer.
#
# GATE_DATA is text, one entry a line. Blank lines and lines starting with `#` are skipped, anywhere (the first
# line is such a comment, with the data's version word):
#
#   <address><TAB><destination, relative to DEST>
#
# Exactly one tab separates the two, and either side may hold spaces (no tab); spaces around each side are
# trimmed. A line with no tab, or more than one, is refused.
#
# The destinations are the places test/host/README.md ("Fixtures") says a person puts their own: apple2e, disks
# and SIDs, or a path under one of them. Anything else is refused: this step puts nothing anywhere else.
#
# An address ending in / is a folder, synced into the destination folder; any other is one object, copied to the
# destination path. Every destination must end up there and not empty, or the build fails.
#
# skip (a desk try: `docker build --build-arg PRIVATE_DATA=skip`) fetches nothing and says so; such an image has
# no fixtures of the owner's, and tools/check.sh refuses to run in it until they are put there.
set -eu
mode=${1:?fetch or skip} dest=${2:?the fixtures folder}
fail() { echo "data: $*" >&2; exit 1; }

case $mode in
skip) echo "data: skipped (PRIVATE_DATA=skip): this image has none of the owner's fixtures"; exit 0 ;;
fetch) ;;
*) fail "PRIVATE_DATA is fetch or skip" ;;
esac
for s in GATE_DATA CI_DATA_KEY_ID CI_DATA_KEY; do
    [ -s "/run/secrets/$s" ] ||
        fail "the build was not given $s (the repository's variable GATE_DATA and its two secrets; a desk try: --build-arg PRIVATE_DATA=skip)"
done
AWS_ACCESS_KEY_ID=$(cat /run/secrets/CI_DATA_KEY_ID)
AWS_SECRET_ACCESS_KEY=$(cat /run/secrets/CI_DATA_KEY)
export AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY AWS_DEFAULT_REGION=us-east-1 AWS_EC2_METADATA_DISABLED=true
HOME=$(mktemp -d) # the client's own files, gone with this RUN
export HOME

n=0
tab=$(printf '\t')
trim() { printf '%s' "$1" | sed 's/^ *//; s/ *$//'; }
tr -d '\r' </run/secrets/GATE_DATA >"$HOME/entries"
while IFS= read -r line || [ -n "$line" ]; do
    case $(printf '%s' "$line" | tr -d " $tab") in '' | '#'*) continue ;; esac
    n=$((n + 1))
    case $line in
    *"$tab"*"$tab"*) fail "entry $n: more than one tab (an entry is an address, one tab, a destination)" ;;
    *"$tab"*) ;;
    *) fail "entry $n: no tab (an entry is an address, one tab, a destination)" ;;
    esac
    addr=$(trim "${line%%"$tab"*}")
    to=$(trim "${line#*"$tab"}")
    case $addr in s3://?*) ;; *) fail "entry $n: what is before the tab is not an address" ;; esac
    [ -n "$to" ] || fail "entry $n: no destination after the tab"
    case "/$to/" in //* | */../* | */./*) fail "entry $n: its destination is not a plain path inside the fixtures folder" ;; esac
    case "${to%%/*}" in apple2e | disks | SIDs) ;; *) fail "entry $n: its destination is not apple2e, disks or SIDs, or under one (test/host/README.md, Fixtures)" ;; esac
    case $addr in
    */)
        mkdir -p "$dest/$to"
        aws s3 sync --only-show-errors --no-progress "$addr" "$dest/$to" >/dev/null 2>&1 ||
            fail "entry $n: the fetch failed (the client's exit $?)"
        [ -n "$(find "$dest/$to" -type f -size +0 2>/dev/null | head -n 1)" ] ||
            fail "entry $n: its destination is empty after the fetch"
        ;;
    *)
        case $to in */) fail "entry $n: one object's destination is a file's path, not a folder" ;; esac
        mkdir -p "$(dirname "$dest/$to")"
        aws s3 cp --only-show-errors --no-progress "$addr" "$dest/$to" >/dev/null 2>&1 ||
            fail "entry $n: the fetch failed (the client's exit $?)"
        [ -s "$dest/$to" ] || fail "entry $n: its destination is empty after the fetch"
        ;;
    esac
done <"$HOME/entries"
rm -rf "$HOME"
[ "$n" -gt 0 ] || fail "GATE_DATA has no entry"
echo "data: $n entries fetched"
