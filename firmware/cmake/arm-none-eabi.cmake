# ARM Cortex-M3 bare-metal toolchain file for arm-none-eabi-gcc
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(TOOLCHAIN_PREFIX arm-none-eabi-)

find_program(ARM_GCC_PATH "${TOOLCHAIN_PREFIX}gcc"
    PATHS
        "C:/Program Files (x86)/Arm GNU Toolchain arm-none-eabi/14.2 rel1/bin"
        "C:/Program Files/Arm GNU Toolchain arm-none-eabi/14.2 rel1/bin"
)
if(NOT ARM_GCC_PATH)
    message(FATAL_ERROR "arm-none-eabi-gcc not found. Add it to PATH or install Arm GNU Toolchain.")
endif()
get_filename_component(TOOLCHAIN_BIN_DIR "${ARM_GCC_PATH}" DIRECTORY)

if(CMAKE_HOST_WIN32)
    set(TOOLCHAIN_EXT ".exe")
else()
    set(TOOLCHAIN_EXT "")
endif()

set(CMAKE_C_COMPILER   "${TOOLCHAIN_BIN_DIR}/${TOOLCHAIN_PREFIX}gcc${TOOLCHAIN_EXT}")
set(CMAKE_ASM_COMPILER "${TOOLCHAIN_BIN_DIR}/${TOOLCHAIN_PREFIX}gcc${TOOLCHAIN_EXT}")
set(CMAKE_OBJCOPY      "${TOOLCHAIN_BIN_DIR}/${TOOLCHAIN_PREFIX}objcopy${TOOLCHAIN_EXT}")
set(CMAKE_OBJDUMP      "${TOOLCHAIN_BIN_DIR}/${TOOLCHAIN_PREFIX}objdump${TOOLCHAIN_EXT}")
set(CMAKE_SIZE         "${TOOLCHAIN_BIN_DIR}/${TOOLCHAIN_PREFIX}size${TOOLCHAIN_EXT}")

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
