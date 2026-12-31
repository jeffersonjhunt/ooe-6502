#!/bin/sh
# The test tiers (docs/testing.md): what to run on a branch, before a build goes to staging, and before a
# release whose emulator C++ changed. It is the gate's command, at a desk and in a job on the fleet's Actions
# runner (.gitea/workflows/gate.yaml; tools/builder/README.md).
#
#   tools/check.sh changed [BASE]     # what the branch's changes touch: at a desk, where the history is
#   tools/check.sh changed --list     # the paths that differ, the base, and what they choose as names (its last
#                                     # line, `names: ...`): the fast build configured, nothing built or run
#   tools/check.sh NAME...            # what these names choose: in a job, whose clone is one commit with no
#                                     # history. Whoever starts the run names them (`changed --list` at a desk)
#   tools/check.sh                    # all: every suite, the emulator's own under the sanitizers too, and web
#   tools/check.sh quick              # a few minutes: before staging
#   tools/check.sh full               # before a release whose emulator C++ changed
#   tools/check.sh quick --url URL    # and the e2e smoke set against URL
#   tools/check.sh full --url URL     # and the whole e2e suite against URL
#   tools/check.sh full --jobs 4      # the sanitizer tests 4 at once, not one a CPU (a shared host)
#   tools/check.sh full --exclude test_app_tty   # a native suite left out (e.g. no terminal for Ctrl-Z)
#
# changed: the paths that differ between BASE and the working tree, from their merge base (git diff
#   --no-renames: committed or not, but tracked: commit or add a new file first). BASE is by default
#   Gitea's main as it is now: origin/main, fetched first (a local main is often far behind, and then
#   nearly every path differs); if the fetch fails, origin/main as last fetched; with no origin/main, the
#   local main; either way it says so, and the line naming the base gives its commit. The paths are mapped
#   to labels by tools/test-map.txt (tools/test_map.py); it prints which path chose which labels and
#   suites. Then the OO-1 kit's and the test ROMs' sums (tools/check_kit.py), the test ROMs rebuilt from their
#   sources with oocc's tools and compared byte for byte (test_roms_match_sources), the fast build and the
#   suites chosen (ctest, the `fast` preset); the WebAssembly build, vitest, the page build, the whole e2e suite on Chromium and
#   WebKit's smoke set if web is chosen, and the same for the OO-2's page (its build, VITE_MACHINE=oo2, and its own
#   e2e projects over e2e/oo2/: docs/plans/oo2-web.md). If a path is
#   the emulator's C++ or its build, the chosen suites that are the emulator's own (label emu) under
#   ASan/UBSan too (the `dev` preset), --jobs at once (default 4 here, not one a CPU). It fails on a
#   path the map doesn't cover, an untracked file (unless --allow-untracked), a tool the choice needs
#   that isn't here (docker for web), a ctest run whose
#   every entry skipped, and an empty diff, a check that examined nothing (unless --allow-empty).
# NAME...: a label a suite carries, a suite (test_NAME) or one of its CTest entries, or a word: all, native (every
#   suite), sanitize (the named suites that are the emulator's own, under ASan/UBSan too), web (the WebAssembly
#   build and its tests, vitest, the page builds, the e2e steps), slow (the slow shares), none (the kit's sums
#   alone). tools/test_map.py names says what they choose; a name that is none of these is an error (exit 2,
#   nothing is run), never a skip. The steps are `changed`'s, for that choice. NOT run with names, and the run
#   says so: working out what changed, which needs the history. In a job quick and full are a run with a command
#   of its own (`gate start --cmd 'sh tools/check.sh quick'`: a try, no mark), and full's parts by name are
#   `native sanitize web` (that is `all`) and `slow`.
# quick: the kit's sums; every native test but the diagnostics' slow shares, built optimised without the
#   sanitizers (the `fast` preset, under a minute); the WebAssembly build
#   and its tests; vitest; the page build; the e2e smoke set (the tests
#   tagged @smoke, a few of each part of the page). Each page: the OO-1's
#   and the OO-2's (--url is the OO-1's).
# full: quick's steps with the slow shares (the release check: the long diagnostics' cases, which re-prove frozen
#   ROMs, run here alone; the owner, 2026-12-18), and the emulator's own suites (label emu: never the
#   OODOS, BIOS or Apple-mode suites) under ASan/UBSan (the `dev`
#   preset); the whole e2e suite (Chromium; WebKit's smoke set), each page.
#
# Every step runs, a failure or not, and the table at the end says which
# failed; the exit status is 1 if any did. A step's output is in
# $CHECK_LOGS (a new temporary directory by default), named for the step.
#
# Needs: cmake, python3, git, node (npm ci done in apps/web/ui), Docker for
# the WebAssembly build, and the fixtures (tools/fetch_fixtures.py; without
# them, tests skip: the e2e line says how many). The Apple-1 and Eater suites
# run the committed test ROMs (test/host/roms). The WebAssembly build bind-mounts the
# checkout, and a bind mount resolves on the Docker daemon's host: from inside
# a container, set HOSTPATH to a command that maps a local path to the host's,
# as tools/web_build.sh takes it.
#
# In the builder image (tools/builder/Dockerfile) there is no Docker and none is needed: Emscripten is on the
# PATH, and tools/web_build.sh runs the WebAssembly build directly. The image holds the fixtures and the page's
# node_modules, and names them in OOE_GATE_FIXTURES and OOE_GATE_NODE_MODULES: what a job's checkout lacks of
# them is linked in here, each fixture folder and each CPU test image by one link (never file by file), and
# node_modules by one, as a worktree gets them.
set -u

# cores: the workers a build or a test run starts. nproc, or fewer where the job's cgroup caps its CPU time: a gate
# job on a build host is capped at 12 cores while nproc still says the host's 24 (sdlc 1.14.0, gate scaffold 4), and
# more workers than the cap only queue, so the suites near their time limits run out of it. No cap (a desk): nproc.
cores() {
    n=$(nproc)
    if [ -r /sys/fs/cgroup/cpu.max ] && read -r q p </sys/fs/cgroup/cpu.max && [ "$q" != max ]; then
        case $q$p in *[!0-9]*) ;; *) [ "$p" -gt 0 ] && c=$(((q + p - 1) / p)) && [ "$c" -ge 1 ] && [ "$c" -lt "$n" ] && n=$c ;; esac
    fi
    echo "$n"
}

names=
case ${1:-} in
quick | full | changed) tier=$1 ;;
*) tier=names ;;
esac
url= jobs= # the sanitizer tests: full, one a CPU; changed, 4 at once; on a host shared with other work, --jobs 4
exclude= # --exclude NAME: native suites left out (ctest -E); the summary names them
base= fetched= allow_empty= allow_untracked= list= # changed: the branch's BASE (none: origin/main, fetched); whether an
# empty diff, untracked files pass; --list: the paths only
[ "$tier" = names ] || shift
if [ "$tier" = changed ] && [ $# -gt 0 ]; then
    case $1 in -*) ;; *) base=$1; shift ;; esac
fi
while [ $# -gt 0 ]; do
    case $1 in
    --url) url=${2:?--url needs a URL}; shift ;;
    --jobs) jobs=${2:?--jobs needs a number or all}; shift ;;
    --exclude) exclude="${exclude:+$exclude|}${2:?--exclude needs a suite}"; shift ;;
    --allow-empty) [ "$tier" = changed ] && allow_empty=1 || tier=bad ;;
    --allow-untracked) [ "$tier" = changed ] && allow_untracked=1 || tier=bad ;;
    --list) [ "$tier" = changed ] && list=1 || tier=bad ;;
    -*) tier=bad ;;
    *) [ "$tier" = names ] && names="$names $1" || tier=bad ;;
    esac
    shift
done
[ "$tier" != names ] || [ -n "$names" ] || names=" all"
[ -n "$jobs" ] || { case $tier in changed | names) jobs=4 ;; *) jobs=all ;; esac; }
[ "$jobs" = all ] && jobs=$(cores)
case $jobs in '' | *[!0-9]* | 0) tier=bad ;; esac
case $tier in
quick | full | changed | names) ;;
*)
    echo "usage: tools/check.sh changed [BASE] [--allow-empty] [--allow-untracked] [--jobs N|all] [--exclude SUITE]..." >&2
    echo "       tools/check.sh changed [BASE] --list" >&2
    echo "       tools/check.sh [NAME...] [--jobs N|all] [--exclude SUITE]...     (no NAME: all)" >&2
    echo "       tools/check.sh quick|full [--url URL] [--jobs N|all] [--exclude SUITE]..." >&2
    exit 2
    ;;
esac

repo=$(cd "$(dirname "$0")/.." && pwd)
emu=$repo
ui=$emu/apps/web/ui
logs=${CHECK_LOGS:-$(mktemp -d)}
mkdir -p "$logs"
map=${HOSTPATH:-$(command -v hostpath || true)} # for web_build.sh's bind mount
summary=$logs/summary
: >"$summary"
unset OO1_BASE_URL OO2_BASE_URL # the local builds unless --url (the OO-1's)
# The harness's case selection (harness.h): exported by hand, it would make every suite list its cases, or
# run a share of them, and pass. The CTest entries set them too; this is for everything else run here.
unset OOE_TEST_LIST OOE_TEST_SHARD OOE_TEST_CASES OOE_TEST_EXCEPT

# changed: the base (origin/main, fetched, by default), then the paths that differ, into $logs/paths.
changed_paths() {
    if [ "$(git -c safe.directory='*' -C "$repo" rev-parse --is-shallow-repository 2>/dev/null)" = true ]; then
        echo "tools/check.sh changed: NOT run: this clone is one commit with no history (a job's): work out what" >&2
        echo "  changed at a desk (tools/check.sh changed --list) and name it here: tools/check.sh NAME..." >&2
        return 1
    fi
    if [ -z "$base" ]; then
        if GIT_TERMINAL_PROMPT=0 git -c safe.directory='*' -C "$repo" fetch -q origin main </dev/null 2>/dev/null; then
            fetched="fetched now"
        else
            fetched="not fetched (offline?), as last fetched"
        fi
        if git -c safe.directory='*' -C "$repo" rev-parse -q --verify refs/remotes/origin/main >/dev/null; then
            base=origin/main
            [ "$fetched" = "fetched now" ] ||
                echo "tools/check.sh changed: could not fetch origin: origin/main as last fetched"
        else
            base=main fetched="no origin/main"
            echo "tools/check.sh changed: no origin/main here: comparing with the local main, which may be behind"
        fi
    fi
    at=$(git -c safe.directory='*' -C "$repo" rev-parse --short=10 "$base^{commit}") || {
        echo "tools/check.sh: no commit $base" >&2
        return 1
    }
    mb=$(git -c safe.directory='*' -C "$repo" merge-base "$base" HEAD) || {
        echo "tools/check.sh: no merge base with $base" >&2
        return 1
    }
    git -c safe.directory='*' -C "$repo" diff --no-renames --name-only "$mb" >"$logs/paths" || return 1
    # A new file nobody added is in no diff: say so rather than pass it by.
    git -c safe.directory='*' -C "$repo" ls-files --others --exclude-standard >"$logs/untracked" || return 1
    if [ -s "$logs/untracked" ]; then
        echo "tools/check.sh changed: untracked, so in no diff:"
        sed 's/^/  /' "$logs/untracked"
        if [ -z "$allow_untracked" ]; then
            echo "  (git add them, or ignore them in .gitignore; --allow-untracked to go on without them)" >&2
            return 1
        fi
    fi
    n=$(wc -l <"$logs/paths")
    echo "tools/check.sh changed: $n path(s) differ from $base at $at${fetched:+, $fetched} (merge base $(echo "$mb" | cut -c1-10))"
    [ -z "$list" ] || sed 's/^/  /' "$logs/paths"
    if [ "$n" -eq 0 ]; then
        echo "tools/check.sh changed: nothing differs, so nothing was examined"
        [ -n "$allow_empty" ] && return 0
        echo "  (--allow-empty if that is what you meant)" >&2
        return 1
    fi
}

# The fixtures (the owner's ROMs, disks and tunes, gitignored; a worktree gets them as links): without them
# the tests that need them skip, and a skip passes, so a run without them would say "ok" having run less.
fixtures=$emu/test/host/fixtures
missing=
for item in 6502_functional_test.bin 65C02_extended_opcodes_test.bin apple2e disks harte harte65816 SIDs; do
    # The builder image's: one link each, a folder or a CPU test image, where the checkout has none.
    if [ -n "${OOE_GATE_FIXTURES:-}" ] && [ -e "$OOE_GATE_FIXTURES/$item" ] && [ ! -e "$fixtures/$item" ]; then
        ln -s "$OOE_GATE_FIXTURES/$item" "$fixtures/$item"
    fi
    if [ ! -e "$fixtures/$item" ] || { [ -d "$fixtures/$item" ] && [ -z "$(ls -A "$fixtures/$item")" ]; }; then
        missing="$missing $item"
    fi
done
if [ -n "$missing" ] && [ -z "$list" ]; then # (--list runs nothing, so needs none)
    echo "tools/check.sh: not in $fixtures (or empty):$missing" >&2
    echo "  (tools/fetch_fixtures.py, or links to a checkout that has them)" >&2
    exit 1
fi
# oocc's ca65 and ld65 at tools/oocc.pin, test_disasm's (tools/oocc.sh): fetched and built once per pin, before any
# configure, so its round trips run and never skip for want of them. No stock cc65 is used. Every configure is given
# the folder it printed (EMU_OOCC_DIR), and CMake stops if that folder holds no oocc at the pin (R144-1).
oocc=
if [ -z "$list" ] && ! oocc=$("$repo/tools/oocc.sh"); then
    echo "tools/check.sh: no oocc for test_disasm's round trips (tools/oocc.sh)" >&2
    exit 1
fi
# The page's packages, the builder image's: one link, where the checkout has none.
if [ -n "${OOE_GATE_NODE_MODULES:-}" ] && [ -d "$OOE_GATE_NODE_MODULES" ] && [ ! -e "$ui/node_modules" ]; then
    ln -s "$OOE_GATE_NODE_MODULES" "$ui/node_modules"
fi
failed=0
start=$(date +%s)

# step NAME COMMAND...: runs it in a subshell, its output to $logs/NAME.log.
step() {
    name=$1
    shift
    printf '%-28s ' "$name"
    t0=$(date +%s)
    ("$@") >"$logs/$name.log" 2>&1
    rc=$?
    secs=$(($(date +%s) - t0))
    if [ $rc -eq 0 ]; then
        result=ok
    else
        result="FAILED ($rc)"
        failed=1
    fi
    printf '%-12s %4d s\n' "$result" "$secs"
    printf '%-28s %-12s %4d s\n' "$name" "$result" "$secs" >>"$summary"
    # A job's logs are gone with the job: the end of a failed step's is said here.
    if [ $rc -ne 0 ]; then
        echo "  the end of $logs/$name.log:"
        tail -n 60 "$logs/$name.log" | sed 's/^/  | /'
    fi
}

kit() { python3 -I -B "$repo/tools/check_kit.py"; }
# The committed test ROMs rebuilt from their sources with oocc's ca65 and ld65 (the folder above) and compared byte
# for byte (test/host/roms/Makefile's check, ooe-6502 issue 153): every tier, as the kit's sums are.
roms() { make -C "$repo/test/host/roms" check OOCC="$oocc"; }
build() { cd "$emu" && cmake --preset "$1" ${oocc:+"-DEMU_OOCC_DIR=$oocc"} && cmake --build --preset "$1" -j"$(cores)"; }
# skips LOG: "N entries, S skipped, R not run" from a ctest run's output; the names of the skipped after.
skips() {
    n=$(grep -cE '^ *[0-9]+/[0-9]+ Test +#' "$1")
    sk=$(grep -E '^ *[0-9]+/[0-9]+ Test +#.*\*\*\*Skipped' "$1" | sed -E 's/.*#[0-9]+: ([^ ]+) .*/\1/' | tr '\n' ' ')
    nr=$(grep -E '^ *[0-9]+/[0-9]+ Test +#.*\*\*\*Not Run' "$1" | sed -E 's/.*#[0-9]+: ([^ ]+) .*/\1/' | tr '\n' ' ')
    sk=${sk% } nr=${nr% }
    echo "$n entries, $(echo $sk | wc -w) skipped${sk:+ ($sk)}, $(echo $nr | wc -w) not run${nr:+ ($nr)}"
}
native() { # $1: the preset; $2: the jobs; then ctest's own arguments (-L, -R)
    preset=$1
    j=${2:-$(cores)}
    shift 2
    # The summary counts this run's skipped parts, not an earlier run's: emptied before anything can fail.
    last=$emu/build/$preset/Testing/Temporary/LastTest.log
    [ ! -f "$last" ] || : >"$last"
    build "$preset" || return 1
    # A suite left out by --exclude goes with every entry it has (a split suite's parts, its _cases).
    excluded=
    if [ -n "$exclude" ]; then
        # Its status is test_map.py's, not a pipe's: a name that is no suite fails, rather than exclude nothing.
        python3 -I -B "$repo/tools/test_map.py" entries --build "$emu/build/$preset" \
            $(echo "$exclude" | tr '|' ' ') >"$logs/excluded-$preset" || return 1
        [ -s "$logs/excluded-$preset" ] || { echo "tools/check.sh: --exclude $exclude: no entries"; return 1; }
        excluded="^($(paste -sd'|' "$logs/excluded-$preset"))\$"
    fi
    # quick leaves out the slow shares' entries (<suite>_slow_KofM, tools/test_map.py's SLOW): full runs them.
    if [ "$tier" = quick ]; then
        excluded="${excluded:+$excluded|}_slow_[0-9]+of[0-9]+\$"
    fi
    ctest --preset "$preset" -j"$j" ${excluded:+-E "$excluded"} "$@"
    rc=$?
    # In `changed`, a run whose every entry skipped examined nothing: it fails (a whole tier would have said so).
    if { [ "$tier" = changed ] || [ "$tier" = names ]; } && [ $rc -eq 0 ]; then
        total=$(grep -cE '^ *[0-9]+/[0-9]+ Test +#' "$logs/$name.log")
        ran=$(grep -E '^ *[0-9]+/[0-9]+ Test +#' "$logs/$name.log" | grep -cvE '\*\*\*(Skipped|Not Run)')
        if [ "$ran" -eq 0 ]; then
            echo "tools/check.sh: every one of the $total chosen entries skipped: nothing was examined"
            return 1
        fi
    fi
    return $rc
}
wasm() { HOSTPATH=$map "$emu/tools/web_build.sh"; }
vitest() { cd "$ui" && npm test; }
page() { cd "$ui" && OO1_CORE_DIR="$emu/build/web/apps/web" npm run build; }
# The OO-2's page, into dist-oo2/ (its e2e projects serve it): an old one goes first, so a failed build isn't tested.
page_oo2() { cd "$ui" && rm -rf dist-oo2 && VITE_MACHINE=oo2 OO1_CORE_DIR="$emu/build/web/apps/web" npm run build; }
e2e() { # $1: the page's URL, or empty for the local build; $2: the skips by design; then --grep @smoke, or nothing
    target=$1
    skips=$2
    shift 2
    cd "$ui" || return 1
    if [ -n "$target" ]; then
        OO1_BASE_URL=$target npx playwright test "$@"
    else
        npx playwright test "$@" # OO1_BASE_URL unset, not empty: empty would be a URL of "/"
    fi
    rc=$?
    # The log so far is this run's output (step sends it there).
    skipped=$(grep -oE '^ +[0-9]+ skipped' "$logs/$name.log" | grep -oE '[0-9]+')
    if [ "${skipped:-0}" -gt "$skips" ]; then
        echo "tools/check.sh: $skipped skipped, $skips by design (WebKit has no clipboard or isMobile)"
        return 1
    fi
    return $rc
}
# changed: the paths, then the labels and suites they choose (tools/test_map.py), into $logs/select.
changed_select() {
    changed_paths || return 1
    [ -s "$logs/paths" ] || return 0
    # The suites and their labels are read from the configured build; --list builds nothing.
    if [ -n "$list" ]; then
        configure fast || return 1
    else
        build fast >"$logs/configure-fast.log" 2>&1 || {
            echo "tools/check.sh: the fast build failed: $logs/configure-fast.log" >&2
            return 1
        }
    fi
    xargs python3 -I -B "$repo/tools/test_map.py" select --build "$emu/build/fast" --out "$logs/select" \
        --base "$mb" -- \
        <"$logs/paths" || return 1
    [ -n "$list" ] || needs
}
configure() {
    (cd "$emu" && cmake --preset "$1" ${oocc:+"-DEMU_OOCC_DIR=$oocc"}) >"$logs/configure-$1.log" 2>&1 || {
        echo "tools/check.sh: cmake --preset $1 failed: $logs/configure-$1.log" >&2
        tail -n 30 "$logs/configure-$1.log" >&2
        return 1
    }
}
# NAME...: what the names choose (tools/test_map.py names), into $logs/select as changed_select leaves it.
named_select() {
    configure fast || return 1
    # shellcheck disable=SC2086 # (a list of names)
    python3 -I -B "$repo/tools/test_map.py" names --build "$emu/build/fast" --out "$logs/select" $names || return $?
    needs
}
# needs: the tools what was chosen will run, there before anything runs: docker for the WebAssembly build.
# (The ROMs come in the kit and test/host/roms, so no suite needs cc65; test_disasm's ca65 and ld65 are oocc's.)
needs() {
    lack=
    if grep -qx web "$logs/select/steps" && ! command -v emcc >/dev/null 2>&1 &&
        ! docker version >/dev/null 2>&1; then
        lack="$lack docker"
    fi
    if [ -n "$lack" ]; then
        echo "tools/check.sh changed: what was chosen needs what isn't here:$lack"
        return 1
    fi
}
regex() { # the CTest names in file $1 as one anchored -R pattern
    printf '^(%s)$' "$(paste -sd'|' "$1")"
}

not_run="NOT run: working out what changed (tools/check.sh changed, at a desk: it needs the history)"
said=$tier
[ "$tier" != names ] || said=${names# }
echo "tools/check.sh ${said}${url:+ --url $url}; logs in $logs"
if [ "$tier" = changed ] || [ "$tier" = names ]; then
    rm -rf "$logs/select" "$logs/select.rc" "$logs/paths"
    if [ "$tier" = names ]; then
        echo "$not_run"
        { named_select; echo $? >"$logs/select.rc"; } 2>&1 | tee "$logs/select.log"
        # A name that is nothing: exit 2, and nothing was run.
        [ "$(cat "$logs/select.rc")" != 2 ] || exit 2
    else
        { changed_select; echo $? >"$logs/select.rc"; } 2>&1 | tee "$logs/select.log"
    fi
    if [ "$(cat "$logs/select.rc")" != 0 ]; then
        echo "tools/check.sh $said: FAILED (above); logs in $logs"
        exit 1
    fi
    [ -z "$list" ] || exit 0
    if [ "$tier" = changed ] && [ ! -s "$logs/paths" ]; then
        echo "tools/check.sh changed: $(($(date +%s) - start)) s, nothing to examine (--allow-empty); logs in $logs"
        exit 0
    fi
    echo
    steps=$(tr '\n' ' ' <"$logs/select/steps") # one line: the case patterns below match " name "
    preset=fast
    step kit kit
    step test_roms_match_sources roms
    if [ -s "$logs/select/suites" ]; then
        step native-fast native fast "$(cores)" -R "$(regex "$logs/select/suites")"
    fi
    if [ -s "$logs/select/sanitize" ]; then
        preset="fast dev"
        step native-dev native dev "$jobs" -R "$(regex "$logs/select/sanitize")"
    fi
    case " $steps " in *" web "*)
        # The page holds every card, the BIOS and the demo card: the whole e2e suite on Chromium, WebKit's
        # smoke set (as full does); and the same for the OO-2's page.
        step wasm wasm
        step vitest vitest
        step page-build page
        step page-build-oo2 page_oo2
        step e2e e2e "" 0 --project chromium
        step e2e-webkit-smoke e2e "" 0 --project webkit --grep @smoke
        step e2e-oo2 e2e "" 0 --project oo2-chromium
        step e2e-oo2-webkit-smoke e2e "" 0 --project oo2-webkit --grep @smoke
        ;;
    esac
    if [ ! -s "$logs/select/suites" ] && [ -z "$steps" ]; then
        echo "tools/check.sh $said: no suite and no step was chosen (none): nothing more to run"
    fi
else
    step kit kit
    step test_roms_match_sources roms
    preset=fast
    step native-fast native fast "$(cores)"
    if [ "$tier" = full ]; then
        preset="fast dev"
        step native-dev native dev "$jobs" -L '^emu$'
    fi
    step wasm wasm
    step vitest vitest
    step page-build page
    step page-build-oo2 page_oo2
    # The OO-1's projects, named: the OO-2's (oo2-*) are their own steps, and --url is the OO-1's page.
    oo1="--project chromium --project webkit"
    if [ "$tier" = quick ]; then
        step e2e-smoke e2e "" 0 $oo1 --grep @smoke
        step e2e-oo2-smoke e2e "" 0 --project oo2-chromium --project oo2-webkit --grep @smoke
        if [ -n "$url" ]; then step e2e-smoke-url e2e "$url" 0 $oo1 --grep @smoke; fi
    else
        # The whole suite on Chromium, and WebKit's smoke set (docs/testing.md, the tiers).
        step e2e e2e "" 0 --project chromium
        step e2e-webkit-smoke e2e "" 0 --project webkit --grep @smoke
        step e2e-oo2 e2e "" 0 --project oo2-chromium
        step e2e-oo2-webkit-smoke e2e "" 0 --project oo2-webkit --grep @smoke
        if [ -n "$url" ]; then
            step e2e-url e2e "$url" 0 --project chromium
            step e2e-webkit-smoke-url e2e "$url" 0 --project webkit --grep @smoke
        fi
    fi
fi

echo
# A suite that skips a part says SKIP and passes; ctest keeps every test's output in LastTest.log.
for p in $preset; do
    last=$emu/build/$p/Testing/Temporary/LastTest.log
    if [ -f "$logs/native-$p.log" ]; then
        printf '%-28s %s\n' "native-$p" "$(skips "$logs/native-$p.log")"
    fi
    if [ -f "$logs/native-$p.log" ] && [ -f "$last" ]; then
        printf '%-28s %s parts skipped\n' "native-$p" "$(grep -c '^  SKIP' "$last")"
        grep '^  SKIP' "$last" | sort | uniq -c | sed 's/^/    /'
    fi
    [ -z "$exclude" ] || printf '%-28s %s\n' "native-$p" "left out (--exclude): $(echo "$exclude" | tr '|' ' ')"
done
for f in "$logs"/e2e*.log; do
    [ -f "$f" ] && printf '%-28s %s\n' "$(basename "$f" .log)" "$(grep -E '^ +[0-9]+ (passed|failed|skipped|flaky)' "$f" | tr -s ' ' | tr '\n' ',' | sed 's/,$//')"
done
[ "$tier" != names ] || echo "$not_run"
echo "tools/check.sh $said: $(($(date +%s) - start)) s, $([ $failed -eq 0 ] && echo 'all passed' || echo 'FAILED'); logs in $logs"
exit $failed
