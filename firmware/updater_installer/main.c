#include "chip.h"
#include "stopwatch.h"
#include "board_pins.h"
#include "lcd_status.h"
#include "updater_abi.h"
#include <string.h>

extern const uint8_t updater_blob_start[];
extern const uint8_t updater_blob_end[];

typedef void (*iap_fn_t)(uint32_t cmd[5], uint32_t res[5]);
#define IAP_ROM ((iap_fn_t)0x1FFF1FF1UL)

static uint8_t s_page[256] __attribute__((aligned(4)));

static uint32_t iap_locked(uint32_t cmd[5], uint32_t res[5]) {
    __disable_irq();
    IAP_ROM(cmd, res);
    __enable_irq();
    return res[0];
}

static bool flash_matches(uint32_t dst, const uint8_t *src, uint32_t len) {
    const volatile uint8_t *fl = (const volatile uint8_t *)(uintptr_t)dst;
    for (uint32_t i = 0; i < len; i++) {
        if (fl[i] != src[i]) return false;
    }
    return true;
}

static void fail_halt(const char *msg) {
    lcd_show("InStALL ", msg);
    while (1) {
        led_tracking(true);  delay_ms(100);
        led_tracking(false); delay_ms(100);
    }
}

int main(void) {
    SystemCoreClockUpdate();
    uint32_t cclk_khz = SystemCoreClock / 1000U;
    SysTick_Config(SystemCoreClock / 1000U);

    // Safe hardware state: HC244#2 enables low, risers held in reset
    LPC_GPIO[0].DIR = PORT0_DIR_MASK;
    LPC_GPIO[0].CLR = PORT0_DIR_MASK;
    LPC_GPIO[1].DIR = PORT1_DIR_MASK;
    LPC_GPIO[4].DIR = PORT4_DIR_MASK;
    riser_isp(0, true);  riser_reset(0, false);
    riser_isp(1, true);  riser_reset(1, false);
    led_tracking(true);

    StopWatch_Init();
    lcd_init();
    lcd_show("InStALL ", "ChECk   ");

    // Verify target MCU is LPC1752 (64 KB Flash)
    uint32_t cmd[5] = {54, 0, 0, 0, 0}, res[5] = {0};
    if (iap_locked(cmd, res) != 0 || res[1] != 0x25001121UL) {
        fail_halt("Err PId ");
    }

    uint32_t blob_len = (uint32_t)(updater_blob_end - updater_blob_start);
    if (blob_len < 0x100U || blob_len > UPDATER_SIZE) {
        fail_halt("Err SIZE");
    }
    uint32_t blob_magic = 0;
    memcpy(&blob_magic, updater_blob_start + 0x1C, 4);
    if (blob_magic != UPDATER_MAGIC) {
        fail_halt("Err MAG ");
    }

    // Install into blank Sectors 11..13 (0xB000..0xDFFF) unless already identical
    if (!flash_matches(UPDATER_BASE, updater_blob_start, blob_len)) {
        lcd_show("InStALL ", "ErASE   ");
        for (uint32_t sec = UPDATER_START_SEC; sec <= UPDATER_END_SEC; sec++) {
            cmd[0] = 50; cmd[1] = sec; cmd[2] = sec; cmd[3] = 0; cmd[4] = 0;
            if (iap_locked(cmd, res) != 0) fail_halt("Err PrEP");
            cmd[0] = 52; cmd[1] = sec; cmd[2] = sec; cmd[3] = cclk_khz; cmd[4] = 0;
            if (iap_locked(cmd, res) != 0) fail_halt("Err ErAS");
        }

        lcd_show("InStALL ", "PrOG    ");
        for (uint32_t off = 0; off < blob_len; off += 256U) {
            uint32_t n = (blob_len - off > 256U) ? 256U : (blob_len - off);
            memset(s_page, 0xFF, 256);
            memcpy(s_page, updater_blob_start + off, n);
            uint32_t addr = UPDATER_BASE + off;
            uint32_t sec  = addr >> 12;
            if (sec < UPDATER_START_SEC || sec > UPDATER_END_SEC) fail_halt("Err SEC ");

            cmd[0] = 50; cmd[1] = sec; cmd[2] = sec; cmd[3] = 0; cmd[4] = 0;
            if (iap_locked(cmd, res) != 0) fail_halt("Err PrP2");
            cmd[0] = 51; cmd[1] = addr; cmd[2] = (uint32_t)(uintptr_t)s_page;
            cmd[3] = 256; cmd[4] = cclk_khz;
            if (iap_locked(cmd, res) != 0) fail_halt("Err Wr  ");
        }

        if (!flash_matches(UPDATER_BASE, updater_blob_start, blob_len)) {
            fail_halt("Err UEr ");
        }
    }

    lcd_show("InStALL ", "dOnE    ");
    delay_ms(400);
    updater_jump_now(BOOT_MAGIC_UPDATER);
    while (1) {}
}
