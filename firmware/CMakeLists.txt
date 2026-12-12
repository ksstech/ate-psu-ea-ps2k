cmake_minimum_required(VERSION 3.20)
project(ate_psu_ea_ps2k C ASM)

set(REF_DIR "${CMAKE_SOURCE_DIR}/../reference/EA-PS2000B-open-firmware")
set(LPC17_DIR "${REF_DIR}/lpc_chip_175x_6x")
set(UE_FRONT_DIR "${REF_DIR}/ps2k-front/src")

# Minimal LPCOpen 2.10 driver subset for LPC1752
add_library(lpc175x_hal STATIC
    "${LPC17_DIR}/src/chip_17xx_40xx.c"
    "${LPC17_DIR}/src/clock_17xx_40xx.c"
    "${LPC17_DIR}/src/gpio_17xx_40xx.c"
    "${LPC17_DIR}/src/iocon_17xx_40xx.c"
    "${LPC17_DIR}/src/stopwatch_17xx_40xx.c"
    "${LPC17_DIR}/src/sysctl_17xx_40xx.c"
    "${LPC17_DIR}/src/sysinit_17xx_40xx.c"
    "${LPC17_DIR}/src/timer_17xx_40xx.c"
    "${LPC17_DIR}/src/uart_17xx_40xx.c"
)
target_include_directories(lpc175x_hal PUBLIC
    "${LPC17_DIR}/inc"
    "${LPC17_DIR}/inc/usbd"
)
target_compile_definitions(lpc175x_hal PUBLIC
    __LPC17XX__
    CORE_M3
    NO_BOARD_LIB
)
target_compile_options(lpc175x_hal PUBLIC
    -mcpu=cortex-m3
    -mthumb
    -Os
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wno-unused-parameter
)

# Stage 1: Read-only Flash & Riser Backup / Diagnostic Dumper
add_executable(dumper.elf
    dumper/startup_lpc1752.c
    dumper/sysinit.c
    dumper/lcd_status.c
    dumper/usb_desc.c
    dumper/usb_cdc.c
    dumper/riser_if.c
    dumper/main.c
)
target_include_directories(dumper.elf PRIVATE
    dumper
    "${UE_FRONT_DIR}"
)
target_link_libraries(dumper.elf PRIVATE
    lpc175x_hal
    "${LPC17_DIR}/libs/libusbd_175x_6x_lib.a"
)
target_link_options(dumper.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -Os
    -Wl,--gc-sections
    --specs=nano.specs
    --specs=nosys.specs
    -T "${CMAKE_SOURCE_DIR}/ld/lpc1752_app.ld"
    -Wl,-Map=${CMAKE_BINARY_DIR}/dumper.map
)

add_custom_command(TARGET dumper.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:dumper.elf> ${CMAKE_BINARY_DIR}/dumper.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:dumper.elf>
    COMMAND python "${CMAKE_SOURCE_DIR}/../tools/verify_bin.py" "${CMAKE_BINARY_DIR}/dumper.bin"
    COMMENT "Generating and verifying dumper.bin for PS2000T"
)
