# Generic C module
## Included by the top-level CMakeLists.txt; each modules/<name>/<name>.cmake calls
## create_module_targets(). Layout: src/<name>.c, inc/<name>.h, test/test_<name>.c.
##
## Creates:
##   <name>              static library (PUBLIC include dir inc/), built for host and target
##   test_<name>         unit-test executable + CTest test <name>          (host build only)
##   test-<name>         build and run the module's unit test               (host build only)
##   format-<name>       clang-format the module's files in place
##   format-check-<name> fail if clang-format would change anything
##   lint-<name>         cppcheck the module's sources
function(create_module_targets)

    set(options)
    set(oneValueArgs MODULE_NAME MODULE_DIR)
    set(multiValueArgs SOURCES DEPENDS TESTS TEST_DEPENDS)
    cmake_parse_arguments(ARG "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if(NOT ARG_MODULE_NAME)
        message(FATAL_ERROR "MODULE_NAME is required")
    endif()
    if(NOT ARG_MODULE_DIR)
        message(FATAL_ERROR "MODULE_DIR is required")
    endif()
    set(fNAME ${ARG_MODULE_NAME})
    set(fDIR ${ARG_MODULE_DIR})

    # Library
    if(ARG_SOURCES)
        add_library(${fNAME} STATIC ${ARG_SOURCES})
        target_include_directories(${fNAME} PUBLIC ${fDIR}/inc)
        target_link_libraries(${fNAME} PUBLIC ${ARG_DEPENDS} PRIVATE mcd_warnings)
    else()
        add_library(${fNAME} INTERFACE)
        target_include_directories(${fNAME} INTERFACE ${fDIR}/inc)
        target_link_libraries(${fNAME} INTERFACE ${ARG_DEPENDS})
    endif()
    message(STATUS "Module '${fNAME}': ${ARG_SOURCES}")

    set_property(GLOBAL APPEND PROPERTY MCD_MODULES ${fNAME})

    # Files owned by the module, for format/lint
    file(GLOB fHEADERS ${fDIR}/inc/*.h)
    set(fFILES ${ARG_SOURCES} ${fHEADERS} ${ARG_TESTS})

    # Unit tests (host only)
    if(MCD_BUILD_TESTS AND ARG_TESTS)
        add_executable(test_${fNAME} ${ARG_TESTS})
        target_link_libraries(test_${fNAME} PRIVATE ${fNAME} mcd_test ${ARG_TEST_DEPENDS} mcd_warnings)
        add_test(NAME ${fNAME} COMMAND test_${fNAME})
        add_custom_target(test-${fNAME}
            COMMAND test_${fNAME}
            DEPENDS test_${fNAME}
            COMMENT "Running unit tests for ${fNAME}"
            VERBATIM
        )
    else()
        add_custom_target(test-${fNAME}
            COMMAND ${CMAKE_COMMAND} -E echo "No unit tests for ${fNAME} in this build."
        )
    endif()

    # Format
    if(CLANG_FORMAT)
        add_custom_target(format-${fNAME}
            COMMAND ${CLANG_FORMAT} -i --style=file ${fFILES}
            WORKING_DIRECTORY ${fDIR}
            COMMENT "clang-format ${fNAME}"
            VERBATIM
        )
        add_custom_target(format-check-${fNAME}
            COMMAND ${CLANG_FORMAT} --dry-run --Werror --style=file ${fFILES}
            WORKING_DIRECTORY ${fDIR}
            COMMENT "clang-format check ${fNAME}"
            VERBATIM
        )
    else()
        add_custom_target(format-${fNAME})
        add_custom_target(format-check-${fNAME})
    endif()

    # Lint
    if(CPPCHECK AND ARG_SOURCES)
        add_custom_target(lint-${fNAME}
            COMMAND ${CPPCHECK} ${GLOBAL_CPPCHECK_OPTIONS} ${ARG_SOURCES}
            WORKING_DIRECTORY ${fDIR}
            COMMENT "cppcheck ${fNAME}"
            VERBATIM
        )
    else()
        add_custom_target(lint-${fNAME})
    endif()

endfunction()
