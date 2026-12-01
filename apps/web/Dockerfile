# The toolchain for the `web` preset: Emscripten, pinned, and Ninja. The BIOS
# comes built, from the OO-1 kit (oo1/1.0). Built and run by tools/web_build.sh.
FROM emscripten/emsdk:6.0.12
RUN apt-get update \
 && apt-get install -y --no-install-recommends ninja-build \
 && rm -rf /var/lib/apt/lists/*
