#ifndef UPDATER_ABI_H_
#define UPDATER_ABI_H_

#include "chip.h"
#include <stdbool.h>
#include <stdint.h>

// Resident Mini-Updater in blank LPC1752 Sectors 11..13 (12 KB)
#define UPDATER_BASE        0x0000B000UL
#define UPDATER_SIZE        0x00003000UL
#define UPDATER_START_SEC   11U
#define UPDATER_END_SEC     13U
#define UPDATER_MAGIC       0x55504431UL // "UPD1" stored at 0xB01C (vector slot 7)

// Application window in Sectors 2..10 (36 KB, matching factory PS2000T)
#define APP_BASE            0x00002000UL
#define APP_MAX_SIZE        0x00009000UL
#define APP_START_SEC       2U
#define APP_END_SEC         10U

// Reset-persistent mailbox in LPC_RTC general-purpose registers (preserved across WDT/SYSRESETREQ)
#define BOOT_MAGIC_UPDATER  0xB007DA7AUL
#define BOOT_MAGIC_FAULT    0xFA017BADUL
#define BOOT_MAGIC_NONE     0x00000000UL

static inline bool updater_is_present(void) {
    volatile uint32_t *volatile p = (volatile uint32_t *)(uintptr_t)(UPDATER_BASE + 0x1CUL);
    return (*p == UPDATER_MAGIC);
}

static inline void updater_jump_now(uint32_t reason_magic) {
    __disable_irq();
    // Disconnect SysTick and clear all NVIC interrupts
    SysTick->CTRL = 0;
    for (uint32_t i = 0; i < 2; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFUL;
        NVIC->ICPR[i] = 0xFFFFFFFFUL;
    }
    LPC_RTC->GPREG[0] = reason_magic;
    volatile uint32_t *volatile vt = (volatile uint32_t *)(uintptr_t)UPDATER_BASE;
    uint32_t msp   = vt[0];
    uint32_t entry = vt[1];
    SCB->VTOR = UPDATER_BASE;
    __DSB();
    __ISB();
    __asm volatile(
        "msr msp, %0 \n"
        "bx  %1      \n"
        :
        : "r"(msp), "r"(entry)
    );
    while (1) {}
}

#endif
