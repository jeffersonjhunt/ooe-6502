# The master tick and its clock domains (phase B): header-only. The machine's loader builds its clock lines'
# domains from it (B-2b); the devices take their time from it in B-3.
add_library(emu_timebase INTERFACE)
target_include_directories(emu_timebase INTERFACE include)
