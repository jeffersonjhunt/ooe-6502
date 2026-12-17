add_library(emu_debug STATIC bus_trace.cpp cycle_profiler.cpp debugger.cpp disasm.cpp symbols.cpp)
target_include_directories(emu_debug PUBLIC include)
target_link_libraries(emu_debug PUBLIC emu_cpu6502 emu_bus PRIVATE emu_log)
emu_house_flags(emu_debug)

# The 65816's disassembler, register view and debugger: a library of its own, so that emu_debug (and the test API's
# package, which exports it) needs no 65816.
add_library(emu_debug65816 STATIC debugger816.cpp disasm65816.cpp)
target_link_libraries(emu_debug65816 PUBLIC emu_debug emu_cpu65816 emu_bus PRIVATE emu_log)
emu_house_flags(emu_debug65816)
