set(EMU_DEVICES_SOURCES acia6551.cpp apple_io.cpp atecc608.cpp backplane_bridge.cpp console_card.cpp ds3231.cpp disk2_card.cpp es5503.cpp disk_image.cpp fat_volume.cpp dma_controller.cpp dma_controller5.cpp dp_card.cpp dp_video.cpp dp_sound.cpp flash.cpp hd44780.cpp joystick_ports.cpp memory_devices.cpp oo2_bridge.cpp ooap.cpp ooap_builtin.cpp ooap_direct.cpp ooap_engine.cpp ooap_jobs.cpp ooap_lanes.cpp ooap_math.cpp ooap_text.cpp ooap_trans.cpp pia6821.cpp ps2_keyboard.cpp serial_card.cpp sid.cpp sid_file.cpp sid_plan.cpp sd_card.cpp sd_media.cpp sound_card.cpp sound_card3.cpp sound_dsp.cpp sound_engine.cpp sound_fw.cpp sound_fw_dp.cpp sound_mod.cpp tl16c552a.cpp usb_card.cpp via6522.cpp video_card.cpp video_raster.cpp)
# The OO-AP's bank 0 (ooap.cpp, Ooap::firmware_image()): the vendored ap.mc, compiled in as the card's firmware is
# in its flash, so a machine file names no path for it. Read here and re-configured when it changes, the vendored
# file the one source (as components/machine does machines/apple1.machine); the Mac's copy is apps/mac/Core/gen's.
set(OOAP_FIRMWARE_FILE "${PROJECT_SOURCE_DIR}/ooap/0.7/ap.mc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OOAP_FIRMWARE_FILE}")
file(READ "${OOAP_FIRMWARE_FILE}" OOAP_FIRMWARE_HEX HEX)
string(LENGTH "${OOAP_FIRMWARE_HEX}" OOAP_FIRMWARE_DIGITS)
math(EXPR OOAP_FIRMWARE_LAST "${OOAP_FIRMWARE_DIGITS} - 1")
set(OOAP_FIRMWARE_BYTES "")
foreach(at RANGE 0 ${OOAP_FIRMWARE_LAST} 32) # 16 bytes a line
    string(SUBSTRING "${OOAP_FIRMWARE_HEX}" ${at} 32 line)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," line "${line}")
    string(APPEND OOAP_FIRMWARE_BYTES "${line}\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/gen/ooap_firmware.inc"
     CONTENT "// ooap/0.7/ap.mc, made by components/devices/CMakeLists.txt: don't edit it\n${OOAP_FIRMWARE_BYTES}" @ONLY)

# Built once a variant (cmake/variants.cmake): emu_devices, plain, and with the tests emu_devices_testhooks, whose
# test-only fault hooks (hw/diag.md, answer 8: SoundCard::set_ram_fault, D2; the flash's) its generated
# emu_build_config.h turns on. Never in the WebUI's build (Emscripten builds its own tests, which don't use them)
# nor in a build without tests.
foreach(v ${EMU_VARIANTS})
    emu_variant_target(t emu_devices ${v})
    add_library(${t} STATIC ${EMU_DEVICES_SOURCES} "${EMU_VARIANT_GUARD_${v}}")
    target_include_directories(${t} PUBLIC include "${EMU_VARIANT_INCLUDE_${v}}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/gen")
    target_link_libraries(${t} PUBLIC emu_bus emu_cpu6502 PRIVATE emu_log emu_minimp3)
    emu_house_flags(${t})
endforeach()
# The sound's floats the same on every target: no fused multiply-adds, which g++ makes on aarch64 at -O2 and
# clang within expressions, and WebAssembly and -O0 never do (so the native and WebAssembly builds make the same bits). That
# holds given the same libm (std::pow, std::sin, std::exp): glibc and Emscripten's agree today; another may not.
# sound_dsp.cpp (the EQ and the vis page) uses no libm but floor, fabs and ldexp, which are exact.
set_source_files_properties(sid.cpp sound_card.cpp sound_card3.cpp sound_dsp.cpp sound_engine.cpp sound_fw.cpp sound_fw_dp.cpp sound_mod.cpp dp_sound.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")

# minimp3 (third_party/minimp3, CC0), the sound card's MP3 codec: built as it comes, with the house flags but
# not -Wconversion, whose int-to-byte narrowings in its own code are its authors' to answer for. Clang's
# -Wshorten-64-to-32 is on for it explicitly (WebAssembly's build): it has none of those.
add_library(emu_minimp3 STATIC minimp3.cpp)
target_include_directories(emu_minimp3 PUBLIC ${PROJECT_SOURCE_DIR}/third_party/minimp3)
target_compile_options(emu_minimp3 PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Werror -ffp-contract=off
        -ftrivial-auto-var-init=zero) # its scratch on the stack read past the data in bad frames: zero, not stale
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(emu_minimp3 PRIVATE -Wshorten-64-to-32)
endif()
