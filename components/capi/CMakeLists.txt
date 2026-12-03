# The C API (ooe_c.h): a Session behind plain C calls, the Mac app's only way into the core (apps/mac). Built
# on Linux too, so test_capi holds it in the Linux gate, and the Mac's Swift package compiles the same sources.
#
# One a variant (cmake/variants.cmake): ooe_capi on the plain set, which the app's build matches, and
# ooe_capi_testhooks on the testhooks set, for test_capi, whose harness links that set as every suite does.
# Never for the web, which has its own bindings (apps/web).

foreach(v ${EMU_VARIANTS})
    emu_variant_target(t ooe_capi ${v})
    emu_variant_target(session emu_session ${v})
    add_library(${t} STATIC ooe_c.cpp)
    target_include_directories(${t} PUBLIC include)
    target_link_libraries(${t} PRIVATE ${session} emu_debug65816 emu_log) # emu_debug65816: the 65816's disassembler (0.3.0)
    emu_house_flags(${t})
endforeach()

# What the plain ooe_capi is built from, for tools/check_mac_sources.py (the Mac's Package.swift must compile
# the same): each core library's folder, sources and links, read at configure time. The tool walks the links
# from ooe_capi and refuses one that isn't listed here, so a new dependency can't slip past it.
set(capi_libraries ooe_capi emu_session emu_machine emu_devices emu_minimp3 emu_debug emu_debug65816 emu_cpu6502
    emu_cpu65816 emu_bus emu_timebase emu_log)
set(capi_lines "")
foreach(t ${capi_libraries})
    get_target_property(type ${t} TYPE)
    get_target_property(dir ${t} SOURCE_DIR)
    set(sources "")
    set(links "")
    if(NOT type STREQUAL "INTERFACE_LIBRARY")
        get_target_property(sources ${t} SOURCES)
        get_target_property(links ${t} LINK_LIBRARIES)
    else()
        get_target_property(links ${t} INTERFACE_LINK_LIBRARIES)
    endif()
    if(NOT sources)
        set(sources "")
    endif()
    if(NOT links)
        set(links "")
    endif()
    string(JOIN "," sources ${sources})
    string(JOIN "," links ${links})
    string(APPEND capi_lines "${t}\t${dir}\t${sources}\t${links}\n")
endforeach()
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/capi/capi_sources.tsv" CONTENT "${capi_lines}" @ONLY)
