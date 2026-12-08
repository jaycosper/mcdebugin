# CMSIS core + ST STM32F4 device headers, startup and system files, fetched at configure time.
# Sources are cached in console/fw/.deps/ (git-ignored) so 'make clean' does not re-download them.
# Offline: point FETCHCONTENT_SOURCE_DIR_CMSIS_CORE / FETCHCONTENT_SOURCE_DIR_CMSIS_DEVICE_F4 at
# existing checkouts (e.g. from STM32CubeF4's Drivers/CMSIS).
#
#   cmsis_f4  INTERFACE library: include dirs (as SYSTEM, so vendor headers don't trip -Werror)
#             and the device define. Also sets CMSIS_DEVICE_F4_DIR for startup/system sources.

include(FetchContent)
if(NOT FETCHCONTENT_BASE_DIR OR FETCHCONTENT_BASE_DIR STREQUAL "${CMAKE_BINARY_DIR}/_deps")
    set(FETCHCONTENT_BASE_DIR ${PROJECT_TOP_DIR}/.deps CACHE PATH "" FORCE)
endif()

# SOURCE_SUBDIR points at a directory without a CMakeLists.txt: populate only, no add_subdirectory.
FetchContent_Declare(cmsis_core
    GIT_REPOSITORY https://github.com/ARM-software/CMSIS_5.git
    GIT_TAG 5.9.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _no_cmake_
)
FetchContent_Declare(cmsis_device_f4
    GIT_REPOSITORY https://github.com/STMicroelectronics/cmsis_device_f4.git
    GIT_TAG v2.6.10
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _no_cmake_
)
FetchContent_MakeAvailable(cmsis_core cmsis_device_f4)

set(CMSIS_CORE_DIR ${cmsis_core_SOURCE_DIR}/CMSIS/Core/Include)
set(CMSIS_DEVICE_F4_DIR ${cmsis_device_f4_SOURCE_DIR})

add_library(cmsis_f4 INTERFACE)
target_include_directories(cmsis_f4 SYSTEM INTERFACE ${CMSIS_CORE_DIR} ${CMSIS_DEVICE_F4_DIR}/Include)
