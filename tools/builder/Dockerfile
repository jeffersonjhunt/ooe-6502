# The image this repository's gate runs in on the fleet's Actions runner (the workflow is
# .gitea/workflows/gate.yaml; the runbook is README.md, beside this file). It began as the sdlc skill's
# `forge.py gate init` starter; what follows the starter's list is ooe-6502's.
#
# WHAT OOE-6502'S GATE NEEDS (`sh tools/check.sh`, every step), and which step needs it:
#   cmake, make, g++                 the native builds and their suites: the presets `fast` and `dev` (ASan and
#                                    UBSan are gcc's own libraries, which come with g++)
#   (no cc65)                        test_disasm's ca65 and ld65 are oocc's, at its pin: tools/check.sh fetches
#                                    oocc from the forge and builds it in the run, with the make and g++ above,
#                                    as the other repositories take a sibling at its pin (ooe-6502 issue 135)
#   ninja-build, xz-utils            the preset `web`'s generator; emsdk unpacks its downloads with xz
#   Emscripten 6.0.12, in /opt/emsdk the WebAssembly build and its tests, run directly (tools/web_build.sh takes
#                                    the direct way when emcc is on the PATH; at a desk it is a container)
#   node 24.19.0 with npm            emsdk's own node, the one Emscripten runs its tests with, is the image's one
#                                    node: vitest, the page builds (Vite) and Playwright run on it too
#   /opt/ooe/ui/node_modules         `npm ci` of apps/web/ui's lock file. A job's checkout has no node_modules:
#                                    tools/check.sh links this folder in as apps/web/ui/node_modules
#                                    (OOE_GATE_NODE_MODULES), one directory link, as a worktree gets it
#   Playwright's Chromium and WebKit the e2e steps: the browsers of the Playwright the lock file pins, in
#   in /opt/ooe/browsers             PLAYWRIGHT_BROWSERS_PATH, with the Debian packages they need
#   /opt/ooe/fixtures                test/host/fixtures' contents: the public CPU test suites, fetched at their
#                                    pinned commits by tools/fetch_fixtures.py, and the owner's own ROMs, disks and
#                                    tunes, fetched by gate-data.sh (below). tools/check.sh links each folder and
#                                    each CPU test image into the checkout (OOE_GATE_FIXTURES), never file by file
#   awscli                           gate-data.sh's client, used in that one RUN of this file and nowhere else
#   valgrind                         not the gate's: callgrind's host instruction counts for the speed script in
#                                    tools/bench, a run with a command of its own (issue 130)
# LANG=C.UTF-8 (the base's libc has it; no package): the tools' messages read as UTF-8, as at a desk.
# git's system-wide safe.directory: a job's clone is root's and the job is root, but a clone made by another user
# must still be readable.
#
# THE OUTSIDE DOWNLOADS, each made here, and how each is pinned. One file comes in a run instead: the OODOS card
# for the web steps (tools/fetch_oo2_card.py), from the owner's assets site, checked by its SHA-256.
#   Debian's packages                the archive's state at SNAPSHOT (below), Playwright's browser packages too
#   emsdk                            its repository at the commit EMSDK_COMMIT (the tag 6.0.12); it installs the
#                                    release 6.0.12, and the RUN checks emcc says that release's own commit and
#                                    node its version
#   the npm packages                 apps/web/ui/package-lock.json: every version and its integrity sum (`npm ci`)
#   Playwright's browsers            the builds the pinned Playwright names, from its own download site
#   the CPU test suites              the commits in tools/fetch_fixtures.py; Dormann's images by SHA-256 as well
# The image files (`gate init --image-file`; the tag covers each): apps/web/ui/package.json and package-lock.json,
# tools/fetch_fixtures.py, tools/builder/gate-data.sh.
#
# THE OWNER'S FIXTURES ARE PROTECTED (AGENTS.md): nothing of them is listed, opened or named, here or in a log.
# They come from the private bucket in one RUN, with the repository's variable GATE_DATA and the read-only key
# as BuildKit secrets (files under /run/secrets for that RUN alone: in no layer, no argument, no ENV), by
# gate-data.sh, whose every fetch is silent. A build that was given no secrets fails there with one line. A desk
# try of everything else: `docker build --build-arg PRIVATE_DATA=skip`; that image has none of the owner's
# fixtures, and tools/check.sh refuses to run without them.
#
# WHAT A GATE IMAGE MUST CONTAIN, whatever else the project adds:
#   git and CA certificates          the checkout
#   python3                          the mark on the commit (standard library only)
#   sh, coreutils, and util-linux's  the gate step: `flock -w` is the wait in the host's lock's own queue.
#   flock, which has -w              Debian's base image has them. With a flock that has no -w (busybox's) the
#                                    job still runs but waits by tries, which queued gate.sh runs can starve.
# Then add what the gate's command needs (a compiler, an assembler, a test runner, a browser's libraries), in
# the one RUN below, and say here what and why. THIS FILE IS WHERE A PROJECT'S TOOLS GO: nothing is added to the
# fleet's gate tool, its image or a build host for one project's needs. Everything the gate needs is in this
# image: a job gets nothing else but the repository.
#
# AN OUTSIDE DOWNLOAD IS PINNED AND MADE HERE, when the image is built, not in each run: a version, a commit or
# a checksum that the RUN checks. No source is banned; an unpinned one is. (The gate's test asks someone to look
# at each new URL or dotted name in this file: URLS_HERE and SAYABLE_HERE in it.)
#
# THE IMAGE'S TAG covers everything the build reads: this file, each image file (above) and GATE_DATA's text
# (its SHA-256; the text is in no log). So a change to any of them, a comment here too, is a new tag and one
# build, made with --no-cache because of the data, so it takes the time of a whole build. The image files are
# the build's whole context: nothing else of the repository can be copied in, and this file has one FROM, and
# no mount but the three secrets' (the gate's test holds that). New data under the same GATE_DATA text is not
# seen: the text's first line carries a version word, and it is changed. No Docker in a job: none is installed.
#
# How far it is pinned:
# - the base, by digest, through the build argument BASE. Its default is the public reference (Debian 13, trixie,
#   the slim variant; the digest is the multi-platform index), so this file builds anywhere as it is and names
#   no registry. The workflow's build gives `--build-arg BASE=<the registry>/ci/<the text after ARG BASE=>`: the
#   registry's own copy of the same manifest, so the digest is the same and docker checks it. It reads that text
#   with sed, so: ONE `ARG BASE=` line, at the start of a line, with no quotes, and one `FROM ${BASE}`. There is
#   no fall-back to Docker Hub: a base that is not in the registry's `ci` fails the build. To move to a new
#   digest, have it copied there first (the runbook says how), then change the line;
# - every Debian package, by the archive's state at one moment: apt reads only snapshot.debian.org at SNAPSHOT, so
#   the same file installs the same versions for as long as that service keeps the moment. No version is written
#   out package by package; the moment fixes them all, the dependencies included;
# - not pinned: the snapshot service being there. Without it a build fails; it never falls back.
# To move to newer packages, change SNAPSHOT (and the base's digest to one from about the same day).

ARG BASE=debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979
FROM ${BASE}

ARG SNAPSHOT=20261226T000000Z
ARG DEBIAN_FRONTEND=noninteractive
# The base has no CA certificates yet, so the archive is read over plain HTTP: apt checks every index against
# Debian's signing keys, which are in the base. A snapshot's indexes are past their Valid-Until by design.
RUN rm -f /etc/apt/sources.list.d/* /etc/apt/sources.list \
    && printf '%s\n' \
        "deb http://snapshot.debian.org/archive/debian/$SNAPSHOT trixie main" \
        "deb http://snapshot.debian.org/archive/debian/$SNAPSHOT trixie-updates main" \
        "deb http://snapshot.debian.org/archive/debian-security/$SNAPSHOT trixie-security main" \
        > /etc/apt/sources.list \
    && printf '%s\n' 'Acquire::Check-Valid-Until "false";' 'Acquire::Retries "3";' > /etc/apt/apt.conf.d/99snapshot \
    && apt-get update \
    && apt-get install -y --no-install-recommends \
        git ca-certificates python3 \
        cmake make g++ ninja-build xz-utils awscli valgrind \
    && rm -rf /var/lib/apt/lists/* \
    && git config --system --add safe.directory '*'
ENV LANG=C.UTF-8

# Emscripten, and its node as the image's node. emsdk's repository at the tag's commit; the release it installs is
# checked by what emcc and node say of themselves, so another build of either fails here.
ARG EMSDK_COMMIT=35ff8a6d150541276abbc6bae512ca90bcfbe220
RUN git init -q /opt/emsdk && cd /opt/emsdk \
    && git fetch -q --depth 1 https://github.com/emscripten-core/emsdk.git "$EMSDK_COMMIT" \
    && git -c advice.detachedHead=false checkout -q --detach FETCH_HEAD \
    && ./emsdk install 6.0.12 && ./emsdk activate 6.0.12 \
    && rm -rf .git downloads \
    && ln -s /opt/emsdk/node/24.19.0_64bit /opt/node \
    && test "$(/opt/node/bin/node --version)" = v24.19.0 \
    && PATH=/opt/node/bin:$PATH EM_CONFIG=/opt/emsdk/.emscripten /opt/emsdk/upstream/emscripten/emcc --version \
        | grep -qF '6.0.12 (5488e0871d46d19a3209988190fa6a653126256f)'
ENV EMSDK=/opt/emsdk EM_CONFIG=/opt/emsdk/.emscripten
ENV PATH=/opt/emsdk:/opt/emsdk/upstream/emscripten:/opt/node/bin:$PATH

# The page's packages, as the lock file has them, and the browsers of the Playwright among them with the Debian
# packages those need (from the snapshot above). tools/check.sh links node_modules into a job's checkout.
ENV PLAYWRIGHT_BROWSERS_PATH=/opt/ooe/browsers
ENV OOE_GATE_NODE_MODULES=/opt/ooe/ui/node_modules
COPY apps/web/ui/package.json apps/web/ui/package-lock.json /opt/ooe/ui/
RUN cd /opt/ooe/ui \
    && npm ci --no-audit --no-fund \
    && apt-get update \
    && npx playwright install --with-deps chromium webkit \
    && rm -rf /var/lib/apt/lists/* /root/.npm

# The fixtures: the public CPU test suites at their pinned commits, then the owner's own (protected: above).
ENV OOE_GATE_FIXTURES=/opt/ooe/fixtures
COPY tools/fetch_fixtures.py tools/builder/gate-data.sh /opt/ooe/
RUN python3 -I /opt/ooe/fetch_fixtures.py --out /opt/ooe/fixtures
ARG PRIVATE_DATA=fetch
RUN --mount=type=secret,id=CI_DATA_KEY_ID --mount=type=secret,id=CI_DATA_KEY --mount=type=secret,id=GATE_DATA \
    sh /opt/ooe/gate-data.sh "$PRIVATE_DATA" /opt/ooe/fixtures
