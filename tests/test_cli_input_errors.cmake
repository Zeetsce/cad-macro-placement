cmake_minimum_required(VERSION 3.20)

string(RANDOM LENGTH 12 suffix)
set(output "${CMAKE_CURRENT_BINARY_DIR}/rejected-${suffix}.json")
set(svg "${CMAKE_CURRENT_BINARY_DIR}/rejected-${suffix}.svg")

foreach(format IN ITEMS text json)
    execute_process(COMMAND "${EXE}" --input "${INPUT}" --output "${output}"
        --svg "${svg}" --error-format "${format}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status STREQUAL "1" OR EXISTS "${output}" OR EXISTS "${svg}"
            OR stdout MATCHES "\\[2/5\\]|Running evolutionary placement")
        message(FATAL_ERROR "Invalid input reached the placement stage (${format}, exit ${status})\n${stdout}\n${stderr}")
    endif()

    if(format STREQUAL "text")
        string(REGEX MATCHALL "\\[ERROR\\]" diagnostics "${stderr}")
        list(LENGTH diagnostics count)
        if(NOT count EQUAL 19 OR NOT stderr MATCHES "19 errors found. Placement was not started")
            message(FATAL_ERROR "Incomplete text report\n${stderr}")
        endif()
    else()
        string(JSON count LENGTH "${stderr}" errors)
        string(JSON first GET "${stderr}" error)
        string(JSON first_in_list GET "${stderr}" errors 0)
        string(JSON last_field GET "${stderr}" errors 18 field)
        if(NOT count EQUAL 19 OR NOT first STREQUAL first_in_list OR NOT last_field STREQUAL "ga_params.crossover_type")
            message(FATAL_ERROR "Incomplete JSON report\n${stderr}")
        endif()
    endif()
endforeach()

message(STATUS "Both CLI formats reported all 19 errors. Exit code 1, no JSON or SVG output.")
