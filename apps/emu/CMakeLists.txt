add_executable(emulator main.cpp emulator.cpp headless.cpp terminal.cpp)
target_link_libraries(emulator PRIVATE emu_debug emu_debug65816 emu_cpu6502 emu_cpu65816 emu_machine emu_log)
emu_house_flags(emulator)
