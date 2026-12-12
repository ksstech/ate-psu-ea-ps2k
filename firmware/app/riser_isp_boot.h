#ifndef APP_RISER_ISP_BOOT_H_
#define APP_RISER_ISP_BOOT_H_

#include <stdbool.h>
#include <stdint.h>

// RAM-boot embedded custom LPC1315 riser firmware onto CH1/CH2 via UART ISP.
// Automatically falls back to stock Flash boot on any channel that fails ISP.
void riser_isp_boot_all(bool booted_ram[2], uint8_t err_stage[2]);

#endif
