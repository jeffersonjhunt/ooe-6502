# The test API (phase B, B-5): ooe/test_time.h, the suites' durations (header-only, for every build with tests,
# the web preset's too), and natively ooe::test_api, a Rig on the libraries' testhooks variant
# (cmake/variants.cmake), with a package for consumers outside the tree:
#
#   find_package(ooe-6502 REQUIRED COMPONENTS test_api)   with ooe-6502_DIR (or CMAKE_PREFIX_PATH) the build tree;
#   target_link_libraries(t PRIVATE ooe::test_api)        ooe-6502Config.cmake, ooe-6502Targets.cmake
#
#   PKG_CONFIG_PATH=<build>/pkgconfig pkg-config --cflags --libs ooe-test-api     (a Make consumer, OO-Amp)
#
# Both name the *_testhooks libraries and the generated emu_build_config.h's folder, so no consumer passes
# -DEMU_FAULT_HOOKS or lists the libraries by hand. Both are the build tree's: nothing is installed.

add_library(emu_test_time INTERFACE)
target_include_directories(emu_test_time INTERFACE include)

if(EMSCRIPTEN)
    return()
endif()

# The API's version: reported (version(), the package's OOE_TEST_API_VERSION, the .pc's Version), never checked.
set(EMU_TEST_API_VERSION_MAJOR 0)
set(EMU_TEST_API_VERSION_MINOR 16)
set(EMU_TEST_API_VERSION_PATCH 0)
set(EMU_TEST_API_VERSION "${EMU_TEST_API_VERSION_MAJOR}.${EMU_TEST_API_VERSION_MINOR}.${EMU_TEST_API_VERSION_PATCH}")

add_library(emu_test_api STATIC test_api.cpp)
target_compile_definitions(emu_test_api PRIVATE OOE_TEST_API_MAJOR=${EMU_TEST_API_VERSION_MAJOR}
        OOE_TEST_API_MINOR=${EMU_TEST_API_VERSION_MINOR} OOE_TEST_API_PATCH=${EMU_TEST_API_VERSION_PATCH})
target_include_directories(emu_test_api PUBLIC include)
target_link_libraries(emu_test_api PUBLIC emu_test_time emu_session_testhooks emu_machine_testhooks
        emu_devices_testhooks emu_debug emu_cpu6502 emu_cpu65816 emu_bus PRIVATE emu_log)
emu_house_flags(emu_test_api)
set_target_properties(emu_test_api PROPERTIES EXPORT_NAME test_api)
# A consumer of a sanitizer or coverage build links the runtime the libraries were built for.
set(emu_consumer_flags)
if(EMU_SANITIZE AND NOT MSVC)
    list(APPEND emu_consumer_flags -fsanitize=address,undefined)
endif()
if(EMU_COVERAGE)
    list(APPEND emu_consumer_flags --coverage)
endif()
if(emu_consumer_flags)
    target_compile_options(emu_test_api INTERFACE ${emu_consumer_flags})
    target_link_options(emu_test_api INTERFACE ${emu_consumer_flags})
endif()

# --- the CMake package (the build tree's) ----------------------------------------------------------------
export(TARGETS emu_test_api emu_test_time emu_session_testhooks emu_machine_testhooks emu_devices_testhooks
               emu_minimp3 emu_debug65816 emu_debug emu_cpu6502 emu_cpu65816 emu_bus emu_timebase emu_log
       NAMESPACE ooe:: FILE "${PROJECT_BINARY_DIR}/ooe-6502Targets.cmake")
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/ooe-6502Config.cmake" CONTENT [[# ooe-6502's build tree as a package (components/test_api/CMakeLists.txt). Components: test_api (ooe::test_api).
foreach(_ooe_c ${ooe-6502_FIND_COMPONENTS})
    if(_ooe_c STREQUAL "test_api")
        set(ooe-6502_test_api_FOUND TRUE)
    else()
        set(ooe-6502_${_ooe_c}_FOUND FALSE)
        if(ooe-6502_FIND_REQUIRED_${_ooe_c})
            set(ooe-6502_FOUND FALSE)
            set(ooe-6502_NOT_FOUND_MESSAGE "ooe-6502 has no component ${_ooe_c} (it has test_api)")
        endif()
    endif()
endforeach()
if(NOT DEFINED ooe-6502_FOUND OR ooe-6502_FOUND)
    if(NOT TARGET ooe::test_api)
        include("${CMAKE_CURRENT_LIST_DIR}/ooe-6502Targets.cmake")
    endif()
    set(OOE_6502_KIT "@EMU_OO1_KIT@") # the OO-1 kit this tree was built with
    set(OOE_TEST_API_VERSION "@EMU_TEST_API_VERSION@") # reported, never checked
endif()
]] @ONLY)

# --- the pkg-config file ----------------------------------------------------------------------------------
set(emu_pc_libs)
foreach(t emu_test_api emu_session_testhooks emu_machine_testhooks emu_devices_testhooks emu_debug65816 emu_debug
          emu_cpu6502 emu_cpu65816 emu_bus emu_minimp3 emu_log) # each before what it needs (the session's breakpoints:
          # emu_debug65816, ooe-6502 issue 127)
    get_target_property(dir ${t} BINARY_DIR) # a single-config build's: the presets' (Makefiles, Ninja)
    file(RELATIVE_PATH dir "${PROJECT_BINARY_DIR}" "${dir}")
    string(APPEND emu_pc_libs " \${builddir}/${dir}/$<TARGET_FILE_NAME:${t}>")
endforeach()
# C++17: the consumers' (oodos, oobasic), whose builds take these flags; the headers they reach stay C++17.
set(emu_pc_cflags "-std=c++17 -I\${srcdir}/components/test_api/include")
foreach(c session machine devices debug cpu6502 cpu65816 bus timebase emu_log)
    string(APPEND emu_pc_cflags " -I\${srcdir}/components/${c}/include")
endforeach()
string(APPEND emu_pc_cflags " -I\${builddir}/variants/testhooks/include") # emu_build_config.h: EMU_FAULT_HOOKS
string(JOIN " " emu_pc_extra ${emu_consumer_flags})
file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/pkgconfig/ooe-test-api.pc" CONTENT "# ooe-6502's test API, from its build tree (components/test_api/CMakeLists.txt): the testhooks libraries.
srcdir=${PROJECT_SOURCE_DIR}
builddir=${PROJECT_BINARY_DIR}
kit=${EMU_OO1_KIT}

Name: ooe-test-api
Description: ooe-6502's test API (ooe/test_api.h) on the testhooks libraries
Version: ${EMU_TEST_API_VERSION}
Cflags: ${emu_pc_cflags} ${emu_pc_extra}
Libs:${emu_pc_libs} ${emu_pc_extra}
")
