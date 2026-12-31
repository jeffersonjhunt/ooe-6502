// swift-tools-version: 6.0
//
// The emulator's core for the Mac app (apps/mac), built by Swift Package Manager: the same C++ sources CMake
// builds for components/capi's ooe_capi and the libraries it links, the plain variant (cmake/variants.cmake),
// with the C API (ooe_c.h) as the only thing Swift sees. It lives at the top of the repository because a
// package's targets can't reach outside its folder, and the core is in components/.
//
//   OOECoreConfig  apps/mac/Core: CMake's generated files, copied (emu_build_config.h, apple1_machine.inc,
//                  ooap_firmware.inc and the plain variant's layout symbol)
//   OOEMiniMP3     the sound card's MP3 codec, with the flags CMake gives it
//   OOECore        the core and the C API; its public header is ooe_c.h
//   OOEKit         Swift over the C API: Machine (apps/mac/Kit)
//   OOEKitTests    Swift Testing tests of the bridge (apps/mac/Tests)
//
// tools/check_mac_sources.py (test_mac_sources, in the Linux gate) holds `cxxSources` to CMake's list and the
// copies in apps/mac/Core to the build's own generated files, so a source added to a CMakeLists.txt, or a
// change to machines/apple1.machine, fails on Linux before the Mac sees it.

import PackageDescription

/// Every C++ source of the core, by its path in the repository: exactly CMake's for ooe_capi and the libraries
/// it links (tools/check_mac_sources.py).
let cxxSources = [
    "apps/mac/Core/emu_layout_guard.cpp",
    "components/bus/decoder.cpp",
    "components/bus/decoder_long.cpp",
    "components/capi/ooe_c.cpp",
    "components/cpu6502/cpu6502.cpp",
    "components/cpu65816/cpu65816.cpp",
    "components/cpu65816/cpu65816_resumable.cpp",
    "components/cpu65816/cpu_pair.cpp",
    "components/debug/bus_trace.cpp",
    "components/debug/cycle_profiler.cpp",
    "components/debug/debugger.cpp",
    "components/debug/debugger816.cpp",
    "components/debug/disasm.cpp",
    "components/debug/disasm65816.cpp",
    "components/debug/symbols.cpp",
    "components/devices/acia6551.cpp",
    "components/devices/apple_io.cpp",
    "components/devices/atecc608.cpp",
    "components/devices/backplane_bridge.cpp",
    "components/devices/console_card.cpp",
    "components/devices/disk2_card.cpp",
    "components/devices/disk_image.cpp",
    "components/devices/dma_controller.cpp",
    "components/devices/dma_controller5.cpp",
    "components/devices/dp_card.cpp",
    "components/devices/dp_sound.cpp",
    "components/devices/dp_video.cpp",
    "components/devices/ds3231.cpp",
    "components/devices/es5503.cpp",
    "components/devices/fat_volume.cpp",
    "components/devices/flash.cpp",
    "components/devices/hd44780.cpp",
    "components/devices/joystick_ports.cpp",
    "components/devices/memory_devices.cpp",
    "components/devices/minimp3.cpp",
    "components/devices/oo2_bridge.cpp",
    "components/devices/ooap.cpp",
    "components/devices/ooap_builtin.cpp",
    "components/devices/ooap_direct.cpp",
    "components/devices/ooap_engine.cpp",
    "components/devices/ooap_jobs.cpp",
    "components/devices/ooap_lanes.cpp",
    "components/devices/ooap_math.cpp",
    "components/devices/ooap_text.cpp",
    "components/devices/ooap_trans.cpp",
    "components/devices/pia6821.cpp",
    "components/devices/ps2_keyboard.cpp",
    "components/devices/sd_card.cpp",
    "components/devices/sd_media.cpp",
    "components/devices/serial_card.cpp",
    "components/devices/sid.cpp",
    "components/devices/sid_file.cpp",
    "components/devices/sid_plan.cpp",
    "components/devices/sound_card.cpp",
    "components/devices/sound_card3.cpp",
    "components/devices/sound_dsp.cpp",
    "components/devices/sound_engine.cpp",
    "components/devices/sound_fw.cpp",
    "components/devices/sound_fw_dp.cpp",
    "components/devices/sound_mod.cpp",
    "components/devices/tl16c552a.cpp",
    "components/devices/usb_card.cpp",
    "components/devices/via6522.cpp",
    "components/devices/video_card.cpp",
    "components/devices/video_raster.cpp",
    "components/emu_log/emu_log.cpp",
    "components/machine/apple1.cpp",
    "components/machine/builtin_devices.cpp",
    "components/machine/console.cpp",
    "components/machine/device_registry.cpp",
    "components/machine/loader.cpp",
    "components/machine/machine.cpp",
    "components/session/session.cpp",
]

/// The sources under `folder`, relative to it.
func sources(in folder: String, only: Set<String>? = nil, except: Set<String> = []) -> [String] {
    cxxSources.filter { $0.hasPrefix(folder + "/") }
        .map { String($0.dropFirst(folder.count + 1)) }
        .filter { (only?.contains($0) ?? true) && !except.contains($0) }
}

let minimp3 = "devices/minimp3.cpp"

/// The core's headers, from components/ (CMake's include folders), and the generated ones.
let coreHeaders: [CXXSetting] = [
    "bus/include", "capi/include", "cpu6502/include", "cpu65816/include", "debug/include", "devices/include", "emu_log/include",
    "machine/include", "session/include", "timebase/include", "../third_party/minimp3",
].map { .headerSearchPath($0) }

let package = Package(
    name: "ooe-6502",
    platforms: [.macOS(.v14)],
    products: [
        .library(name: "OOEKit", targets: ["OOEKit"]),
    ],
    targets: [
        .target(
            name: "OOECoreConfig",
            path: "apps/mac/Core",
            sources: sources(in: "apps/mac/Core"),
            publicHeadersPath: "gen" // on the core's include path through the dependency
        ),
        .target(
            name: "OOEMiniMP3",
            path: "components/devices",
            sources: [String(minimp3.dropFirst("devices/".count))],
            cxxSettings: [
                .headerSearchPath("../../third_party/minimp3"),
                // CMake's: its scratch on the stack read past the data in bad frames, so zero, not stale
                .unsafeFlags(["-ftrivial-auto-var-init=zero", "-ffp-contract=off"]),
                .unsafeFlags(["-O2"], .when(configuration: .debug)),
            ]
        ),
        .target(
            name: "OOECore",
            dependencies: ["OOECoreConfig", "OOEMiniMP3"],
            path: "components",
            sources: sources(in: "components", except: [minimp3]),
            publicHeadersPath: "capi/include",
            // The sound's floats the same as on Linux and in the browser: no fused multiply-adds (CMake gives the
            // sound's five files this; here it is the target's). And optimised in a debug build too: at -O0 the
            // core runs the OO-1 at a fraction of its 8 MHz, and it is the app, not the core, that is debugged.
            cxxSettings: coreHeaders + [
                .unsafeFlags(["-ffp-contract=off"]),
                .unsafeFlags(["-O2"], .when(configuration: .debug)),
            ]
        ),
        .target(
            name: "OOEKit",
            dependencies: ["OOECore"],
            path: "apps/mac/Kit"
        ),
        .testTarget(
            name: "OOEKitTests",
            dependencies: ["OOEKit"],
            path: "apps/mac/Tests/OOEKitTests"
        ),
    ],
    cxxLanguageStandard: .cxx20
)
