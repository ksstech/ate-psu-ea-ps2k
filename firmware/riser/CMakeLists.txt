cmake_minimum_required(VERSION 3.20)
project(ps2342_riser C ASM)

set(REF_DIR "${CMAKE_SOURCE_DIR}/../../reference/EA-PS2000B-open-firmware")
set(LPC13_DIR "${REF_DIR}/lpc_chip_13xx")
set(UE_RISER_DIR "${REF_DIR}/ps2k-riser/src")

add_library(lpc13xx_hal STATIC
    "${LPC13_DIR}/src/adc_13xx.c"
    "${LPC13_DIR}/src/chip_13xx.c"
    "${LPC13_DIR}/src/clock_13xx.c"
    "${LPC13_DIR}/src/flash_13xx.c"
    "${LPC13_DIR}/src/sysctl_13xx.c"
    "${LPC13_DIR}/src/sysinit_13xx.c"
    "${LPC13_DIR}/src/timer_13xx.c"
    "${LPC13_DIR}/src/uart_13xx.c"
)
target_include_directories(lpc13xx_hal PUBLIC "${LPC13_DIR}/inc")
target_compile_definitions(lpc13xx_hal PUBLIC
    __LPC13XX__
    CORE_M3
    NO_BOARD_LIB
)
target_compile_options(lpc13xx_hal PUBLIC
    -mcpu=cortex-m3
    -mthumb
    -Os
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wno-unused-parameter
)

add_executable(riser_open.elf
    startup_riser.c
    main.c
)
target_include_directories(riser_open.elf PRIVATE "${UE_RISER_DIR}")
target_link_libraries(riser_open.elf PRIVATE lpc13xx_hal)
target_link_options(riser_open.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -Os
    -Wl,--gc-sections
    -Wl,--no-warn-rwx-segments
    --specs=nano.specs
    --specs=nosys.specs
    -T "${CMAKE_SOURCE_DIR}/lpc1315_ram.ld"
    -Wl,-Map=${CMAKE_BINARY_DIR}/riser_open.map
)
add_custom_command(TARGET riser_open.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:riser_open.elf> ${CMAKE_BINARY_DIR}/riser_open.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:riser_open.elf>
    COMMENT "Generating RAM-bootable LPC1315 riser_open.bin"
)

add_executable(riser_open_flash.elf
    startup_riser.c
    main.c
)
target_compile_definitions(riser_open_flash.elf PRIVATE RISER_FLASH_BUILD)
target_include_directories(riser_open_flash.elf PRIVATE "${UE_RISER_DIR}")
target_link_libraries(riser_open_flash.elf PRIVATE lpc13xx_hal)
target_link_options(riser_open_flash.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -Os
    -Wl,--gc-sections
    -Wl,--no-warn-rwx-segments
    --specs=nano.specs
    --specs=nosys.specs
    -T "${CMAKE_SOURCE_DIR}/lpc1315_flash.ld"
    -Wl,-Map=${CMAKE_BINARY_DIR}/riser_open_flash.map
)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(TARGET riser_open_flash.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:riser_open_flash.elf> ${CMAKE_BINARY_DIR}/riser_open_flash.raw.bin
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/../../tools/patch_lpc1315_flash.py"
            ${CMAKE_BINARY_DIR}/riser_open_flash.raw.bin ${CMAKE_BINARY_DIR}/riser_open_flash.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:riser_open_flash.elf>
    COMMENT "Generating & auditing Flash-bootable LPC1315 riser_open_flash.bin"
)
