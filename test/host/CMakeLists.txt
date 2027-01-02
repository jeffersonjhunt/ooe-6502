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

# The suites link the testhooks variant (cmake/variants.cmake), which has the test-only fault hooks; the
# WebAssembly build has only the plain one, and its suites don't use them.
set(EMU_TEST_VARIANT plain)
if(NOT EMSCRIPTEN)
    set(EMU_TEST_VARIANT testhooks)
endif()
emu_variant_target(EMU_TEST_SESSION emu_session ${EMU_TEST_VARIANT})
emu_variant_target(EMU_TEST_MACHINE emu_machine ${EMU_TEST_VARIANT})
emu_variant_target(EMU_TEST_DEVICES emu_devices ${EMU_TEST_VARIANT})

function(emu_add_test_exe name)
    add_executable(${name} "${name}.cpp")
    emu_house_flags(${name})
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    target_compile_definitions(${name} PRIVATE EMU_FIXTURE_DIR="${EMU_FIXTURE_DIR}")
    target_link_libraries(${name} PRIVATE ${EMU_TEST_SESSION} emu_debug emu_debug65816 emu_cpu6502 emu_cpu65816 ${EMU_TEST_MACHINE}
            ${EMU_TEST_DEVICES} emu_bus emu_log emu_test_time)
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
# not the suite's, and the full check alone runs them (the owner, 2026-12-18: they re-prove frozen ROMs):
# tools/test_map.py never chooses them for `changed`, and `quick` leaves them out.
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
                 test_backplane test_flash test_dma test_console_card test_video_rev2 test_usb test_sound test_es5503 test_sound_fw test_sound_device test_sound_stream3 test_sound_dsp test_sound_bank test_sound_music test_dpsound test_sid test_sid_audio test_sid_file test_apple test_bios test_session
                 test_disk_image test_disk2 test_sd test_sd_fat test_bios_sd test_oodos_card test_ds3231 test_rtc test_joyports test_ooap_scalar test_ooap_fixed test_ooap_jobs
                 test_ooap_2901 test_ooap_2910 test_ooap_engine test_ooap_overlays test_ooap_lanes test_ooap_direct)
        emu_add_test(${name})
        # The tests put 64 KB buses on the stack; Emscripten's default stack is 64 KB in all.
        target_link_options(${name} PRIVATE -sNODERAWFS=1 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB)
    endforeach()
    target_compile_definitions(test_ooap_scalar PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7")
    target_compile_definitions(test_ooap_fixed PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7")
    target_compile_definitions(test_ooap_jobs PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7")
    target_compile_definitions(test_ooap_engine PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7"
            EMU_OOAP_TRACES="${CMAKE_CURRENT_LIST_DIR}/ooap_traces")
    target_compile_definitions(test_ooap_overlays PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7"
            EMU_OOAP_TRACES="${CMAKE_CURRENT_LIST_DIR}/ooap_traces")
    target_compile_definitions(test_ooap_lanes PRIVATE EMU_OOAP_LANES="${CMAKE_CURRENT_LIST_DIR}/ooap_lanes")
    target_compile_definitions(test_ooap_direct PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7"
            EMU_OOAP_TRACES="${CMAKE_CURRENT_LIST_DIR}/ooap_traces")
    target_compile_definitions(test_backplane PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
    target_compile_definitions(test_usb PRIVATE EMU_OO2_LATEST_MACHINE="${PROJECT_SOURCE_DIR}/oo2/0.14/oo-2.machine"
            EMU_OO2_KIT_13_MACHINE="${PROJECT_SOURCE_DIR}/oo2/0.13/oo-2.machine"
            EMU_OO1_MACHINE="${PROJECT_SOURCE_DIR}/oo1/1.0/backplane.machine")
    target_compile_definitions(test_debugger PRIVATE
            EMU_OO2_PROOF="${PROJECT_SOURCE_DIR}/machines/oo2-proof/oo2-proof.machine")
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
# test_cpu1 with issue 115's cores interleaved cycle by cycle (dev, alone, 2026-12-27): 86 s of its 120, 79 of them
# cpu1_repeatable's (two busy CPUs, three runs of some 30 frames); over 120 on a gate host beside the other suites.
# cpu1_stz_release_against_cpu0_tsb (issue 125's sweep: 372 machines started) alone too: 82-118 s under the
# sanitizers (dev, alone, 2026-12-27), 4 s in the fast build.
set(EMU_SPLIT_test_cpu1 2)
set(EMU_SPLIT_ALONE_test_cpu1 cpu1_repeatable cpu1_stz_release_against_cpu0_tsb)
# test_bios_diag with B7's revision 2 default (fast, alone, 2026-11-17): 923 s, over its 900; each half ~460.
# Its slow share (the owner, 2026-11-18; hw/testing.md, item 8): the cases of 13 s or more that each make a
# whole diagnostics run (37 timed one by one at main b0100305, 1,030 s in all, 904 of them these; fewer since the
# revision 1 bridge's went and the cleanup of 2026-12-18). Four whole runs stay in the two shares every gate runs:
# the golden quick run, the card stages on a good machine, bank 8's stuck bit, and block 0's stuck bit. The slow
# share runs in the full check alone (the owner, 2026-12-18: the OO-1 1.0 ROM it re-proves is frozen).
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
# The W65C816S (the OO-2's CPU): Harte's 65816 set, one CTest test a mode; and the core's own suite, with the
# proof machine (machines/w65c816-proof).
emu_add_test_exe(test_harte65816)
foreach(mode native emulation)
    add_test(NAME test_harte65816_${mode} COMMAND test_harte65816 ${mode})
    emu_entry(test_harte65816 test_harte65816_${mode})
    set_tests_properties(test_harte65816_${mode} PROPERTIES SKIP_RETURN_CODE 77)
    # The same cases through the dual-816 pair's resumable compilation, paused before every cycle (issue 123's
    # harte_resumable_core, review R124-1).
    add_test(NAME harte_resumable_core_${mode} COMMAND test_harte65816 ${mode} resumable)
    emu_entry(test_harte65816 harte_resumable_core_${mode})
    set_tests_properties(harte_resumable_core_${mode} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
emu_add_test(test_cpu65816)
target_compile_definitions(test_cpu65816 PRIVATE
        EMU_W65C816_PROOF="${PROJECT_SOURCE_DIR}/machines/w65c816-proof/w65c816-proof.machine")
# The OO-2's M1 (oo-2's hw/design.md, "The order of work"): its proof machine booted on the test API's Rig, and
# the north bridge's boot shadow, ROM pages, FLWE and wait states.
emu_add_test(test_oo2_proof)
target_link_libraries(test_oo2_proof PRIVATE emu_test_api)
target_compile_definitions(test_oo2_proof PRIVATE
        EMU_OO2_PROOF="${PROJECT_SOURCE_DIR}/machines/oo2-proof/oo2-proof.machine")
# Apple IIe mode on the OO-2 (stage A1): the bridge's IIe map and clock, the $C000 page, $C019, the Disk II, the
# controller held idle, on the proof machine's bus by hand. The IIe booted by the ROM's launcher is test_oo2_kit_15's.
emu_add_test(test_oo2_apple)
target_compile_definitions(test_oo2_apple PRIVATE
        EMU_OO2_PROOF="${PROJECT_SOURCE_DIR}/machines/oo2-proof/oo2-proof.machine")
# The OO-2's kit (oo2/0.15, the latest): what each ROM BIOS added, every case still true of BIOS 0.15, run on it. The
# earlier kits (oo2/0.1 to oo2/0.14) are frozen, held to their MANIFESTs by tools/check_kit.py alone: their own runs
# only repeated these (the owner, 2026-12-18). BIOS 0.13 is 0.12's code, its kit's machine file with the OO-AP's line
# (fitted only with the switch on: test_ooap_monitor); BIOS 0.14 is 0.13's with the USB card's firmware 1.2, which
# keeps no Caps Lock (ooe-6502 issue 73); BIOS 0.15 is 0.14's with the video card's firmware 1.1, bitmap 256's WIDE
# (ooe-6502 issue 79). test_oo2_kit_15 has BIOS 0.5's to 0.12's: Apple IIe mode's launcher
# with the owner's IIe ROMs (fixtures/apple2e; those cases say SKIP without them), the flash kept through a power
# cycle, EMUCTL gone, the OS boot (BOOT.BIN from a FAT card made in the test), BIOS_MONITOR and BIOS_APPLE after a
# booted system took bank 0, the IRQ handlers keeping Y, the USB card's firmware 1.2 with no Caps Lock, and the monitor's dump stopping at
# FFFFFF. test_oo2_kit_15_carried has BIOS 0.1's, 0.2's and 0.4's: the banner and card table, the monitor on the USB
# keyboard, the splash and the flash update, the splash's sound, the bell, BEEP and STOP. Its diagnostics are
# test_oo2_diag's.
emu_add_test(test_oo2_kit_15)
target_link_libraries(test_oo2_kit_15 PRIVATE emu_test_api)
target_compile_definitions(test_oo2_kit_15 PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.15"
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd")
set_tests_properties(test_oo2_kit_15 PROPERTIES TIMEOUT 600)
emu_add_test(test_oo2_kit_15_carried)
target_link_libraries(test_oo2_kit_15_carried PRIVATE emu_test_api)
target_compile_definitions(test_oo2_kit_15_carried PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.15")
# The OO-2's kit oo2/0.16 (oo-2 issue 56, Dual-816 R1): BIOS 0.16 on the dual-816 card's machine file (north bridge
# revision 6, DMA revision 5, CPU 1's line fitted by the switch): the diagnostics with CPU 1 off and on, NB9's "not
# fitted", and CPU 1 stopped on the way to the monitor. Each diagnostics case is a whole quick run.
emu_add_test(test_oo2_kit_16)
target_link_libraries(test_oo2_kit_16 PRIVATE emu_test_api)
target_compile_definitions(test_oo2_kit_16 PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.16")
set_tests_properties(test_oo2_kit_16 PROPERTIES TIMEOUT 600)
# The OO-2's kit oo2/0.17 (oo-2 issue 74): BIOS 0.17 on north bridge revision 7, the multiplier and divider: the boot,
# and the diagnostics with CPU 1 off and on, NB1 taking $D7 and NB10 the unit's test. Each diagnostics case is a whole
# quick run.
emu_add_test(test_oo2_kit_17)
target_link_libraries(test_oo2_kit_17 PRIVATE emu_test_api)
target_compile_definitions(test_oo2_kit_17 PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.17")
set_tests_properties(test_oo2_kit_17 PROPERTIES TIMEOUT 600)
# The OO-2's kit oo2/0.18 (ooe-6502 issue 185): the video card's firmware 1.2 (SCOLS) and the sound card's 1.1 (long
# samples), each with 32 MB: the cards' versions, features and sizes on the kit, and each path to memory past 8 MB.
emu_add_test(test_oo2_kit_18)
target_link_libraries(test_oo2_kit_18 PRIVATE emu_test_api)
target_compile_definitions(test_oo2_kit_18 PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.18")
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
# The 65816's debugger on the OO-2 proof machine (its file only: the program is poked into RAM).
target_compile_definitions(test_debugger PRIVATE
        EMU_OO2_PROOF="${PROJECT_SOURCE_DIR}/machines/oo2-proof/oo2-proof.machine")
# The cycle profiler (components/debug, docs/PROFILE.md; issue 33): a small 65816 ROM's known counts, on the test
# API's Rig through a power cycle and a reload.
emu_add_test(test_cycle_profiler)
target_link_libraries(test_cycle_profiler PRIVATE emu_test_api)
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
emu_add_test(test_dp_base) # the OO-2's device protocol's base (dp_card.h): rings, replies, transfers, handles, firmware
emu_add_test(test_dpsound) # the OO-2's sound card on the protocol (dp_sound.h): handles, players, MOD, its line
emu_add_test(test_dpvideo) # the OO-2's video card on the protocol (dp_video.h), its aperture, lines and frames
target_link_libraries(test_dpvideo PRIVATE emu_test_api)
target_compile_definitions(test_dpvideo PRIVATE
        EMU_OO2_PROOF="${PROJECT_SOURCE_DIR}/machines/oo2-proof/oo2-proof.machine")
# The test API's faults for the OO-2's ROM diagnostics (0.8.0: oo-2's hw/design.md, "Fault injection for the
# diagnostics"), each applied to the kit's machine, seen and cleared.
emu_add_test(test_oo2_faults)
target_link_libraries(test_oo2_faults PRIVATE emu_test_api)
# sd_images.h's fat_card (0.12.0's image unit); its sparse images unused.
target_compile_definitions(test_oo2_faults PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.1"
        EMU_SD_DIR="${CMAKE_CURRENT_LIST_DIR}/sd")
# The north bridge's revision 6, the dual-816 card's, with CPU 1 absent (ooe-6502 issue 111): the kit's machine file
# with `rev=6`.
emu_add_test(test_nb_rev6)
target_link_libraries(test_nb_rev6 PRIVATE emu_test_api)
target_compile_definitions(test_nb_rev6 PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.1")
# The north bridge's revision 7, the multiplier and divider (ooe-6502 issue 165): kit oo2/0.16's
# machine file with `rev=7` in place of its `rev=6`, until kit oo2/0.17 has its own.
emu_add_test(test_nb_muldiv)
target_link_libraries(test_nb_muldiv PRIVATE emu_test_api)
target_compile_definitions(test_nb_muldiv PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.16")
# The dual-816 card's CPU 1 and its switch (ooe-6502 issue 113): the newest kit's machine file made the card's.
emu_add_test(test_cpu1)
target_link_libraries(test_cpu1 PRIVATE emu_test_api emu_debug65816)
target_compile_definitions(test_cpu1 PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.15")
# cpu1_repeatable alone: 79-84 s of 120 under the sanitizers on a quiet host (R122-7); room for a loaded one.
set_tests_properties(test_cpu1_cpu1_repeatable test_cpu1_cpu1_stz_release_against_cpu0_tsb PROPERTIES TIMEOUT 300)
# The test API's raised IRQs (0.11.0: spurious_irq(), module_irq()), seen by a hand-written program on the kit's
# machine.
emu_add_test(test_oo2_irq)
target_link_libraries(test_oo2_irq PRIVATE emu_test_api)
target_compile_definitions(test_oo2_irq PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.1"
        EMU_W65C816_PROOF="${PROJECT_SOURCE_DIR}/machines/w65c816-proof/w65c816-proof.machine")
# The OO-2's ROM diagnostics (kit oo2/0.15, BIOS 0.15, the latest: oo-2's hw/diag.md; on oo2/0.3 until BIOS 0.6 retired NB4, with
# the sound card's stage 10 from the retired test_oo2_diag_04 and _05), a clean machine and each fault the test API
# applies, named by the stage that should. Each case is a whole quick run (about 45 s of the machine's, 12 s of the
# host's) unless the fault stops it at the memory stages. Its slow share (test_bios_diag's form): the cases of a whole
# run (the interactive tests, no sound card, and a fault each, of stage 4's last and stages 6-13); the two shares every
# gate runs keep the clean run, the monitor's T and the faults of stages 1-4. The slow share runs in the full check
# alone (the owner, 2026-12-18: the kit's ROM it re-proves is frozen).
set(EMU_SPLIT_test_oo2_diag 2)
set(EMU_SLOW_SPLIT_test_oo2_diag 8)
set(EMU_SLOW_LABEL_test_oo2_diag oo2diagslow)
set(EMU_SLOW_test_oo2_diag
        asked_for_the_interactive_tests_take_a_key_the_sound_cards_tones_and_cont_at_the_breakpoint
        stage_4_a_part_not_answering_is_named
        stage_6_a_stuck_bit_the_march_finds
        stage_7_a_poll_line_stuck_low
        stage_7_irqwho_wrong
        stage_7_the_rtcs_busy_stuck
        stage_7_msf_never_set
        stage_7_msf_not_cleared_by_a_1
        stage_7_mss_not_restarted
        stage_7_the_clock_wrong
        stage_8_a_channels_register_bit_stuck
        stage_8_topram_never_pulled
        stage_8_a_transfer_that_never_reaches_its_count
        stage_8_d8_d15_wrong_on_word_cycles_only
        stage_9_ready_never_set
        stage_9_fellback_is_a_warning
        stage_9_dp_magic_wrong
        stage_9_dp_class_wrong
        stage_9_identify_disagreeing
        stage_9_selftest_failing
        stage_9_a_bad_card_memory_cell
        stage_9_the_cards_line_dead
        with_no_sound_card_stage_10_is_skip
        stage_10_selftest_failing_the_codecs_loop
        stage_10_the_codec_25_percent_fast
        stage_12_an_sd_read_error
        stage_12_dataw_swapped
        stage_13_com2s_loopback_broken
        stage_13_the_vias_timer_wrong
        stage_13_an_id_byte_read_twice_disagreeing_is_no_card)
emu_add_test(test_oo2_diag)
target_link_libraries(test_oo2_diag PRIVATE emu_test_api)
target_compile_definitions(test_oo2_diag PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.15")
# The OO-AP (ooap.h): ooap's vectors (ooap/0.7, vendored) through its registers, its registers, its time, and, on the
# latest kit with the OO-AP switch on, the ROM's stage 11 and the card driven from the ROM's monitor (ooap's plan,
# section 10).
foreach(name test_ooap_scalar test_ooap_fixed test_ooap_jobs test_ooap_gwbasic test_ooap_regs test_ooap_timing)
    emu_add_test(${name})
    target_compile_definitions(${name} PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7")
endforeach()
target_link_libraries(test_ooap_timing PRIVATE emu_test_api)
# The OO-AP's microcode engine (ooap_engine.h, ooe-6502 issue 136): its slices and its sequencer by hand, and the
# whole engine against ooap's usim.py, trace for trace (test/host/ooap_traces, made by tools/ooap_traces.py).
emu_add_test(test_ooap_2901)
emu_add_test(test_ooap_2910)
emu_add_test(test_ooap_engine)
target_compile_definitions(test_ooap_engine PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7"
        EMU_OOAP_TRACES="${CMAKE_CURRENT_LIST_DIR}/ooap_traces")
# Its overlays on the card (ooe-6502 issue 139): UCLOAD, OVINFO and an overlay's operations, with the trace runs'
# overlays.
emu_add_test(test_ooap_overlays)
target_compile_definitions(test_ooap_overlays PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7"
        EMU_OOAP_TRACES="${CMAKE_CURRENT_LIST_DIR}/ooap_traces")
# Its lane unit (ooap_lanes.h, ooe-6502 issue 159) against ooap's ref.lanes (test/host/ooap_lanes, made by
# tools/ooap_lanes.py), and its direct mode through its registers.
emu_add_test(test_ooap_lanes)
target_compile_definitions(test_ooap_lanes PRIVATE EMU_OOAP_LANES="${CMAKE_CURRENT_LIST_DIR}/ooap_lanes")
emu_add_test(test_ooap_direct)
target_compile_definitions(test_ooap_direct PRIVATE EMU_OOAP_DIR="${PROJECT_SOURCE_DIR}/ooap/0.7"
        EMU_OOAP_TRACES="${CMAKE_CURRENT_LIST_DIR}/ooap_traces")
emu_add_test(test_ooap_diag)
target_link_libraries(test_ooap_diag PRIVATE emu_test_api)
target_compile_definitions(test_ooap_diag PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.15")
emu_add_test(test_ooap_monitor)
target_link_libraries(test_ooap_monitor PRIVATE emu_test_api)
target_compile_definitions(test_ooap_monitor PRIVATE EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.15")
emu_add_test(test_video_rev2) # the video card (hw/video-rev2.md): card memory, the aperture, the port, the splash
target_compile_definitions(test_video_rev2 PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
emu_add_test(test_usb)
# The apps' typing on each kit family (ooe-6502 issue 73): the latest OO-2 kit, an older one, and the OO-1's.
target_compile_definitions(test_usb PRIVATE EMU_OO2_LATEST_MACHINE="${PROJECT_SOURCE_DIR}/oo2/0.14/oo-2.machine"
        EMU_OO2_KIT_13_MACHINE="${PROJECT_SOURCE_DIR}/oo2/0.13/oo-2.machine"
        EMU_OO1_MACHINE="${PROJECT_SOURCE_DIR}/oo1/1.0/backplane.machine")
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
target_link_libraries(test_oodos_boot PRIVATE emu_test_api) # the test API's proof (B-5): its rigs are ooe::test_api's
set_tests_properties(test_oodos_boot PROPERTIES TIMEOUT 600) # dozens of boots from 17-33 MB cards, under ASan
emu_add_test(test_oodos_e2e)
set_tests_properties(test_oodos_e2e PROPERTIES TIMEOUT 600) # a few boots of the whole card, under ASan
emu_add_test(test_iie)
set_tests_properties(test_iie PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200) # minutes of Apple time: boots and disks, under ASan
target_compile_definitions(test_backplane PRIVATE EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")
emu_add_test(test_pacing) # the terminal app's arithmetic, header-only
target_include_directories(test_pacing PRIVATE "${PROJECT_SOURCE_DIR}/apps/emu")


# --- the test ROMs -------------------------------------------------------------
#
# Our own small programs for the Apple-1 and Eater machines (roms/: a monitor on the 6821 and on the 6551,
# the LCD on 8 and 4 lines, a PS/2 keyboard onto the LCD, a walking bit on a 6522's port), committed built,
# with their sums in roms/MANIFEST (tools/check_kit.py). The suites run the committed images, so no assembler is
# needed; `make -C test/host/roms check` reassembles them with oocc's ca65 and ld65 (tools/oocc.sh) and compares.

set(EMU_TEST_ROMS "${CMAKE_CURRENT_LIST_DIR}/roms")

# test_disasm's round trips: oocc's ca65 and ld65 at tools/oocc.pin (ooe-6502 issue 135), as tools/oocc.sh builds
# them into the cache. Nothing is looked for on PATH, so a stock cc65 there is never used.
# - EMU_OOCC_DIR given (tools/check.sh gives the folder oocc.sh printed): it must hold oocc built at this pin, or the
#   configure stops. So a gate never skips the round trips for want of them (R144-1).
# - Not given (a desk configure): the folder oocc.sh would make, if it is there; if not, the round trips skip.
# A -D is for that configure only: it is taken out of the cache once read, so a later configure of the same build
# folder without it (tools/bench/speed.sh, `check.sh changed --list`) takes the desk branch, not the strict one with
# an old folder (R146-2). And the pin is a configure dependency, so a build after a pin move configures again and
# picks up the new pin's folder (R146-3).
target_compile_definitions(test_disasm PRIVATE EMU_TEST_TMP="${CMAKE_CURRENT_BINARY_DIR}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/../../tools/oocc.pin")
file(READ "${CMAKE_CURRENT_LIST_DIR}/../../tools/oocc.pin" EMU_OOCC_PIN)
string(REGEX REPLACE "[ \t\r\n]" "" EMU_OOCC_PIN "${EMU_OOCC_PIN}") # (as oocc.sh reads it)
set(emu_oocc_built "")
set(emu_oocc_dir "")
if(DEFINED CACHE{EMU_OOCC_DIR})
    set(emu_oocc_dir "$CACHE{EMU_OOCC_DIR}")
    unset(EMU_OOCC_DIR CACHE)
    if(EXISTS "${emu_oocc_dir}/.built")
        file(READ "${emu_oocc_dir}/.built" emu_oocc_built)
        string(STRIP "${emu_oocc_built}" emu_oocc_built)
    endif()
    if(NOT emu_oocc_built STREQUAL EMU_OOCC_PIN)
        message(FATAL_ERROR "test_disasm: EMU_OOCC_DIR (${emu_oocc_dir}) holds no oocc built at tools/oocc.pin "
                "(${EMU_OOCC_PIN}): run tools/oocc.sh and give the folder it prints")
    endif()
else()
    if(NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
        set(emu_oocc_dir "$ENV{XDG_CACHE_HOME}/ooe-6502/oocc-${EMU_OOCC_PIN}")
    else()
        set(emu_oocc_dir "$ENV{HOME}/.cache/ooe-6502/oocc-${EMU_OOCC_PIN}")
    endif()
    if(EXISTS "${emu_oocc_dir}/.built")
        set(emu_oocc_built "${EMU_OOCC_PIN}")
    else()
        message(STATUS "test_disasm: no oocc at ${emu_oocc_dir}, so its round trips skip (sh tools/oocc.sh builds it)")
    endif()
endif()
if(emu_oocc_built)
    target_compile_definitions(test_disasm PRIVATE
            EMU_CA65="${emu_oocc_dir}/bin/ca65" EMU_LD65="${emu_oocc_dir}/bin/ld65")
endif()

target_compile_definitions(test_rom_boot PRIVATE EMU_A1MON_ROM="${EMU_TEST_ROMS}/a1mon.rom")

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

target_compile_definitions(test_eater PRIVATE
        EMU_TEST_ROMS="${EMU_TEST_ROMS}"
        EMU_MACHINE_DIR="${EMU_MACHINES_DIR}")

# --- the test API (B-5) ---------------------------------------------------------
#
# test_api_consumer/, a project of its own, built against this build tree's package and its ooe-test-api.pc,
# boots the kit to the monitor through ooe/test_api.h (test_test_api.py). test_oodos_boot's rigs are the API's.

add_test(NAME test_test_api
         COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_LIST_DIR}/test_test_api.py" "${PROJECT_BINARY_DIR}"
                 "${EMU_OO1_KIT}" "${CMAKE_CXX_COMPILER}" "${CMAKE_BUILD_TYPE}" "${CMAKE_GENERATOR}")
set_tests_properties(test_test_api PROPERTIES TIMEOUT 300) # two builds of a small project, two boots

# --- the C API (components/capi) and the Mac app's sources -----------------------------
#
# ooe_c.h as the Mac app (apps/mac) drives it: the kit's machine file opened by itself, through C calls only; the
# OO-2's kit oo2/0.11 too, for 0.5.0's lamps, keyboard lights and trace bank.
# On the testhooks set, as every suite here is; the app links the plain ooe_capi, the same source.
# Split (ooe-6502#89): over its 120 s under the sanitizers on an x86 host (dev, case by case, alone, 2026-12-23:
# 164 s, 82 of them the mouse mode case's, which has an entry of its own; the rest in two halves).
set(EMU_SPLIT_test_capi 2)
set(EMU_SPLIT_ALONE_test_capi ooe_usb_mouse_mode_is_the_cards_on_the_oo1_and_the_oo2)
emu_add_test(test_capi)
target_link_libraries(test_capi PRIVATE ooe_capi_testhooks)
target_compile_definitions(test_capi PRIVATE EMU_OO1_KIT="${EMU_OO1_KIT}"
        EMU_OO2_PROOF="${PROJECT_SOURCE_DIR}/machines/oo2-proof/oo2-proof.machine"
        EMU_OO2_PROOF_LBL="${EMU_TEST_ROMS}/oo2proof.lbl"
        EMU_OO2_KIT="${PROJECT_SOURCE_DIR}/oo2/0.11/oo-2.machine"
        EMU_OO2_LATEST="${PROJECT_SOURCE_DIR}/oo2/0.15/oo-2.machine"
        EMU_OO2_KIT_16="${PROJECT_SOURCE_DIR}/oo2/0.16")
# tools/check_mac_sources.py: the Mac's Package.swift compiles exactly the sources CMake builds for ooe_capi
# and the libraries it links, and its copies of the generated files are this build's.
add_test(NAME test_mac_sources
         COMMAND "${Python3_EXECUTABLE}" -I -B "${PROJECT_SOURCE_DIR}/tools/check_mac_sources.py"
                 --build "${PROJECT_BINARY_DIR}")
set_tests_properties(test_mac_sources PROPERTIES TIMEOUT 60)

# --- the app itself ----------------------------------------------------------
#
# The real `emulator` binary, in a pty. In the `dev` preset it has ASan, so
# LeakSanitizer turns a leak at exit into a failure.

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME test_app_tty
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_tty.py"
                     $<TARGET_FILE:emulator> "${EMU_TEST_ROMS}/a1mon.rom")
    set_tests_properties(test_app_tty PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_test(NAME test_app_debug
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_debug.py"
                     $<TARGET_FILE:emulator> "${EMU_TEST_ROMS}/a1mon.rom" "${EMU_TEST_ROMS}/a1mon.lbl"
                     "${PROJECT_SOURCE_DIR}/tools/trace_diff.py" "${EMU_MACHINES_DIR}")
    set_tests_properties(test_app_debug PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_test(NAME test_app_eater
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_eater.py"
                     $<TARGET_FILE:emulator> "${EMU_MACHINES_DIR}" "${EMU_TEST_ROMS}")
    set_tests_properties(test_app_eater PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_test(NAME test_app_headless # the OO-2 kit's machine run by a program: --until, the limits, the screen
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_app_headless.py"
                     $<TARGET_FILE:emulator> "${PROJECT_SOURCE_DIR}/oo2/0.15/oo-2.machine" "${EMU_TEST_ROMS}/a1mon.rom")
    set_tests_properties(test_app_headless PROPERTIES TIMEOUT 120)
    add_test(NAME test_fetch_fixtures # a fake download into a scratch directory: never fixtures/
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_fetch_fixtures.py"
                     "${PROJECT_SOURCE_DIR}/tools/fetch_fixtures.py")
    add_test(NAME test_trace_diff
             COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_trace_diff.py"
                     "${PROJECT_SOURCE_DIR}/tools/trace_diff.py")
    add_test(NAME test_mksndflash # the sound card's flash header (the bell), checked
             COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tools/mksndflash.py" --check)
    add_test(NAME test_mkbootsound # the boot sound's object made from its sources, its header checked
             COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tools/mkbootsound.py" --check)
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
# The gate on the fleet's runner. test_gate.py (the sdlc skill's `forge.py gate init` wrote it): the workflow,
# .gitea/workflows/gate.yaml, is the scaffold's text, and it, tools/builder/Dockerfile and the runbook beside it
# name nothing private.
add_test(NAME test_gate COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/test_gate.py")

# --- Labels ------------------------------------------------------------------
#
# What each suite covers (hw/testing.md, items 1-4), for `ctest -L` and tools/check.sh changed, which picks
# the suites a branch's paths choose through tools/test-map.txt. One place: a suite and its labels a line.
# The parts: cpu, bus, machine (the core: a change there runs everything), debug, app (apps/emu), a label a
# device (acia, bridge, console, disk2, dma, es5503, flash, iie, joy, lcd, pia, rtc, sd, serial, sid, sound, usb, via,
# video), backplane (the suite builds machines/backplane.machine, so runs every card on it), and the
# software a suite runs: bios (the kit's ROM), oodos (OODOS 1.0's frozen cards), apple (the owner's Apple IIe
# ROMs and disks), apple1, eater, tools (the tiers' own scripts), and mac (the Mac app's package, apps/mac).
# And one that is a kind, not a part: emu, the emulator's own suites, the ones `full` and `changed` run under
# the sanitizers (never an OODOS, BIOS, Apple-mode or docs suite). The device labels were checked against
# coverage (tools/test_coverage.py, item 7): rerun it when a device or a suite is added. Every CTest entry must
# get a label: configuring fails on one that hasn't.
#
# A split suite's entries all get its labels, and its _cases check `split` too.

set(EMU_TEST_LABELS
    test_cpu_smoke              "emu cpu"
    test_dormann                "emu cpu"
    test_harte                  "emu cpu"
    test_harte65816             "emu cpu65816"
    test_cpu65816               "emu cpu65816"
    test_oo2_proof              "emu oo2 cpu65816 machine serial flash dma sd"
    test_oo2_apple              "oo2 cpu65816 machine iie disk2 dma dp video usb"
    test_oo2_kit_15             "oo2 cpu65816 machine apple iie disk2 serial flash dma dp video usb console sd"
    test_oo2_kit_15_carried     "oo2 cpu65816 machine serial flash dma sd dp video sound usb console"
    test_oo2_kit_16             "oo2 cpu65816 machine bridge flash dma dp video sound sd serial via console usb disk2"
    test_oo2_kit_17             "oo2 cpu65816 machine bridge flash dma dp video sound sd serial via console usb disk2"
    test_oo2_kit_18             "oo2 machine dp video sound"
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
    test_cycle_profiler         "emu debug dma"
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
    test_dp_base                "emu dp"
    test_dpsound                "emu dp oo2 sound machine"
    test_dpvideo                "emu dp oo2 dma machine"
    test_oo2_faults             "emu oo2 cpu65816 machine flash dma dp sd serial via console"
    test_nb_rev6                "emu oo2 bridge machine console via"
    test_nb_muldiv              "emu oo2 bridge machine"
    test_cpu1                   "emu oo2 cpu65816 bridge dma machine"
    test_oo2_irq                "emu oo2 cpu65816 machine"
    test_oo2_diag               "oo2 cpu65816 machine flash dma dp video sound sd serial via console usb disk2"
    test_ooap_scalar            "emu dp ooap"
    test_ooap_fixed             "emu dp ooap"
    test_ooap_jobs              "emu dp ooap"
    test_ooap_gwbasic           "emu dp ooap"
    test_ooap_regs              "emu dp ooap"
    test_ooap_timing            "emu dp ooap"
    test_ooap_2901              "emu ooap"
    test_ooap_2910              "emu ooap"
    test_ooap_engine            "emu ooap"
    test_ooap_overlays          "emu dp ooap"
    test_ooap_lanes             "emu ooap"
    test_ooap_direct            "emu dp ooap"
    test_ooap_diag              "dp oo2 ooap" # no emu: never under the sanitizers, where it times out (2026-12-30)
    test_ooap_monitor           "dp oo2 ooap"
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
    test_test_api               "bios backplane serial usb video sd debug"
    test_capi                   "emu bios backplane usb video sound sd"
    test_mac_sources            "mac"
    test_iie                    "apple iie bios usb video disk2 backplane"
    test_pacing                 "emu app"
    test_app_tty                "emu app apple1 debug pia"
    test_app_debug              "emu app apple1 debug backplane pia"
    test_app_eater              "emu app eater acia debug lcd via"
    test_app_headless           "emu app debug oo2 cpu65816 serial usb video dp"
    test_fetch_fixtures         "tools"
    test_trace_diff             "debug"
    test_mksndfw                "sound tools"
    test_mksndflash             "sound tools"
    test_mkbootsound            "sound tools"
    test_test_map               "tools"
    test_gate                   "tools"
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
