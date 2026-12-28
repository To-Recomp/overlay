# SPDX-License-Identifier: MIT
#
# overlay_core_tests: the manifest parser, the in-place TOML editor and the Instance, on temporary files. No framework:
# CHECK macros (test_util.h). Plus the tools' tests: the sync script against the fixtures.

add_executable(overlay_core_tests
    main.cpp
    toml_tests.cpp
    manifest_tests.cpp
    instance_tests.cpp
    shipped_tests.cpp)
target_link_libraries(overlay_core_tests PRIVATE torecomp_overlay_core)
# toml_edit.h and number_format.h are the core's own headers, not part of its public interface.
target_include_directories(overlay_core_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/core)
target_compile_definitions(overlay_core_tests PRIVATE
    TOREC_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    TOREC_PACKAGING_DIR="${PROJECT_SOURCE_DIR}/packaging")
add_test(NAME overlay_core_tests COMMAND overlay_core_tests)

# tools/sync-manifest.py and tools/manifest-check.sh, on fixtures:
#   synced.json    = unsynced.json merged with both fragments: up to date
#   unsynced.json  : out of date (the check must fail)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    set(_sync ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/sync-manifest.py)
    set(_fragments --fragment ${PROJECT_SOURCE_DIR}/packaging/settings-manifest.json
                   --fragment ${PROJECT_SOURCE_DIR}/packaging/bindings-gamecube.json
                   --fragment ${PROJECT_SOURCE_DIR}/packaging/features-manifest.json)
    add_test(NAME sync_manifest_up_to_date
        COMMAND ${_sync} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/synced.json ${_fragments} --check)
    add_test(NAME sync_manifest_detects_a_stale_manifest
        COMMAND ${_sync} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/unsynced.json ${_fragments} --check)
    set_tests_properties(sync_manifest_detects_a_stale_manifest PROPERTIES WILL_FAIL TRUE)
    # --keep: a game's own `fullscreen` entry survives the merge; without the flag the fragment's replaces it.
    add_test(NAME sync_manifest_keeps_a_games_own_entry
        COMMAND ${_sync} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/kept.json ${_fragments} --keep fullscreen --check)
    add_test(NAME sync_manifest_replaces_without_keep
        COMMAND ${_sync} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/kept.json ${_fragments} --check)
    set_tests_properties(sync_manifest_replaces_without_keep PROPERTIES WILL_FAIL TRUE)
    # Merging into a copy gives exactly the synced fixture (the tool writes, then --check agrees).
    add_test(NAME sync_manifest_writes_what_check_accepts
        COMMAND ${CMAKE_COMMAND}
            -DSYNC=${PROJECT_SOURCE_DIR}/tools/sync-manifest.py
            -DPYTHON=${Python3_EXECUTABLE}
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/unsynced.json
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/synced.json
            -DFRAGMENT_DIR=${PROJECT_SOURCE_DIR}/packaging
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/sync_work
            -P ${CMAKE_CURRENT_SOURCE_DIR}/sync_roundtrip.cmake)
    # A console whose runtime lacks a feature leaves its row out: --skip.
    add_test(NAME sync_manifest_emulation_fragment_with_skip
        COMMAND ${_sync} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/emulation.json
                --fragment ${PROJECT_SOURCE_DIR}/packaging/emulation-manifest.json --skip emu_language --check)
    add_test(NAME sync_manifest_emulation_fragment_without_skip_is_stale
        COMMAND ${_sync} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/emulation.json
                --fragment ${PROJECT_SOURCE_DIR}/packaging/emulation-manifest.json --check)
    set_tests_properties(sync_manifest_emulation_fragment_without_skip_is_stale PROPERTIES WILL_FAIL TRUE)
endif()

find_program(BASH_PROGRAM bash)
if(BASH_PROGRAM AND Python3_Interpreter_FOUND)
    add_test(NAME manifest_check_script
        COMMAND ${BASH_PROGRAM} ${PROJECT_SOURCE_DIR}/tools/manifest-check.sh
                --bindings ${PROJECT_SOURCE_DIR}/packaging/bindings-gamecube.json
                --fragment ${PROJECT_SOURCE_DIR}/packaging/features-manifest.json
                ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/synced.json)
endif()
