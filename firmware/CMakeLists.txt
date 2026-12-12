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

# Stage 3.0: Resident Mini-Updater at 0xB000..0xDFFF (Sectors 11..13, 12 KB)
add_executable(updater.elf
    updater/startup_updater.c
    dumper/sysinit.c
    dumper/lcd_status.c
    updater/usb_desc_upd.c
    updater/usb_cdc_upd.c
    updater/main.c
)
target_include_directories(updater.elf PRIVATE
    common
    dumper
    updater
    "${UE_FRONT_DIR}"
)
target_link_libraries(updater.elf PRIVATE
    lpc175x_hal
    "${LPC17_DIR}/libs/libusbd_175x_6x_lib.a"
)
target_link_options(updater.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -Os
    -Wl,--gc-sections
    --specs=nano.specs
    --specs=nosys.specs
    -T "${CMAKE_SOURCE_DIR}/ld/lpc1752_updater.ld"
    -Wl,-Map=${CMAKE_BINARY_DIR}/updater.map
)
add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/updater.bin
    DEPENDS updater.elf
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:updater.elf> ${CMAKE_BINARY_DIR}/updater.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:updater.elf>
    COMMAND python "${CMAKE_SOURCE_DIR}/../tools/verify_bin.py" --updater "${CMAKE_BINARY_DIR}/updater.bin"
    COMMENT "Generating and verifying 0xB000 updater.bin"
)
add_custom_target(updater_bin ALL DEPENDS ${CMAKE_BINARY_DIR}/updater.bin)

# Stage 3.0: One-time PS2000T installer that flashes updater.bin into 0xB000..0xDFFF and boots it
add_executable(updater_installer.elf
    dumper/startup_lpc1752.c
    dumper/sysinit.c
    dumper/lcd_status.c
    updater_installer/updater_blob.S
    updater_installer/main.c
)
add_dependencies(updater_installer.elf updater_bin)
set_source_files_properties(updater_installer/updater_blob.S PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/updater.bin"
    COMPILE_DEFINITIONS "UPDATER_BIN_PATH=\"${CMAKE_BINARY_DIR}/updater.bin\""
)
target_include_directories(updater_installer.elf PRIVATE
    common
    dumper
    "${UE_FRONT_DIR}"
)
target_link_libraries(updater_installer.elf PRIVATE lpc175x_hal)
target_link_options(updater_installer.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -Os
    -Wl,--gc-sections
    --specs=nano.specs
    --specs=nosys.specs
    -T "${CMAKE_SOURCE_DIR}/ld/lpc1752_app.ld"
    -Wl,-Map=${CMAKE_BINARY_DIR}/updater_installer.map
)
add_custom_command(TARGET updater_installer.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:updater_installer.elf> ${CMAKE_BINARY_DIR}/updater_installer.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:updater_installer.elf>
    COMMAND python "${CMAKE_SOURCE_DIR}/../tools/verify_bin.py" "${CMAKE_BINARY_DIR}/updater_installer.bin"
    COMMENT "Generating and verifying updater_installer.bin for PS2000T"
)

# Stage 3.1+: Open Front-Panel Firmware (bare-metal, <= 36 KB)
set(RISER_BIN "${CMAKE_SOURCE_DIR}/../build/riser/riser_open.bin")
add_executable(ps2342_open.elf
    app/startup_app.c
    dumper/sysinit.c
    app/usb_desc_app.c
    app/usb_cdc_app.c
    app/display.c
    app/keypad.c
    app/nvm_store.c
    app/riser_blob.S
    app/riser_isp_boot.c
    app/riser_link.c
    app/scpi.c
    app/main.c
)
set_source_files_properties(app/riser_blob.S PROPERTIES
    OBJECT_DEPENDS "${RISER_BIN}"
    COMPILE_DEFINITIONS "RISER_BIN_PATH=\"${RISER_BIN}\""
)
target_include_directories(ps2342_open.elf PRIVATE
    common
    app
    dumper
    "${UE_FRONT_DIR}"
)
target_link_libraries(ps2342_open.elf PRIVATE
    lpc175x_hal
    "${LPC17_DIR}/libs/libusbd_175x_6x_lib.a"
)
target_link_options(ps2342_open.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -Os
    -Wl,--gc-sections
    --specs=nano.specs
    --specs=nosys.specs
    -T "${CMAKE_SOURCE_DIR}/ld/lpc1752_app.ld"
    -Wl,-Map=${CMAKE_BINARY_DIR}/ps2342_open.map
)
add_custom_command(TARGET ps2342_open.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:ps2342_open.elf> ${CMAKE_BINARY_DIR}/ps2342_open.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:ps2342_open.elf>
    COMMAND python "${CMAKE_SOURCE_DIR}/../tools/verify_bin.py" "${CMAKE_BINARY_DIR}/ps2342_open.bin"
    COMMENT "Generating and verifying ps2342_open.bin"
)
