# Version header from git, regenerated on every build (like pod/fw's version target).
#   mcd_version  INTERFACE library: adds the include dir of the generated mcd_version.h and makes
#                the consumer depend on the 'version' target.

set(MCD_VERSION_DIR ${CMAKE_BINARY_DIR}/generated)
set(MCD_VERSION_HEADER ${MCD_VERSION_DIR}/mcd_version.h)

add_custom_target(version
    COMMAND ${CMAKE_COMMAND} -DOUT=${MCD_VERSION_HEADER} -DSRC_DIR=${PROJECT_TOP_DIR}
            -DVERSION=${PROJECT_VERSION}
            -P ${SCRIPTS_DIR}/gen-version.cmake
    BYPRODUCTS ${MCD_VERSION_HEADER}
    COMMENT "Generating mcd_version.h"
    VERBATIM
)

add_library(mcd_version INTERFACE)
target_include_directories(mcd_version INTERFACE ${MCD_VERSION_DIR})
add_dependencies(mcd_version version)
