# Phase B's trace probe (main.cpp): a developer's tool for B-3, built with the tests, never shipped or for the web.
add_executable(trace_probe main.cpp)
target_link_libraries(trace_probe PRIVATE emu_session)
target_compile_definitions(trace_probe PRIVATE
    EMU_MACHINE_DIR="${EMU_MACHINES_DIR}"
    EMU_BIOS_ROM="${EMU_BIOS_DIR}/bios.rom"
    EMU_SD_DIR="${PROJECT_SOURCE_DIR}/test/host/sd")
emu_house_flags(trace_probe)
