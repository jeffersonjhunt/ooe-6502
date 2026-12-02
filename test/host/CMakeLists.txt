# Host tests, built by the top-level project (EMU_BUILD_TESTS, on in the
# `dev` preset):
#
#   python3 tools/fetch_fixtures.py        # optional: Dormann + Harte fixtures
#   cmake --preset dev && cmake --build --preset dev && ctest --preset dev
#
# Since Phase 2 the code under test gets the same flags as the tests: the
# full warning set, -Werror, and in `dev` ASan/UBSan. Phase 0's split, with
# the core exempt and its headers marked SYSTEM, is gone along with
# easylogging++ (whose CHECK macros used to shadow harness.h's).
#
# Suites with fixtures exit 77 when those are absent, which CTest reports as
# Skipped rather than Passed.

set(EMU_FIXTURE_DIR "${CMAKE_CURRENT_LIST_DIR}/fixtures")

function(emu_add_test_exe name)
    add_executable(${name} "${name}.cpp")
    emu_house_flags(${name})
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    target_compile_definitions(${name} PRIVATE EMU_FIXTURE_DIR="${EMU_FIXTURE_DIR}")
    target_link_libraries(${name} PRIVATE emu_session emu_debug emu_cpu6502 emu_machine emu_devices emu_bus emu_log)
endfunction()

# A suite's CTest entries: EMU_RUNS_<suite>, those that run its cases (the suite's own name, or its parts
# when split), and EMU_ENTRIES_<suite>, those and the split's check. The labels (below, "Labels") go on
# every entry of a suite.
function(emu_entry suite test)
    set_property(GLOBAL APPEND PROPERTY EMU_RUNS_${suite} ${test})
    set_property(GLOBAL APPEND PROPERTY EMU_ENTRIES_${suite} ${test})
endfunction()

# set_tests_properties on the entries that run a suite's cases, split or not.
function(emu_suite_properties suite)
    get_property(runs GLOBAL PROPERTY EMU_RUNS_${suite})
    if(NOT runs)
        message(FATAL_ERROR "emu: emu_suite_properties(${suite}): no such suite")
    endif()
    set_tests_properties(${runs} PROPERTIES ${ARGN})
endfunction()

# A long suite is split (hw/testing.md, item 6) by set(EMU_SPLIT_<name> N) before its emu_add_test: one
# binary, N CTest entries <name>_1ofN ... <name>_NofN, each taking every Nth case (OOE_TEST_SHARD=K/N,
# harness.h), and <name>_cases, check_split.py holding the entries to every case of the binary's. And
# set(EMU_SPLIT_ALONE_<name> case...) gives each of those cases an entry of its own, <name>_<case>
# (OOE_TEST_CASES), the N shares taking the rest (OOE_TEST_EXCEPT): for a case far longer than the others.
# And set(EMU_SLOW_<name> case...) with set(EMU_SLOW_SPLIT_<name> M) and set(EMU_SLOW_LABEL_<name> label)
# puts those cases in M entries of their own, <name>_slow_KofM (OOE_TEST_CASES and OOE_TEST_SHARD), the N
# shares taking the rest: the slow share (hw/testing.md, item 8). Those entries carry only their own label,
# not the suite's, so a path that chooses the suite's labels doesn't choose them; a rule naming the suite
# (test_NAME, or self) or the slow label does, and every whole-suite tier (quick, full) runs them.
# Every entry sets all four selection variables (empty is unset), so one exported by hand changes nothing.
set(EMU_TEST_ENV_CLEAR "OOE_TEST_LIST=" "OOE_TEST_SHARD=" "OOE_TEST_CASES=" "OOE_TEST_EXCEPT=")
function(emu_add_test name)
    emu_add_test_exe(${name})
    if(DEFINED EMU_SPLIT_${name})
        set(n ${EMU_SPLIT_${name}})
        set(alone ${EMU_SPLIT_ALONE_${name}})
        set(slow ${EMU_SLOW_${name}})
        string(JOIN "," except ${alone} ${slow})
        foreach(k RANGE 1 ${n})
            add_test(NAME ${name}_${k}of${n} COMMAND ${name} WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
            set_tests_properties(${name}_${k}of${n} PROPERTIES
                    ENVIRONMENT "OOE_TEST_LIST=;OOE_TEST_CASES=;OOE_TEST_EXCEPT=${except};OOE_TEST_SHARD=${k}/${n}"
                    SKIP_RETURN_CODE 77 TIMEOUT 120)
            emu_entry(${name} ${name}_${k}of${n})
        endforeach()
        foreach(c ${alone})
            add_test(NAME ${name}_${c} COMMAND ${name} WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
            set_tests_properties(${name}_${c} PROPERTIES
                    ENVIRONMENT "OOE_TEST_LIST=;OOE_TEST_SHARD=;OOE_TEST_EXCEPT=;OOE_TEST_CASES=${c}"
                    SKIP_RETURN_CODE 77 TIMEOUT 120)
            emu_entry(${name} ${name}_${c})
        endforeach()
        if(slow)
            if(NOT DEFINED EMU_SLOW_SPLIT_${name} OR NOT DEFINED EMU_SLOW_LABEL_${name})
                message(FATAL_ERROR "emu: EMU_SLOW_${name} wants EMU_SLOW_SPLIT_${name} and EMU_SLOW_LABEL_${name}")
            endif()
            set(m ${EMU_SLOW_SPLIT_${name}})
            string(JOIN "," only ${slow})
            foreach(k RANGE 1 ${m})
                add_test(NAME ${name}_slow_${k}of${m} COMMAND ${name} WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
                set_tests_properties(${name}_slow_${k}of${m} PROPERTIES
                        ENVIRONMENT "OOE_TEST_LIST=;OOE_TEST_EXCEPT=;OOE_TEST_CASES=${only};OOE_TEST_SHARD=${k}/${m}"
                        SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS "${EMU_SLOW_LABEL_${name}}")
                # It runs the suite's cases (emu_suite_properties reaches it), but takes none of its labels.
                set_property(GLOBAL APPEND PROPERTY EMU_RUNS_${name} ${name}_slow_${k}of${m})
                set_property(GLOBAL APPEND PROPERTY EMU_SLOW_ENTRIES ${name}_slow_${k}of${m})
            endforeach()
        endif()
        add_test(NAME ${name}_cases
                 COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_LIST_DIR}/check_split.py"
                         "${CMAKE_BINARY_DIR}" $<TARGET_FILE:${name}>)
        set_tests_properties(${name}_cases PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        set_property(GLOBAL APPEND PROPERTY EMU_ENTRIES_${name} ${name}_cases)
    else()
        add_test(NAME ${name} COMMAND ${name} WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "${EMU_TEST_ENV_CLEAR}"
                SKIP_RETURN_CODE 77 TIMEOUT 120) # a hang fails, not stalls
        emu_entry(${name} ${name})
    endif()
endfunction()

# --- WebAssembly (the `web` preset) -----------------------------------------
#
# The same core compiled by Emscripten and run under node (the toolchain's
# CMAKE_CROSSCOMPILING_EMULATOR), reading the build tree through NODERAWFS:
# the suites that need no fixture download, Python or subprocess, so both
# sides of the native/WASM fork run the same tests. Then apps/web's own.

if(EMSCRIPTEN)
    foreach(name test_cpu_smoke test_pia test_via test_acia test_decoder test_machine test_loader test_debugger
                 test_backplane test_flash test_dma test_console_card test_video_rev2 test_usb test_sound test_es5503 test_sound_fw test_sound_device test_sound_stream3 test_sound_dsp test_sound_bank test_sound_music test_sid test_sid_audio test_sid_file test_apple test_bios test_session
                 test_disk_image test_disk2 test_sd test_sd_fat test_bios_sd test_oodos_card test_ds3231 test_rtc test_joyports)
        emu_add_test(${name})
        # The tests put 64 KB buses on the stack; Emscripten's default stack is 64 KB in all.
        target_link_options(${name} PRIVATE -sNODERAWFS=1 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB)
    endforeach()
    target_compile_definitions(test_backplane PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    target_compile_definitions(test_machine PRIVATE
            EMU_CLOCK_PROOF="${PROJECT_SOURCE_DIR}/machines/clock-proof/clock-proof.machine")
    target_compile_definitions(test_video_rev2 PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    target_compile_definitions(test_rtc PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    target_compile_definitions(test_joyports PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    target_compile_definitions(test_sd_fat PRIVATE EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd")
    target_compile_definitions(test_bios_sd PRIVATE EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd")
    target_compile_definitions(test_oodos_card PRIVATE
            EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd"
            EMU_OODOS_DISKDEFS="${EMU_OO1_KIT}/diskdefs")
    foreach(name test_bios test_session test_sd test_bios_sd test_oodos_card)
        target_compile_definitions(${name} PRIVATE
                EMU_BIOS_ROM="${EMU_BIOS_DIR}/bios.rom"
                EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    endforeach()
    target_compile_definitions(test_bios PRIVATE
            EMU_BIOS_EVEN="${EMU_BIOS_DIR}/bios-even.rom" EMU_BIOS_ODD="${EMU_BIOS_DIR}/bios-odd.rom")
    target_compile_definitions(test_sound_stream3 PRIVATE EMU_MP3_DIR="${CMAKE_CURRENT_LIST_DIR}/mp3")
    target_link_libraries(test_sound_stream3 PRIVATE emu_minimp3)
    return()
endif()

find_package(Python3 COMPONENTS Interpreter) # the Python suites, and a split suite's check

# The long suites, split (hw/testing.md, item 6): over ~45 s alone in the fast build (2026-11-11).
# test_session under the sanitizers (dev, alone, 2026-11-11): 106 s of its 120, 50 of them one case's.
set(EMU_SPLIT_test_session 2)
set(EMU_SPLIT_ALONE_test_session the_speaker_and_the_sound_card_mix_into_the_same_stream)
# test_bios_sd with B5's flash update cases (dev, alone, 2026-11-16): 452 s, over its 300; each third ~150.
set(EMU_SPLIT_test_bios_sd 3)
# test_bios_diag with B7's revision 2 default (fast, alone, 2026-11-17): 923 s, over its 900; each half ~460.
# Its slow share (the owner, 2026-11-18; hw/testing.md, item 8): the cases of 13 s or more that each make a
# whole diagnostics run (37 timed one by one at main b0100305, 1,030 s in all, 904 of them these; 36 since the
# revision 1 bridge's went). Four whole runs stay in the two shares every gate runs: the golden quick run, the
# card stages on a good machine, bank 8's stuck bit, and block 0's stuck bit. The slow share runs when the diagnostics' own
# files change (tools/test-map.txt, label diagslow) and in quick and full.
set(EMU_SPLIT_test_bios_diag 2)
set(EMU_SLOW_SPLIT_test_bios_diag 4)
set(EMU_SLOW_LABEL_test_bios_diag diagslow)
set(EMU_SLOW_test_bios_diag
        c815_with_the_token_runs_a_programs_options_whatever_the_switches
        esc_at_the_end_is_the_monitor_and_return_boots_the_card
        d2_marks_every_block_it_finds_bad_not_only_the_first_eight
        a_card_that_never_comes_ready_fails_s1_and_skips_the_rest
        stage_10_s_checksum_catches_a_dropped_byte
        stage_10_s_checksum_catches_a_corrupted_byte
        stage_10_s_event_path_catches_a_dead_interrupt
        a_full_run_never_writes_the_sd_card
        an_sd_card_that_stays_busy_is_reset_and_given_no_command
        v4_to_v7_pass_through_e00000_and_an_aperture_fault_still_fails_v6
        a_pass_count_above_255_is_printed_whole
        a_loop_runs_two_passes_and_a_key_ends_it_after_the_second
        no_sound_card_skips_stage_10_and_no_dma_skips_stage_8_v7_s3_and_sd3
        break_during_d1_puts_back_every_card_and_the_boot_reaches_a_prompt
        a_dma_controller_at_a_future_revision_is_listed_and_never_driven
        on_a_bridge_at_a_future_revision_stage_7_skips_not_known_to_this_build
        the_wait_states_and_the_vias_ier_are_put_back
        a18_stuck_ram_b_answers_as_ram_a_and_w0_goes_to_ram_c
        a_block_stage_2_passed_over_is_never_w0s_spare
        stage_10_names_a_selftest_failure
        a9_stuck_on_ram_a_w0_goes_to_ram_b_and_the_run_ends
        a_block_answering_as_w0s_is_said_and_not_tested
        an_aliased_address_line_is_named
        the_via_is_put_back
        a_byte_of_flash_block_30_changed_fails_stage_1
        a_floating_bus_in_the_disk_iis_empty_slot_is_no_card
        a_reset_during_p3_leaves_the_breakpoint_off_and_the_boot_reaches_a_prompt
        a_cross_block_alias_is_two_blocks_as_one
        a_failed_block_answering_as_a_good_one_is_not_filled_over_it_by_d2
        an_aperture_fault_fails_v6_and_not_v4
        a_stuck_bit_under_dma_is_named_by_d2_as_stage_6_names_it
        a_stuck_bit_in_block_41_and_in_oodoss_block_62
        block_21_blanked_block_22_ends_the_run
        break_in_v6_with_win1h_on_0e_boots_with_w1_on_ram_block_1
        break_during_sd4s_read_leaves_no_channel_running_into_the_boot
        break_during_p3_leaves_the_breakpoint_off
        the_interactive_tests_with_switch_16_every_answer_given
        break_during_s10s_note_leaves_the_card_silent_at_the_boot
        a_floating_bus_where_ram_b_is_left_out_is_not_answering
        ram_b_left_out_is_not_answering
        nb10_fails_when_mss_isnt_restarted
        nb10_fails_when_msf_isnt_cleared
        nb9_fails_unlocked
        nb9_fails_a_constant_chip
        nb9_skips_without_a_chip
        nb9_fails_a_repeated_group
        nb12_fails_when_the_hole_ignores_ro)

emu_add_test(test_cpu_smoke)
emu_add_test_exe(test_dormann)
foreach(run "6502_functional_test 6502" "6502_functional_test w65c02s" "65C02_extended_opcodes_test w65c02s")
    separate_arguments(args UNIX_COMMAND "${run}")
    list(GET args 0 image)
    list(GET args 1 cpu)
    add_test(NAME test_dormann_${image}_${cpu} COMMAND test_dormann ${args})
    emu_entry(test_dormann test_dormann_${image}_${cpu})
    # ~30M instructions each; under ASan that is well past CTest's default.
    set_tests_properties(test_dormann_${image}_${cpu} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
endforeach()
# One runner, one CTest test per CPU model.
emu_add_test_exe(test_harte)
foreach(cpu 6502 wdc65c02)
    add_test(NAME test_harte_${cpu} COMMAND test_harte ${cpu})
    emu_entry(test_harte test_harte_${cpu})
    set_tests_properties(test_harte_${cpu} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
emu_add_test(test_pia)
emu_add_test(test_via)
emu_add_test(test_acia)
emu_add_test(test_tl16c552a) # the serial card's chip: its UARTs and parallel port (phase 2, step 5)
emu_add_test(test_serial_card) # the card: its block, INTSTAT, DMA streams, AUTOSTROBE, /WAIT
emu_add_test(test_lcd)
emu_add_test(test_decoder)
emu_add_test(test_machine)
# The clock proof (phase B, B-4): a machine built from its file alone, its ROM beside it.
target_compile_definitions(test_machine PRIVATE EMU_CLOCK_PROOF="${PROJECT_SOURCE_DIR}/machines/clock-proof/clock-proof.machine")
emu_add_test(test_loader)
emu_add_test(test_rom_boot)
emu_add_test(test_eater)
emu_add_test(test_disasm)
emu_add_test(test_debugger)
emu_add_test(test_backplane)
emu_add_test(test_flash) # the flash's two chips (step B5): commands, busy times, status
emu_add_test(test_ds3231)
emu_add_test(test_timebase) # the master tick and its clock domains (phase B, B-2a): header-only, emu_timebase
target_link_libraries(test_timebase PRIVATE emu_timebase)
emu_add_test(test_clock) # the one clock, the kit's clock lines: its figures, and each card that keeps real time (phase 2, step 6)
target_compile_definitions(test_clock PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}" EMU_BIOS_ROM="${EMU_BIOS_DIR}/bios.rom")
emu_add_test(test_rtc)
target_compile_definitions(test_rtc PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
emu_add_test(test_nb_timebase) # north bridge revision 3's timebase (hw/design.md, "The timebase"; tests B1-B9 in hw/testing.md)
emu_add_test(test_nb_random) # revision 3's random source: the ATECC608B model, its CRC (hw/design.md, "The random source")
target_compile_definitions(test_nb_random PRIVATE ATECC_CRC_PY="${PROJECT_SOURCE_DIR}/tools/atecc_crc.py")
emu_add_test(test_joyports)
target_compile_definitions(test_joyports PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
emu_add_test(test_bios)
set_tests_properties(test_bios PROPERTIES TIMEOUT 600) # about 290 s alone under ASan (2026-11-07), more 4 at once
emu_add_test(test_dma)
emu_add_test(test_console_card)
emu_add_test(test_video_rev2) # the video card (hw/video-rev2.md): card memory, the aperture, the port, the splash
target_compile_definitions(test_video_rev2 PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
emu_add_test(test_usb)
emu_add_test(test_sound)
emu_add_test(test_es5503) # the DOC alone (es5503.h), the chip revision 3's firmware plays
emu_add_test(test_sound_fw) # revision 3's firmware alone (hw/design.md, "Sound card revision 3")
emu_add_test(test_sound_device) # revision 3 on the bus: registers, FIFOs, DMA, interrupt, resets
emu_add_test(test_sound_stream3) # revision 3's streams: rings, NEED, underruns, gapless, the MP3 trim
emu_add_test(test_sound_dsp) # the EQ and the vis page alone (sound_dsp.h), as the firmware runs them
emu_add_test(test_sound_bank) # revision 3's sound bank: samples, effects, the voice manager, wave RAM's cache
emu_add_test(test_sound_music) # revision 3's music: note blocks, the sequencer, notes waiting, MUSIC_DONE
target_compile_definitions(test_sound_stream3 PRIVATE EMU_MP3_DIR="${CMAKE_CURRENT_LIST_DIR}/mp3")
target_link_libraries(test_sound_stream3 PRIVATE emu_minimp3)
emu_add_test(test_sid)
emu_add_test(test_sid_audio)
emu_add_test(test_sid_file)
emu_add_test(test_sid_corpus) # a sample of the owner's tunes, under fixtures/SIDs; skips without them
target_compile_definitions(test_sid_corpus PRIVATE EMU_SID_KNOWN_FAILURES="${CMAKE_CURRENT_LIST_DIR}/sid_known_failures.txt"
                                                   EMU_SID_DEVICE_KNOWN_FAILURES="${CMAKE_CURRENT_LIST_DIR}/sid_device_known_failures.txt")
# T13: both modes' samples in one entry, about 120 s in the fast build with others at once: the default 120 s
# timed out under load.
emu_suite_properties(test_sid_corpus TIMEOUT 240)
emu_add_test(test_apple)
emu_add_test(test_disk_image)
emu_add_test(test_disk2)
emu_add_test(test_disk2_native) # native mode (phase 6a): 6502 code on the backplane, no fixtures
emu_add_test(test_disk2_prom) # native mode's disks on the owner's sequencer PROM (fixtures/apple2e): exits 77 without it
emu_add_test(test_session)
emu_add_test(test_sd)
emu_add_test(test_sd_fat)
emu_add_test(test_bios_sd)
emu_add_test(test_bios_diag) # the ROM's diagnostics (hw/diag.md, plan 2): D3a's core and BIOS 0.14's entries
emu_suite_properties(test_bios_diag TIMEOUT 900) # split in two (B7): the whole suite ran 923 s alone in the fast build
target_compile_definitions(test_bios_diag PRIVATE
        EMU_BIOS_ROM="${EMU_BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}"
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd"
        EMU_GOLDEN_DIR="${CMAKE_CURRENT_LIST_DIR}/golden")
emu_add_test(test_oodos_card)
emu_suite_properties(test_bios_sd TIMEOUT 300) # the boot at power-on waits out the 5 s splash; with B5's updates 452 s alone under ASan, so split in three
set_tests_properties(test_oodos_card PROPERTIES TIMEOUT 1800) # each case boots the card through the 5 s splash: about 710 s alone under ASan (2026-11-05)
emu_add_test(test_oodos_boot)
set_tests_properties(test_oodos_boot PROPERTIES TIMEOUT 600) # dozens of boots from 17-33 MB cards, under ASan
emu_add_test(test_oodos_e2e)
set_tests_properties(test_oodos_e2e PROPERTIES TIMEOUT 600) # a few boots of the whole card, under ASan
emu_add_test(test_iie)
set_tests_properties(test_iie PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200) # minutes of Apple time: boots and disks, under ASan
target_compile_definitions(test_backplane PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
emu_add_test(test_pacing) # the terminal app's arithmetic, header-only
target_include_directories(test_pacing PRIVATE "${PROJECT_SOURCE_DIR}/apps/emu")


# --- Apple-1 ROMs ------------------------------------------------------------
#
# Assembled here from the 6502 archive's apple1/src, into the build tree, so the boot tests run
# against the sources rather than whatever .rom happens to be lying in apple1/src. Mirrors
# apple1/src/Makefile, including the ld65 -Ln label files (<rom>.lbl), with every label since ca65
# gets -g. The sources stayed in 6502 at the split (the owner's question 4): EMU_APPLE1_SRC names a 6502
# checkout (a cache variable, or the environment when configuring). Without it, or without cc65,
# test_rom_boot, test_app_tty and test_app_debug skip.

find_program(EMU_CA65 ca65)
find_program(EMU_LD65 ld65)
set(EMU_APPLE1_SRC "$ENV{EMU_APPLE1_SRC}" CACHE PATH "A 6502 checkout, for the Apple-1 ROMs' sources (apple1/src)")
set(APPLE1_SRC "${EMU_APPLE1_SRC}/apple1/src")
set(ROM_DIR "${CMAKE_CURRENT_BINARY_DIR}/roms")

if(NOT EMU_APPLE1_SRC OR NOT EXISTS "${APPLE1_SRC}/wozmon.s")
    message(STATUS "emu: no EMU_APPLE1_SRC (a 6502 checkout) — the Apple-1 ROM tests will skip")
elseif(EMU_CA65 AND EMU_LD65)
    file(MAKE_DIRECTORY "${ROM_DIR}")
    foreach(src wozmon applesoft io ibasic)
        add_custom_command(
                OUTPUT "${ROM_DIR}/${src}.o"
                COMMAND "${EMU_CA65}" -g -I "${APPLE1_SRC}" -o "${ROM_DIR}/${src}.o" "${APPLE1_SRC}/${src}.s"
                DEPENDS "${APPLE1_SRC}/${src}.s" "${APPLE1_SRC}/zeropage.s" "${APPLE1_SRC}/macros.s"
                VERBATIM)
    endforeach()
    add_custom_command(
            OUTPUT "${ROM_DIR}/applesoft.rom" "${ROM_DIR}/applesoft.rom.lbl"
            COMMAND "${EMU_LD65}" -C "${APPLE1_SRC}/apple1.cfg" -o "${ROM_DIR}/applesoft.rom" -Ln "${ROM_DIR}/applesoft.rom.lbl"
                    "${ROM_DIR}/applesoft.o" "${ROM_DIR}/io.o" "${ROM_DIR}/wozmon.o"
            DEPENDS "${ROM_DIR}/applesoft.o" "${ROM_DIR}/io.o" "${ROM_DIR}/wozmon.o" "${APPLE1_SRC}/apple1.cfg"
            VERBATIM)
    add_custom_command(
            OUTPUT "${ROM_DIR}/ibasic.rom" "${ROM_DIR}/ibasic.rom.lbl"
            COMMAND "${EMU_LD65}" -C "${APPLE1_SRC}/apple1.cfg" -o "${ROM_DIR}/ibasic.rom" -Ln "${ROM_DIR}/ibasic.rom.lbl"
                    "${ROM_DIR}/ibasic.o" "${ROM_DIR}/wozmon.o"
            DEPENDS "${ROM_DIR}/ibasic.o" "${ROM_DIR}/wozmon.o" "${APPLE1_SRC}/apple1.cfg"
            VERBATIM)
    add_custom_target(apple1_roms ALL DEPENDS "${ROM_DIR}/applesoft.rom" "${ROM_DIR}/ibasic.rom")
else()
    message(STATUS "emu: ca65/ld65 not found — Apple-1 ROM tests will skip")
endif()

target_compile_definitions(test_disasm PRIVATE EMU_TEST_TMP="${CMAKE_CURRENT_BINARY_DIR}")
if(EMU_CA65 AND EMU_LD65)
    target_compile_definitions(test_disasm PRIVATE EMU_CA65="${EMU_CA65}" EMU_LD65="${EMU_LD65}")
endif()

target_compile_definitions(test_rom_boot PRIVATE
        EMU_IBASIC_ROM="${ROM_DIR}/ibasic.rom"
        EMU_APPLESOFT_ROM="${ROM_DIR}/applesoft.rom")

# --- the backplane BIOS -----------------------------------------------------
#
# The OO-1 1.0 kit's (cmake/roms.cmake, EMU_OO1_KIT; apps/web embeds it too), as oo-1 v1.0 built it.
# test_iie also needs the owner's Apple IIe ROMs in fixtures/apple2e, and skips without them. And OODOS
# 1.0's compatibility suites, on the kit's frozen cards (sd/oodos.sparse, sd/demo.sparse; review S7).

set(BIOS_DIR "${EMU_BIOS_DIR}")
target_compile_definitions(test_bios PRIVATE
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_BIOS_EVEN="${BIOS_DIR}/bios-even.rom"
        EMU_BIOS_ODD="${BIOS_DIR}/bios-odd.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_session PRIVATE
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_disk2_native PRIVATE
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_sd_fat PRIVATE EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd")
target_compile_definitions(test_bios_sd PRIVATE
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd"
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_oodos_card PRIVATE
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd"
        EMU_OODOS_DISKDEFS="${EMU_OO1_KIT}/diskdefs"
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_oodos_boot PRIVATE
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd"
        EMU_OODOS_LDR_DIR="${EMU_OO1_KIT}" # ooldr.lbl
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_oodos_e2e PRIVATE
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd"
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_sd PRIVATE
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
target_compile_definitions(test_iie PRIVATE
        EMU_BIOS_ROM="${BIOS_DIR}/bios.rom"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")

# --- Ben Eater's ROMs -------------------------------------------------------
#
# Assembled from the 6502 archive's eater/src with vasm, as eater/Makefile does (same flags), so
# the Eater machines run the programs written for the board. vasm is looked
# for where that Makefile expects it. The sources stayed in 6502 at the split: EMU_EATER_SRC names a
# 6502 checkout. Without it, or without vasm, test_eater and test_app_eater skip.

set(EMU_EATER_SRC "$ENV{EMU_EATER_SRC}" CACHE PATH "A 6502 checkout, for Ben Eater's programs' sources (eater/src)")
set(EATER_SRC "${EMU_EATER_SRC}/eater/src")
set(EATER_ROM_DIR "${CMAKE_CURRENT_BINARY_DIR}/eater")
find_program(EMU_VASM vasm6502_oldstyle HINTS "$ENV{HOME}/.local/bin/vbcc/bin")
if(NOT EMU_EATER_SRC OR NOT EXISTS "${EATER_SRC}/wozmon.s")
    message(STATUS "emu: no EMU_EATER_SRC (a 6502 checkout) — the Eater ROM tests will skip")
elseif(EMU_VASM)
    file(MAKE_DIRECTORY "${EATER_ROM_DIR}")
    set(eater_roms)
    foreach(prog blink hello-world hello-world-4pin hello-world-final keyboard wozmon)
        add_custom_command(
                OUTPUT "${EATER_ROM_DIR}/${prog}.rom"
                COMMAND "${EMU_VASM}" -Fbin -dotdir -wdc02 -quiet -o "${EATER_ROM_DIR}/${prog}.rom"
                        "${EATER_SRC}/${prog}.s"
                DEPENDS "${EATER_SRC}/${prog}.s"
                VERBATIM)
        list(APPEND eater_roms "${EATER_ROM_DIR}/${prog}.rom")
    endforeach()
    add_custom_target(eater_roms ALL DEPENDS ${eater_roms})
else()
    message(STATUS "emu: vasm6502_oldstyle not found — Eater ROM tests will skip")
endif()

target_compile_definitions(test_eater PRIVATE
        EMU_EATER_ROM_DIR="${EATER_ROM_DIR}"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")

# --- the app itself ----------------------------------------------------------
#
# The real `emulator` binary, in a pty. In the `dev` preset it has ASan, so
# LeakSanitizer turns a leak at exit into a failure.

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME test_app_tty
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_tty.py"
                     $<TARGET_FILE:emulator> "${ROM_DIR}/ibasic.rom")
    set_tests_properties(test_app_tty PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_test(NAME test_app_debug
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_debug.py"
                     $<TARGET_FILE:emulator> "${ROM_DIR}/ibasic.rom" "${ROM_DIR}/ibasic.rom.lbl"
                     "${PROJECT_SOURCE_DIR}/tools/trace_diff.py" "${EMU_MACHINES_DIR}")
    set_tests_properties(test_app_debug PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_test(NAME test_app_eater
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_eater.py"
                     $<TARGET_FILE:emulator> "${EMU_MACHINES_DIR}" "${EATER_ROM_DIR}")
    set_tests_properties(test_app_eater PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_test(NAME test_fetch_fixtures # a fake download into a scratch directory: never fixtures/
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_fetch_fixtures.py"
                     "${PROJECT_SOURCE_DIR}/tools/fetch_fixtures.py")
    add_test(NAME test_trace_diff
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_trace_diff.py"
                     "${PROJECT_SOURCE_DIR}/tools/trace_diff.py")
    add_test(NAME test_mksndflash # the firmware's flash header made from the boot sound's sources, checked
             COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tools/mksndflash.py" --check)
    add_test(NAME test_mksndfw # tools/mksndfw.py's firmware images for the sound card, revision 3
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_mksndfw.py"
                     "${PROJECT_SOURCE_DIR}/tools/mksndfw.py")
endif()

# --- the map's own check -----------------------------------------------------
#
# tools/test_map.py check: every path git tracks is in tools/test-map.txt, and the map's labels are the
# suites' (below). Python3 and git are needed; without git (a source tarball) it skips.

find_program(EMU_GIT git)
if(EMU_GIT)
    add_test(NAME test_test_map
             COMMAND "${Python3_EXECUTABLE}" -I -B "${PROJECT_SOURCE_DIR}/tools/test_map.py" check
                     --build "${CMAKE_BINARY_DIR}")
    set_tests_properties(test_test_map PROPERTIES TIMEOUT 120)
    # tools/clock_literals.py: no clock figure written as a number outside the constants (phase 2, step 6)
    add_test(NAME test_clock_literals COMMAND "${Python3_EXECUTABLE}" -I -B "${PROJECT_SOURCE_DIR}/tools/clock_literals.py")
endif()

# --- Labels ------------------------------------------------------------------
#
# What each suite covers (hw/testing.md, items 1-4), for `ctest -L` and tools/check.sh changed, which picks
# the suites a branch's paths choose through tools/test-map.txt. One place: a suite and its labels a line.
# The parts: cpu, bus, machine (the core: a change there runs everything), debug, app (apps/emu), a label a
# device (acia, bridge, console, disk2, dma, es5503, flash, iie, joy, lcd, pia, rtc, sd, serial, sid, sound, usb, via,
# video), backplane (the suite builds machines/backplane.machine, so runs every card on it), and the
# software a suite runs: bios (the kit's ROM), oodos (OODOS 1.0's frozen cards), apple (the owner's Apple IIe
# ROMs and disks), apple1, eater, and tools (the tiers' own scripts). And one that is a kind, not a part: emu, the emulator's own
# suites, the ones `full` and `changed` run under the sanitizers (never an OODOS, BIOS, Apple-mode or docs
# suite). The device labels were checked against coverage (tools/test_coverage.py, item 7): rerun it when a
# device or a suite is added. Every CTest entry must get a label: configuring fails on one that hasn't.
#
# A split suite's entries all get its labels, and its _cases check `split` too.

set(EMU_TEST_LABELS
    test_cpu_smoke              "emu cpu"
    test_dormann                "emu cpu"
    test_harte                  "emu cpu"
    test_pia                    "emu pia"
    test_via                    "emu via"
    test_acia                   "emu acia"
    test_tl16c552a              "emu serial"
    test_serial_card            "emu serial dma bridge via"
    test_lcd                    "emu lcd via"
    test_decoder                "emu bus pia via"
    test_machine                "emu machine apple1 acia bridge console dma flash lcd pia via"
    test_loader                 "emu machine debug"
    test_rom_boot               "emu apple1 pia"
    test_eater                  "emu eater lcd via acia"
    test_disasm                 "emu debug"
    test_debugger               "emu debug pia"
    test_backplane              "emu bridge pia backplane"
    test_flash                  "emu flash bridge"
    test_ds3231                 "emu rtc"
    test_clock                  "emu machine bridge rtc flash serial disk2 video"
    test_timebase               "emu timebase"
    test_rtc                    "emu rtc bridge debug backplane"
    test_nb_timebase            "emu bridge rtc dma video backplane"
    test_nb_random              "emu bridge rng video backplane"
    test_joyports               "emu joy via serial bridge debug backplane lcd"
    test_bios                   "bios bridge console video sound es5503 sid usb dma sd backplane"
    test_bios_diag              "bios bridge console video sound es5503 sid usb dma sd rtc backplane"
    test_dma                    "emu dma bridge"
    test_console_card           "emu console dma bridge"
    test_video_rev2             "emu video bridge dma debug backplane"
    test_usb                    "emu usb dma bridge"
    test_sound                  "emu sound dma bridge"
    test_es5503                 "emu es5503"
    test_sound_fw               "emu sound"
    test_sound_device           "emu sound dma bridge"
    test_sound_stream3          "emu sound"
    test_sound_dsp              "emu sound"
    test_sound_bank             "emu sound es5503 sid"
    test_sound_music            "emu sound sid es5503"
    test_sid                    "emu sid sound"
    test_sid_audio              "emu sid sound"
    test_sid_file               "emu sid sound"
    test_sid_corpus             "emu sid sound"
    test_apple                  "emu iie bridge usb"
    test_disk_image             "emu disk2"
    test_disk2                  "emu disk2"
    test_disk2_native           "emu disk2 bridge bios backplane"
    test_disk2_prom             "emu disk2"
    test_session                "emu machine bios bridge console video sound sid es5503 usb dma iie disk2 rtc backplane debug"
    test_sd                     "emu sd dma bios backplane"
    test_sd_fat                 "emu sd"
    test_bios_sd                "bios sd dma backplane debug"
    test_oodos_card             "oodos bios sd backplane debug"
    test_oodos_boot             "oodos bios sd backplane debug"
    test_oodos_e2e              "oodos bios sd backplane debug"
    test_iie                    "apple iie bios usb video disk2 backplane"
    test_pacing                 "emu app"
    test_app_tty                "emu app apple1 debug pia"
    test_app_debug              "emu app apple1 debug backplane pia"
    test_app_eater              "emu app eater acia debug lcd via"
    test_fetch_fixtures         "tools"
    test_trace_diff             "debug"
    test_mksndfw                "sound tools"
    test_mksndflash             "sound tools"
    test_test_map               "tools"
    test_clock_literals         "tools")

list(LENGTH EMU_TEST_LABELS n)
math(EXPR last "${n} - 1")
set(labelled)
foreach(i RANGE 0 ${last} 2)
    math(EXPR j "${i} + 1")
    list(GET EMU_TEST_LABELS ${i} suite)
    list(GET EMU_TEST_LABELS ${j} labels)
    separate_arguments(labels UNIX_COMMAND "${labels}")
    get_property(entries GLOBAL PROPERTY EMU_ENTRIES_${suite})
    if(NOT entries)
        if(NOT TEST ${suite})
            if((suite STREQUAL "test_test_map" OR suite STREQUAL "test_clock_literals") AND NOT EMU_GIT)
                continue()
            endif()
            message(FATAL_ERROR "emu: labels for ${suite}, which is no suite")
        endif()
        set(entries ${suite})
    endif()
    set_tests_properties(${entries} PROPERTIES LABELS "${labels}")
    if(TEST ${suite}_cases)
        set_tests_properties(${suite}_cases PROPERTIES LABELS "${labels};split")
    endif()
    list(APPEND labelled ${entries})
endforeach()
get_property(slow_entries GLOBAL PROPERTY EMU_SLOW_ENTRIES)
list(APPEND labelled ${slow_entries}) # labelled by emu_add_test, with the slow label only
get_property(all_tests DIRECTORY PROPERTY TESTS)
foreach(t ${all_tests})
    if(NOT t IN_LIST labelled)
        message(FATAL_ERROR "emu: ${t} has no labels: give its suite a line in EMU_TEST_LABELS (\"Labels\")")
    endif()
endforeach()
