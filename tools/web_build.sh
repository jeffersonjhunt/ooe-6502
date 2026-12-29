#!/bin/sh
# Build and test the WebAssembly target (apps/web): in the emsdk image, or directly where Emscripten is on the
# PATH with EMSDK set (the gate's builder image, tools/builder/Dockerfile, which has no Docker):
#
#   tools/web_build.sh            # configure, build, ctest --preset web
#   tools/web_build.sh build      # configure and build only
#
# Output: build/web/apps/web/oo1.mjs and oo1.wasm (the OO-1), oo2.mjs and oo2.wasm
# (the OO-2): every target the preset builds.
#
# The checkout is bind-mounted, so the build is incremental. Bind mounts
# resolve on the Docker daemon's host, not here: from inside a container,
# set HOSTPATH to a command that maps a local path to the daemon host's
# (`hostpath` in a primate does), or run this on the host itself.
set -eu

repo=$(cd "$(dirname "$0")/.." && pwd)
steps='cmake --preset web && cmake --build --preset web'
if [ "${1:-}" != build ]; then
    steps="$steps && ctest --preset web"
fi
if [ -n "${EMSDK:-}" ] && command -v emcc >/dev/null 2>&1; then
    cd "$repo"
    exec sh -c "$steps"
fi

image=oo1-emsdk:6.0.12
map=${HOSTPATH:-$(command -v hostpath || true)}
mount=$repo
if [ -n "$map" ]; then
    mount=$("$map" "$repo")
fi

docker build -q -t "$image" "$repo/apps/web" >/dev/null

# The emsdk image's cache is root's; a non-root build keeps its own in the tree.
exec docker run --rm --user "$(id -u):$(id -g)" \
    -e HOME=/tmp -e EM_CACHE=/src/build/.emcache \
    -v "$mount:/src" -w /src "$image" sh -c "$steps"
