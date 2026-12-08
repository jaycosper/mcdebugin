# Compiler options shared by all project code (not vendor code).
#   mcd_warnings  INTERFACE library: warnings as errors; link PRIVATE into every project target.
# Host builds also get sanitizers (MCD_SANITIZE, default ON) so unit tests catch memory and UB bugs.

add_library(mcd_warnings INTERFACE)
target_compile_options(mcd_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Werror
    -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wdouble-promotion -Wformat=2
)

if(MCD_PLATFORM STREQUAL "host")
    option(MCD_SANITIZE "Build host code with address and undefined-behaviour sanitizers" ON)
    if(MCD_SANITIZE)
        add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                            -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    endif()
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Debug)
    endif()
else()
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE RelWithDebInfo)
    endif()
endif()
