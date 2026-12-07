# The WebUI's core in WebAssembly: Session (components/session) behind
# embind (bindings.cpp), as an ES module that runs in a browser or node, one
# per machine (docs/plans/oo2-web.md, "How the machine is chosen"):
#
#   oo1.mjs + oo1.wasm, createOO1: the OO-1
#   oo2.mjs + oo2.wasm, createOO2: the OO-2
#
# Built with the `web` preset, in the emsdk image (Dockerfile, tools/web_build.sh).
# Both link the same emu_session, so the second costs a link, not a compile.
#
# Each embeds its machine's kit in the module's file system, so it boots with no fetches:
#
# - the OO-1's, from the OO-1 kit (cmake/roms.cmake, EMU_OO1_KIT): /machines/backplane.machine, /roms/bios.rom
#   and /roms/bios.rom.lbl;
# - the OO-2's, from EMU_OO2_KIT below: /machines/oo-2.machine, /roms/bios.rom and /roms/bios.rom.lbl.

# The OO-2's kit the page embeds. Set here, not in cmake/roms.cmake: only the web build reads it.
set(EMU_OO2_KIT "${PROJECT_SOURCE_DIR}/oo2/0.12" CACHE PATH "The OO-2 kit the web build embeds: oo-2.machine, bios.rom")
foreach(f oo-2.machine bios.rom bios.rom.lbl)
    if(NOT EXISTS "${EMU_OO2_KIT}/${f}")
        message(FATAL_ERROR "emu: ${EMU_OO2_KIT}/${f} is not there: EMU_OO2_KIT names the OO-2 kit (oo2/0.12)")
    endif()
endforeach()

# One machine's module: `name`.mjs and .wasm, its factory `factory`, and the files embedded, each "source@path".
# Each target's libraries are named beside it, below (tools/test_map.py reads oo1's for the web build's closure).
function(oo_web_target name factory)
    add_executable(${name} bindings.cpp)
    set_target_properties(${name} PROPERTIES SUFFIX ".mjs")
    emu_house_flags(${name})
    set(embeds "")
    set(sources "")
    foreach(e ${ARGN})
        list(APPEND embeds "--embed-file=${e}")
        string(REGEX REPLACE "@.*$" "" src "${e}")
        list(APPEND sources "${src}")
    endforeach()
    target_link_options(${name} PRIVATE
            -lembind
            -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=${factory}
            -sENVIRONMENT=web,node
            -sALLOW_MEMORY_GROWTH=1
            -sEMBIND_STD_STRING_IS_UTF8=0
            -sEXPORTED_RUNTIME_METHODS=FS
            ${embeds})
    # Relink when an embedded file changes.
    set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS ${sources})
endfunction()

oo_web_target(oo1 createOO1
        "${EMU_OO1_KIT}/backplane.machine@/machines/backplane.machine"
        "${EMU_BIOS_DIR}/bios.rom@/roms/bios.rom"
        "${EMU_BIOS_DIR}/bios.rom.lbl@/roms/bios.rom.lbl")
target_link_libraries(oo1 PRIVATE emu_session emu_log)

oo_web_target(oo2 createOO2
        "${EMU_OO2_KIT}/oo-2.machine@/machines/oo-2.machine"
        "${EMU_OO2_KIT}/bios.rom@/roms/bios.rom"
        "${EMU_OO2_KIT}/bios.rom.lbl@/roms/bios.rom.lbl")
target_link_libraries(oo2 PRIVATE emu_session emu_log)

if(EMU_BUILD_TESTS)
    add_test(NAME web_boot
             COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} "${CMAKE_CURRENT_LIST_DIR}/test/boot.mjs" $<TARGET_FILE:oo1>)
    set_tests_properties(web_boot PROPERTIES TIMEOUT 120)
    add_test(NAME web_boot_oo2
             COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} "${CMAKE_CURRENT_LIST_DIR}/test/boot-oo2.mjs" $<TARGET_FILE:oo2>)
    set_tests_properties(web_boot_oo2 PROPERTIES TIMEOUT 120)
endif()
