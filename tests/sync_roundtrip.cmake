# SPDX-License-Identifier: MIT
#
# ctest script: tools/sync-manifest.py writes into a copy of a manifest, and the copy equals the expected one
# byte for byte; a second run changes nothing (idempotent).
# Arguments: SYNC PYTHON SOURCE EXPECTED FRAGMENT_DIR WORK
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy "${SOURCE}" "${WORK}/game.json" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "cannot copy ${SOURCE}")
endif()

set(_args "${WORK}/game.json" --fragment "${FRAGMENT_DIR}/settings-manifest.json" --fragment "${FRAGMENT_DIR}/bindings-gamecube.json" --fragment "${FRAGMENT_DIR}/features-manifest.json")

execute_process(COMMAND "${PYTHON}" "${SYNC}" ${_args} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "sync-manifest.py failed (${_rc}): ${_out}${_err}")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${WORK}/game.json" "${EXPECTED}" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "the merged manifest differs from ${EXPECTED}")
endif()

execute_process(COMMAND "${PYTHON}" "${SYNC}" ${_args} --check RESULT_VARIABLE _rc ERROR_VARIABLE _err)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "a second run still finds the manifest out of date: ${_err}")
endif()
