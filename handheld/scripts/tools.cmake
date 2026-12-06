# Optional code-quality tools. Unlike fw/generic-pod (where configure fails without the linters),
# a missing tool only disables its targets, so a bare compiler is enough to build and unit-test.

find_program(CLANG_FORMAT NAMES clang-format)
if(CLANG_FORMAT)
    message(STATUS "clang-format: ${CLANG_FORMAT}")
else()
    message(WARNING "clang-format not found: format/format-check targets do nothing")
endif()

find_program(CPPCHECK NAMES cppcheck)
if(CPPCHECK)
    message(STATUS "cppcheck: ${CPPCHECK}")
    file(GLOB CPPCHECK_INCLUDE_DIRS LIST_DIRECTORIES true ${MODULES_DIR}/*/inc)
    list(APPEND CPPCHECK_INCLUDE_DIRS ${PROJECT_TOP_DIR}/../fw/common)
    set(GLOBAL_CPPCHECK_OPTIONS
        --enable=warning,style,performance,portability
        --std=c11 --error-exitcode=1 --inline-suppr --quiet
        --suppress=missingIncludeSystem
    )
    foreach(DIR ${CPPCHECK_INCLUDE_DIRS})
        list(APPEND GLOBAL_CPPCHECK_OPTIONS -I ${DIR})
    endforeach()
else()
    message(WARNING "cppcheck not found: lint targets do nothing")
endif()
