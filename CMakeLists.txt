# 6502 emulator: CPU core, Apple-1 machine, terminal front end, host tests.
#
#   cmake --preset dev && cmake --build --preset dev && ctest --preset dev
#
# One project builds everything with the house flags (pinled's: the full
# warning set as errors, C++20; the test API's headers stay C++17, as its
# consumers build them: test_api_consumer). The `dev` preset adds ASan/UBSan, which the
# tests rely on (test_app_tty uses LeakSanitizer to catch leaks at exit);
# `release` is the optimised build to actually run.

cmake_minimum_required(VERSION 3.19) # file(CONFIGURE) with a `<` in CONTENT, SOURCE_DIR read from an INTERFACE library
project(emu CXX)

set(CMAKE_CXX_STANDARD 20) # ooe-6502 issue 123: C++20 (the owner, 2026-12-27)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

option(EMU_SANITIZE "Build with ASan/UBSan" OFF)
option(EMU_TRACE "Compile in per-instruction and per-access tracing (EMU_LOGV)" OFF)
option(EMU_BUILD_TESTS "Build the host tests" ON)
option(EMU_COVERAGE "Build with gcc --coverage, for tools/test_coverage.py (the `coverage` preset)" OFF)

if(EMU_SANITIZE AND NOT MSVC)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

if(EMU_COVERAGE)
    add_compile_options(--coverage)
    add_link_options(--coverage)
endif()

# Applied per target rather than globally, so nothing third-party ever has to
# pass it (there is none today; easylogging++ and fmt went in Phase 2).
function(emu_house_flags target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
    if(EMU_TRACE)
        target_compile_definitions(${target} PRIVATE EMU_TRACE)
    endif()
endfunction()

include(cmake/roms.cmake)
include(cmake/variants.cmake) # the plain and testhooks libraries (B-5)
if(EMU_BUILD_TESTS)
    enable_testing() # before the apps: apps/web registers a test of its own
endif()

add_subdirectory(components/emu_log)
add_subdirectory(components/timebase)
add_subdirectory(components/bus)
add_subdirectory(components/cpu6502)
add_subdirectory(components/cpu65816)
add_subdirectory(components/devices)
add_subdirectory(components/machine)
add_subdirectory(components/debug)
add_subdirectory(components/session)
if(NOT EMSCRIPTEN)
    add_subdirectory(components/capi) # the C API, the Mac app's way in (apps/mac)
endif()
if(EMU_BUILD_TESTS)
    add_subdirectory(components/test_api) # the suites' durations; natively ooe::test_api and its package (B-5)
endif()
if(EMSCRIPTEN)
    add_subdirectory(apps/web) # the WebUI's core, in WebAssembly (cmake --preset web)
else()
    add_subdirectory(apps/emu)
    add_subdirectory(apps/sidcheck)
    if(EMU_BUILD_TESTS)
        add_subdirectory(apps/trace_probe) # phase B's safety net (B-3 only)
    endif()
endif()

if(EMU_BUILD_TESTS)
    add_subdirectory(test/host)
endif()
