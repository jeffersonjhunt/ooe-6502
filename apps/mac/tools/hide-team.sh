#!/bin/bash
# A filter, stdin to stdout, that keeps the Apple team ID out of a log (ooe-6502 issue 171): TEAM's value wherever it
# appears, and any signing authority's "(XXXXXXXXXX)", become "<team>". The Makefile's archive and export logs, the
# audit's lines (tools/check-release.sh) and test-candidate's codesign lines go through it.
#
#   TEAM=<the team ID> tools/hide-team.sh < in > out
set -u
args=(-E)
# A team ID is letters and digits; anything else isn't used as a pattern.
[[ ${TEAM:-} =~ ^[A-Za-z0-9]+$ ]] && args+=(-e "s/$TEAM/<team>/g")
args+=(-e 's/\([A-Z0-9]{10}\)/(<team>)/g')
exec sed "${args[@]}"
