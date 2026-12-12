#include "chip.h"
#include "stopwatch.h"
#include "board_pins.h"
#include "lcd_status.h"
#include "usb_cdc.h"
#include "updater_abi.h"
#include <string.h>

extern void usb_cdc_disconnect(void);

typedef void (*iap_fn_t)(uint32_t cmd[5], uint32_t res[5]);
#define IAP_ROM ((iap_fn_t)0x1FFF1FF1UL)

static uint32_t s_cclk_khz = 96000;
static uint8_t  s_page_buf[256] __attribute__((aligned(4)));
static char     s_cmd_line[600];

static uint16_t crc16_ccitt(const uint8_t *buf, uint32_t len) {
    uint16_t crc = 0xFFFF;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)buf[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static uint32_t crc32_flash(uint32_t addr, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return ~crc;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static bool parse_hex32(const char *s, uint32_t *out) {
    if (!s || !s[0]) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!s[0]) return false;
    uint32_t v = 0;
    while (*s && *s != ' ') {
        int d = hex_val(*s++);
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    *out = v;
    return true;
}

static const char *next_tok(const char *s) {
    while (*s && *s != ' ') s++;
    while (*s == ' ') s++;
    return s;
}

static uint32_t iap_call_locked(uint32_t cmd[5], uint32_t res[5]) {
    __disable_irq();
    IAP_ROM(cmd, res);
    __enable_irq();
    return res[0];
}

static bool iap_erase_app_sectors(void) {
    // Strictly restricted to Sectors 2..10 (0x2000..0xAFFF)
    for (uint32_t sec = APP_START_SEC; sec <= APP_END_SEC; sec++) {
        uint32_t cmd[5] = {50, sec, sec, 0, 0}, res[5] = {0};
        if (iap_call_locked(cmd, res) != 0) return false;
        cmd[0] = 52; cmd[1] = sec; cmd[2] = sec; cmd[3] = s_cclk_khz; cmd[4] = 0;
        if (iap_call_locked(cmd, res) != 0) return false;
    }
    return true;
}

static bool iap_write_page256(uint32_t addr, const uint8_t buf[256]) {
    // Enforce hard boundary: strictly 0x2000..0xAF00, 256-byte aligned
    if (addr < APP_BASE || addr > (APP_BASE + APP_MAX_SIZE - 256U) || (addr & 0xFFU)) {
        return false;
    }
    uint32_t sec = addr >> 12;
    if (sec < APP_START_SEC || sec > APP_END_SEC) return false;

    uint32_t cmd[5] = {50, sec, sec, 0, 0}, res[5] = {0};
    if (iap_call_locked(cmd, res) != 0) return false;

    cmd[0] = 51;
    cmd[1] = addr;
    cmd[2] = (uint32_t)(uintptr_t)buf;
    cmd[3] = 256;
    cmd[4] = s_cclk_khz;
    if (iap_call_locked(cmd, res) != 0) return false;

    // Immediate readback verification
    const volatile uint8_t *fl = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t i = 0; i < 256; i++) {
        if (fl[i] != buf[i]) return false;
    }
    return true;
}

static bool app_header_valid(void) {
    const volatile uint32_t *vt = (const volatile uint32_t *)(uintptr_t)APP_BASE;
    uint32_t w0 = vt[0];
    uint32_t w1 = vt[1];
    // w0 = MSP in LPC1752 SRAM
    if (w0 < 0x10000100UL || w0 > 0x10004000UL) return false;
    // Custom app trampoline (0xF018F8DF) or stock V3.02 Thumb reset vector in 0x2000..0xAFFF
    if (w1 == 0xF018F8DFUL) {
        uint32_t w8 = vt[8];
        return ((w8 & 1U) && w8 >= APP_BASE && w8 < (APP_BASE + APP_MAX_SIZE));
    }
    return ((w1 & 1U) && w1 >= APP_BASE && w1 < (APP_BASE + APP_MAX_SIZE));
}

static void cmd_info(void) {
    usb_cdc_puts("UPDATER_BASE: 0x"); usb_cdc_put_hex32(UPDATER_BASE); usb_cdc_puts("\r\n");
    usb_cdc_puts("APP_BASE: 0x");     usb_cdc_put_hex32(APP_BASE);     usb_cdc_puts("\r\n");
    usb_cdc_puts("APP_MAX_SIZE: ");   usb_cdc_put_u32(APP_MAX_SIZE);   usb_cdc_puts("\r\n");
    usb_cdc_puts("APP_VALID: ");      usb_cdc_puts(app_header_valid() ? "1\r\n" : "0\r\n");
    usb_cdc_puts("GPREG0: 0x");       usb_cdc_put_hex32(LPC_RTC->GPREG[0]); usb_cdc_puts("\r\n");
    usb_cdc_puts("GPREG1: 0x");       usb_cdc_put_hex32(LPC_RTC->GPREG[1]); usb_cdc_puts("\r\n");
    usb_cdc_puts("OK\r\n");
}

static void cmd_flash_write(const char *args) {
    uint32_t addr = 0, rx_crc = 0;
    const char *hex_tok = next_tok(args);
    const char *crc_tok = next_tok(hex_tok);
    if (!parse_hex32(args, &addr) || !parse_hex32(crc_tok, &rx_crc)) {
        usb_cdc_puts("ERR:BAD_ARGS\r\n");
        return;
    }
    // Decode exactly 512 hex chars (256 bytes)
    for (uint32_t i = 0; i < 256; i++) {
        int hi = hex_val(hex_tok[i * 2]);
        int lo = hex_val(hex_tok[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            usb_cdc_puts("ERR:BAD_HEX\r\n");
            return;
        }
        s_page_buf[i] = (uint8_t)((hi << 4) | lo);
    }
    if (hex_tok[512] != ' ') {
        usb_cdc_puts("ERR:BAD_LEN\r\n");
        return;
    }
    if (crc16_ccitt(s_page_buf, 256) != (uint16_t)rx_crc) {
        usb_cdc_puts("ERR:CRC16\r\n");
        return;
    }
    if (!iap_write_page256(addr, s_page_buf)) {
        usb_cdc_puts("ERR:IAP_WRITE\r\n");
        return;
    }
    usb_cdc_puts("OK\r\n");
}

static void cmd_flash_verify(const char *args) {
    uint32_t len = 0, want_crc = 0;
    const char *crc_tok = next_tok(args);
    if (!parse_hex32(args, &len) || !parse_hex32(crc_tok, &want_crc) ||
        len < 0x100 || len > APP_MAX_SIZE) {
        usb_cdc_puts("ERR:BAD_ARGS\r\n");
        return;
    }
    uint32_t got = crc32_flash(APP_BASE, len);
    usb_cdc_puts("CRC32: 0x"); usb_cdc_put_hex32(got); usb_cdc_puts("\r\n");
    if (got != want_crc) {
        usb_cdc_puts("ERR:CRC32_MISMATCH\r\n");
        return;
    }
    if (!app_header_valid()) {
        usb_cdc_puts("ERR:BAD_APP_HEADER\r\n");
        return;
    }
    usb_cdc_puts("OK\r\n");
}

static void dispatch_cmd(const char *line) {
    if (strcmp(line, "*IDN?") == 0) {
        usb_cdc_puts("EA-PS2342-06B,UPDATER,0.1.0,0xB000\r\n");
    } else if (strcmp(line, "INFO?") == 0) {
        cmd_info();
    } else if (strcmp(line, "FLASH:ERASE") == 0) {
        lcd_show("UPdAtEr ", "ErASE   ");
        if (iap_erase_app_sectors()) {
            usb_cdc_puts("OK\r\n");
            lcd_show("UPdAtEr ", "PrOG    ");
        } else {
            usb_cdc_puts("ERR:IAP_ERASE\r\n");
            lcd_show("UPdAtEr ", "ErrOr   ");
        }
    } else if (strncmp(line, "FLASH:WRITE ", 12) == 0) {
        cmd_flash_write(line + 12);
    } else if (strncmp(line, "FLASH:VERIFY ", 13) == 0) {
        cmd_flash_verify(line + 13);
        lcd_show("UPdAtEr ", "rEAdY   ");
    } else if (strcmp(line, "REBOOT") == 0) {
        if (!app_header_valid()) {
            usb_cdc_puts("ERR:NO_VALID_APP\r\n");
            return;
        }
        usb_cdc_puts("OK\r\n");
        delay_ms(50);
        LPC_RTC->GPREG[0] = BOOT_MAGIC_NONE;
        LPC_RTC->GPREG[1] = 0;
        usb_cdc_disconnect();
        delay_ms(200);
        NVIC_SystemReset();
    } else {
        usb_cdc_puts("ERR:UNKNOWN_CMD\r\n");
    }
}

int main(void) {
    SystemCoreClockUpdate();
    s_cclk_khz = SystemCoreClock / 1000U;
    SysTick_Config(SystemCoreClock / 1000U);

    // Safe hardware state: HC244#2 enables low, both risers held in RESET=0
    LPC_GPIO[0].DIR = PORT0_DIR_MASK;
    LPC_GPIO[0].CLR = PORT0_DIR_MASK;
    LPC_GPIO[1].DIR = PORT1_DIR_MASK;
    LPC_GPIO[4].DIR = PORT4_DIR_MASK;
    riser_isp(0, true);  riser_reset(0, false);
    riser_isp(1, true);  riser_reset(1, false);
    led_tracking(true);

    StopWatch_Init();
    lcd_init();
    lcd_show("UPdAtEr ", "rEAdY   ");
    usb_cdc_init();

    uint32_t last_blink = 0;
    bool led = true;
    while (1) {
        if (usb_cdc_poll_line(s_cmd_line, sizeof(s_cmd_line)) > 0) {
            dispatch_cmd(s_cmd_line);
        }
        uint32_t now = millis();
        if ((uint32_t)(now - last_blink) >= 125) { // 4 Hz blink = updater mode
            last_blink = now;
            led = !led;
            led_tracking(led);
        }
    }
}
