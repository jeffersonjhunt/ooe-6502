# The WebUI's core: a machine run a budget of cycles at a time (session.h).
# No terminal, clock or Emscripten code, so it builds and tests on the host.
# One a variant (cmake/variants.cmake): emu_session on the plain set, emu_session_testhooks on the testhooks set.
foreach(v ${EMU_VARIANTS})
    emu_variant_target(t emu_session ${v})
    emu_variant_target(machine emu_machine ${v})
    emu_variant_target(devices emu_devices ${v})
    add_library(${t} STATIC session.cpp)
    target_include_directories(${t} PUBLIC include)
    target_link_libraries(${t} PUBLIC ${machine} ${devices} emu_debug emu_debug65816 emu_cpu6502 emu_cpu65816 PRIVATE emu_log)
    emu_house_flags(${t})
endforeach()
