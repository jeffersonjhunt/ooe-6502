add_library(emu_cpu65816 STATIC cpu65816.cpp cpu65816_resumable.cpp cpu_pair.cpp) # cpu_pair: the dual-816 card's two cores
target_include_directories(emu_cpu65816 PUBLIC include)
target_link_libraries(emu_cpu65816 PUBLIC emu_bus)
emu_house_flags(emu_cpu65816)
