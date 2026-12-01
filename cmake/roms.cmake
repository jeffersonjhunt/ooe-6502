# The OO-1 kit: the ROM BIOS and the machine definition as oo-1 built them, committed and frozen in
# oo1/<version>/ with a MANIFEST of their sha256s (tools/check_kit.py). Nothing here builds them, so no cc65
# is needed: the tests and apps/web, which embeds the BIOS, take them from EMU_OO1_KIT.
#
#   EMU_OO1_KIT       the kit's folder (oo1/1.0): bios.rom, bios.rom.lbl, bios-even.rom, bios-odd.rom,
#                     backplane.machine, diskdefs, ooldr.lbl
#   EMU_BIOS_DIR      bios.rom and its files, copied from the kit into the build tree (configure time, and again
#                     whenever one changes): test_bios_diag writes its ROM variants beside EMU_BIOS_ROM, and those
#                     belong in the build, never in the kit
#   EMU_MACHINES_DIR  one folder in the build tree with every machine: machines/*.machine and the kit's
#                     backplane.machine (copied at configure time, again whenever one changes)

find_package(Python3 COMPONENTS Interpreter)

set(EMU_OO1_KIT "${PROJECT_SOURCE_DIR}/oo1/1.0" CACHE PATH "The OO-1 kit: bios.rom and its files, backplane.machine")
foreach(f bios.rom bios.rom.lbl bios-even.rom bios-odd.rom backplane.machine)
    if(NOT EXISTS "${EMU_OO1_KIT}/${f}")
        message(FATAL_ERROR "emu: ${EMU_OO1_KIT}/${f} is not there: EMU_OO1_KIT names the OO-1 kit (oo1/1.0)")
    endif()
endforeach()
set(EMU_BIOS_DIR "${PROJECT_BINARY_DIR}/roms/bios")
foreach(f bios.rom bios.rom.lbl bios-even.rom bios-odd.rom)
    configure_file("${EMU_OO1_KIT}/${f}" "${EMU_BIOS_DIR}/${f}" COPYONLY)
endforeach()

set(EMU_MACHINES_DIR "${PROJECT_BINARY_DIR}/machines")
file(GLOB emu_machines "${PROJECT_SOURCE_DIR}/machines/*.machine")
foreach(m ${emu_machines} "${EMU_OO1_KIT}/backplane.machine")
    get_filename_component(name "${m}" NAME)
    configure_file("${m}" "${EMU_MACHINES_DIR}/${name}" COPYONLY)
endforeach()
