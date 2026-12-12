#include "chip.h"
#include "stopwatch.h"
#include "board_pins.h"
#include "lcd_status.h"
#include "usb_cdc.h"
#include "riser_if.h"
#include <string.h>

// Read-only IAP ROM entry (used ONLY for Part ID, Boot Version, UID)
typedef void (*iap_fn_t)(uint32_t cmd[5], uint32_t res[5]);
#define IAP_ROM ((iap_fn_t)0x1FFF1FF1UL)

// Factory identity struct at LPC1752 Flash 0xE000 (verified in V3.02 & UE)
typedef struct {
    uint32_t magic;
    uint32_t flags[4];
    char     model[16];
    char     serial[16];
    char     article[16];
    char     aux_id[16];
    char     fw_ver[16];
    uint32_t dev_class;
    float    nom_v;
    float    nom_i;
    float    nom_p;
} flash_cal_t;

#define FLASH_CAL_PTR ((const flash_cal_t *)0x0000E000UL)

static uint32_t s_front_flash_bytes = 0x10000UL; // Default 64 KB (LPC1752)

static uint32_t detect_flash_size(uint32_t pid) {
    // NXP UM10360 Table 599 LPC175x Part IDs
    switch (pid) {
    case 0x25001118UL: return 0x08000UL; // LPC1751 (32 KB)
    case 0x25001121UL: return 0x10000UL; // LPC1752 (64 KB)
    case 0x25011722UL: return 0x20000UL; // LPC1754 (128 KB)
    case 0x25011723UL: return 0x40000UL; // LPC1756 (256 KB)
    case 0x25013F37UL: return 0x80000UL; // LPC1758 (512 KB)
    case 0x25113737UL: return 0x80000UL; // LPC1759 (512 KB)
    default:           return 0x10000UL; // Safe 64 KB bound
    }
}

static bool parse_hex32(const char *s, uint32_t *out) {
    if (!s || !s[0]) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!s[0]) return false;
    uint32_t v = 0;
    while (*s && *s != ' ') {
        char c = *s++;
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else return false;
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

static const char *next_tok(const char *s) {
    while (*s && *s != ' ') s++;
    while (*s == ' ') s++;
    return s;
}

static uint32_t read_flash_u32(uint32_t addr) {
    volatile uint32_t *volatile p = (volatile uint32_t *)(uintptr_t)addr;
    return *p;
}

static bool is_range_blank(uint32_t addr, uint32_t len) {
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t i = 0; i < len; i++) {
        if (p[i] != 0xFF) return false;
    }
    return true;
}

static void put_cstr_bounded(const char *s, uint32_t max_len) {
    char tmp[20];
    uint32_t n = 0;
    while (n < max_len && n < sizeof(tmp) - 1 && s[n] >= 0x20 && s[n] <= 0x7E) {
        tmp[n] = s[n];
        n++;
    }
    tmp[n] = '\0';
    usb_cdc_puts(tmp);
}

static void cmd_info(void) {
    uint32_t cmd[5] = {0}, res[5] = {0};

    cmd[0] = 54; // Read Part ID
    IAP_ROM(cmd, res);
    uint32_t pid = res[1];
    s_front_flash_bytes = detect_flash_size(pid);
    usb_cdc_puts("FRONT_PID: 0x"); usb_cdc_put_hex32(pid); usb_cdc_puts("\r\n");
    usb_cdc_puts("FRONT_FLASH_BYTES: "); usb_cdc_put_u32(s_front_flash_bytes); usb_cdc_puts("\r\n");

    cmd[0] = 55; // Read Boot Code Version
    IAP_ROM(cmd, res);
    usb_cdc_puts("FRONT_BOOTVER: 0x"); usb_cdc_put_hex32(res[1]); usb_cdc_puts("\r\n");

    cmd[0] = 58; // Read UID
    IAP_ROM(cmd, res);
    usb_cdc_puts("FRONT_UID:");
    for (int i = 1; i <= 4; i++) {
        usb_cdc_puts(" 0x"); usb_cdc_put_hex32(res[i]);
    }
    usb_cdc_puts("\r\n");

    uint32_t crp = read_flash_u32(0x000002FCUL);
    usb_cdc_puts("FRONT_CRP_02FC: 0x"); usb_cdc_put_hex32(crp); usb_cdc_puts("\r\n");

    usb_cdc_puts("BLANK_S11_B000: "); usb_cdc_puts(is_range_blank(0xB000, 0x1000) ? "1\r\n" : "0\r\n");
    usb_cdc_puts("BLANK_S12_C000: "); usb_cdc_puts(is_range_blank(0xC000, 0x1000) ? "1\r\n" : "0\r\n");
    usb_cdc_puts("BLANK_S13_D000: "); usb_cdc_puts(is_range_blank(0xD000, 0x1000) ? "1\r\n" : "0\r\n");
    usb_cdc_puts("BLANK_S15_F000: "); usb_cdc_puts(is_range_blank(0xF000, 0x1000) ? "1\r\n" : "0\r\n");

    const flash_cal_t *fc = FLASH_CAL_PTR;
    usb_cdc_puts("CAL_MAGIC: 0x"); usb_cdc_put_hex32(fc->magic); usb_cdc_puts("\r\n");
    usb_cdc_puts("CAL_MODEL: ");   put_cstr_bounded(fc->model, 16);   usb_cdc_puts("\r\n");
    usb_cdc_puts("CAL_SERIAL: ");  put_cstr_bounded(fc->serial, 16);  usb_cdc_puts("\r\n");
    usb_cdc_puts("CAL_ARTICLE: "); put_cstr_bounded(fc->article, 16); usb_cdc_puts("\r\n");
    usb_cdc_puts("CAL_FW: ");      put_cstr_bounded(fc->fw_ver, 16);  usb_cdc_puts("\r\n");
    usb_cdc_puts("CAL_CLASS: 0x"); usb_cdc_put_hex32(fc->dev_class);  usb_cdc_puts("\r\n");
    uint32_t uv, ui, up;
    memcpy(&uv, &fc->nom_v, 4);
    memcpy(&ui, &fc->nom_i, 4);
    memcpy(&up, &fc->nom_p, 4);
    usb_cdc_puts("CAL_NOM_HEX: 0x"); usb_cdc_put_hex32(uv);
    usb_cdc_puts(" 0x"); usb_cdc_put_hex32(ui);
    usb_cdc_puts(" 0x"); usb_cdc_put_hex32(up);
    usb_cdc_puts("\r\nOK\r\n");
}

static void cmd_flash_read(const char *args) {
    uint32_t addr = 0, len = 0;
    const char *t2 = next_tok(args);
    if (!parse_hex32(args, &addr) || !parse_hex32(t2, &len) || len == 0 || len > 0x1000) {
        usb_cdc_puts("ERR:BAD_ARGS\r\n");
        return;
    }
    if (addr > s_front_flash_bytes || (addr + len) > s_front_flash_bytes) {
        usb_cdc_puts("ERR:OUT_OF_RANGE\r\n");
        return;
    }
    uint8_t chunk[16];
    for (uint32_t off = 0; off < len; off += 16) {
        uint32_t n = (len - off > 16) ? 16 : (len - off);
        const volatile uint8_t *volatile p = (const volatile uint8_t *)(uintptr_t)(addr + off);
        for (uint32_t i = 0; i < n; i++) chunk[i] = p[i];
        emit_hex_line(addr + off, chunk, n);
    }
    usb_cdc_puts("OK\r\n");
}

static void dispatch_cmd(const char *line) {
    if (strcmp(line, "*IDN?") == 0) {
        usb_cdc_puts("EA-PS2342-06B,RO-DUMPER,0.1.0,LPC1752\r\n");
    } else if (strcmp(line, "INFO?") == 0) {
        cmd_info();
    } else if (strncmp(line, "FLASH:READ ", 11) == 0) {
        lcd_show("FLASh   ", "rEAd    ");
        cmd_flash_read(line + 11);
        lcd_show("dUMP  01", "rEAdOnLy");
    } else if (strncmp(line, "RISER:NORM ", 11) == 0) {
        uint8_t ch = (line[11] == '1') ? 0 : (line[11] == '2') ? 1 : 99;
        lcd_show(ch == 0 ? "rIS1 nOr" : "rIS2 nOr", "rEAd    ");
        riser_norm_dump(ch);
        lcd_show("dUMP  01", "rEAdOnLy");
    } else if (strncmp(line, "RISER:ISP ", 10) == 0) {
        uint8_t ch = (line[10] == '1') ? 0 : (line[10] == '2') ? 1 : 99;
        lcd_show(ch == 0 ? "rIS1 ISP" : "rIS2 ISP", "SYnC    ");
        riser_isp_enter(ch);
        lcd_show("dUMP  01", "rEAdOnLy");
    } else if (strncmp(line, "RISER:READ ", 11) == 0) {
        uint8_t ch = (line[11] == '1') ? 0 : (line[11] == '2') ? 1 : 99;
        const char *a1 = next_tok(line + 11);
        const char *a2 = next_tok(a1);
        uint32_t addr = 0, len = 0;
        if (!parse_hex32(a1, &addr) || !parse_hex32(a2, &len)) {
            usb_cdc_puts("ERR:BAD_ARGS\r\n");
            return;
        }
        lcd_show(ch == 0 ? "rIS1 FLS" : "rIS2 FLS", "rEAd    ");
        riser_isp_read(ch, addr, len);
        lcd_show("dUMP  01", "rEAdOnLy");
    } else if (strcmp(line, "RISER:HOLD") == 0) {
        riser_hold_all();
        usb_cdc_puts("OK\r\n");
    } else {
        usb_cdc_puts("ERR:UNKNOWN_CMD\r\n");
    }
}

int main(void) {
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / 1000); // 1 ms SysTick

    // Detect front MCU Flash size via IAP Part ID
    uint32_t cmd[5] = {54, 0, 0, 0, 0}, res[5] = {0};
    IAP_ROM(cmd, res);
    s_front_flash_bytes = detect_flash_size(res[1]);

    // Configure GPIOs; keep HC244#2 enables (P0.6, P0.7) low
    LPC_GPIO[0].DIR = PORT0_DIR_MASK;
    LPC_GPIO[0].CLR = PORT0_DIR_MASK;
    LPC_GPIO[1].DIR = PORT1_DIR_MASK;
    LPC_GPIO[4].DIR = PORT4_DIR_MASK;

    led_tracking(true);
    StopWatch_Init();
    riser_init(); // Holds both risers safely in reset
    lcd_init();
    lcd_show("dUMP  01", "rEAdOnLy");
    usb_cdc_init();

    char cmd_line[96];
    uint32_t last_blink = 0;
    bool led_state = true;

    while (1) {
        if (usb_cdc_poll_line(cmd_line, sizeof(cmd_line)) > 0) {
            dispatch_cmd(cmd_line);
        }
        uint32_t now = millis();
        if ((uint32_t)(now - last_blink) >= 500) {
            last_blink = now;
            led_state = !led_state;
            led_tracking(led_state);
        }
    }
}
