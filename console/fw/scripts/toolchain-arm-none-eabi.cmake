# Cross toolchain: GNU Arm Embedded (arm-none-eabi-gcc), Cortex-M4F.
# The compiler is found on PATH, or under ARM_TOOLCHAIN_DIR (cache var or environment), e.g.
#   make build ARM_TOOLCHAIN_DIR=/opt/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi/bin

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT ARM_TOOLCHAIN_DIR AND DEFINED ENV{ARM_TOOLCHAIN_DIR})
    set(ARM_TOOLCHAIN_DIR $ENV{ARM_TOOLCHAIN_DIR})
endif()
set(ARM_TOOLCHAIN_DIR "${ARM_TOOLCHAIN_DIR}" CACHE PATH "Directory holding arm-none-eabi-gcc")

find_program(ARM_GCC arm-none-eabi-gcc HINTS ${ARM_TOOLCHAIN_DIR} REQUIRED)
get_filename_component(ARM_BIN_DIR ${ARM_GCC} DIRECTORY)
set(TOOL_PREFIX ${ARM_BIN_DIR}/arm-none-eabi-)

set(CMAKE_C_COMPILER ${TOOL_PREFIX}gcc)
set(CMAKE_ASM_COMPILER ${TOOL_PREFIX}gcc)
set(CMAKE_OBJCOPY ${TOOL_PREFIX}objcopy CACHE FILEPATH "")
set(CMAKE_SIZE ${TOOL_PREFIX}size CACHE FILEPATH "")

set(MCU_FLAGS "-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard")
set(CMAKE_C_FLAGS_INIT "${MCU_FLAGS} -ffunction-sections -fdata-sections")
set(CMAKE_ASM_FLAGS_INIT "${MCU_FLAGS} -x assembler-with-cpp")
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "${MCU_FLAGS} -Wl,--gc-sections -Wl,--print-memory-usage --specs=nano.specs --specs=nosys.specs")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# Board to build for (bsp/<board>/)
set(MCD_PLATFORM nucleo_f429zi)
