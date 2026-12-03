add_library(emu_cpu65816 STATIC cpu65816.cpp)
target_include_directories(emu_cpu65816 PUBLIC include)
target_link_libraries(emu_cpu65816 PUBLIC emu_bus)
emu_house_flags(emu_cpu65816)
