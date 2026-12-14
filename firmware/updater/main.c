#include "chip.h"
#include "board_pins.h"
#include "usb_cdc.h"
#include "updater_abi.h"
#include <string.h>

extern void usb_cdc_disconnect(void);

typedef void (*iap_fn_t)(uint32_t cmd[5], uint32_t res[5]);
#define IAP_ROM ((iap_fn_t)0x1FFF1FF1UL)
#define UPD_CCLK_HZ  96000000UL
#define UPD_CCLK_KHZ 96000U

static uint8_t  s_page_buf[256] __attribute__((aligned(4)));
static char     s_cmd_line[600];
static bool     s_riser_isp[2];
static uint32_t s_entry_gpreg0, s_entry_gpreg1;

#define RISER_LPC1315_PID  0x3A010523UL
#define RISER_ISP_RAM_BUF  0x10000400UL // Safe SRAM buffer above ROM ISP scratch
#define RISER_NO_CRP       0xFFFFFFFFUL

static uint32_t crc32_update(uint32_t crc, const uint8_t *buf, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return crc;
}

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
        uint8_t b = p[i];
        crc = crc32_update(crc, &b, 1);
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
        cmd[0] = 52; cmd[1] = sec; cmd[2] = sec; cmd[3] = UPD_CCLK_KHZ; cmd[4] = 0;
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
    cmd[4] = UPD_CCLK_KHZ;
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
    usb_cdc_puts("GPREG0: 0x");       usb_cdc_put_hex32(s_entry_gpreg0); usb_cdc_puts("\r\n");
    usb_cdc_puts("GPREG1: 0x");       usb_cdc_put_hex32(s_entry_gpreg1); usb_cdc_puts("\r\n");
    usb_cdc_puts("OK\r\n");
}

static void err_reply(const char *tag) {
    usb_cdc_puts("ERR:");
    usb_cdc_puts(tag);
    usb_cdc_puts("\r\n");
}

static bool parse_page_args(const char *args, uint32_t *out_addr) {
    uint32_t addr = 0, rx_crc = 0;
    const char *hex_tok = next_tok(args);
    const char *crc_tok = next_tok(hex_tok);
    if (!parse_hex32(args, &addr) || !parse_hex32(crc_tok, &rx_crc)) { err_reply("ARGS"); return false; }
    for (uint32_t i = 0; i < 256; i++) {
        int hi = hex_val(hex_tok[i * 2]);
        int lo = hex_val(hex_tok[i * 2 + 1]);
        if (hi < 0 || lo < 0) { err_reply("HEX"); return false; }
        s_page_buf[i] = (uint8_t)((hi << 4) | lo);
    }
    if (hex_tok[512] != ' ') { err_reply("LEN"); return false; }
    if (crc16_ccitt(s_page_buf, 256) != (uint16_t)rx_crc) { err_reply("CRC16"); return false; }
    *out_addr = addr;
    return true;
}

static void cmd_flash_write(const char *args) {
    uint32_t addr = 0;
    if (!parse_page_args(args, &addr)) return;
    if (!iap_write_page256(addr, s_page_buf)) { err_reply("IAP_WR"); return; }
    usb_cdc_puts("OK\r\n");
}

// --- Selective Riser LPC1315 UART ISP Flasher (direct 115200 8N1 regs -> zero HAL bloat) ---

static void isp_uart_init(uint8_t ch) {
    LPC_USART_T *u = riser_uart(ch);
    LPC_SYSCTL->PCONP |= (ch == 0 ? (1UL << 3) : (1UL << 4)); // Direct UART0/1 power enable
    LPC_SYSCTL->PCLKSEL[0] &= ~(3UL << (ch == 0 ? 6U : 8U)); // CCLK/4 = 24 MHz
    u->IER  = 0;
    u->LCR  = UART_LCR_WLEN8 | UART_LCR_SBS_1BIT | UART_LCR_DLAB_EN;
    u->DLL  = 13U; // 24 MHz / (16 * 13) = 115,385 bps (+0.33%)
    u->DLM  = 0U;
    u->FDR  = 0x10U;
    u->LCR  = UART_LCR_WLEN8 | UART_LCR_SBS_1BIT;
    u->FCR  = UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS;
    u->TER1 = UART_TER1_TXEN;
}

static void isp_flush(uint8_t ch) {
    LPC_USART_T *u = riser_uart(ch);
    u->FCR = UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS;
    while (u->LSR & UART_LSR_RDR) { (void)u->RBR; }
}

static void isp_send(uint8_t ch, const char *s, uint32_t len) {
    LPC_USART_T *u = riser_uart(ch);
    for (uint32_t i = 0; i < len; i++) {
        while (!(u->LSR & UART_LSR_THRE)) {}
        u->THR = (uint8_t)s[i];
    }
}

static void isp_puts(uint8_t ch, const char *s) {
    isp_send(ch, s, (uint32_t)strlen(s));
}

static int isp_readline(uint8_t ch, char *buf, uint32_t max_len, uint32_t timeout_ms) {
    LPC_USART_T *u = riser_uart(ch);
    uint32_t pos = 0, t0 = millis();
    while ((uint32_t)(millis() - t0) < timeout_ms) {
        if (u->LSR & UART_LSR_RDR) {
            uint8_t b = (uint8_t)u->RBR;
            if (b == '\n') {
                while (pos > 0 && buf[pos - 1] == '\r') pos--;
                buf[pos] = '\0';
                return (int)pos;
            }
            if (pos + 1 < max_len) buf[pos++] = (char)b;
        }
    }
    buf[pos] = '\0';
    return -1;
}

static bool isp_expect(uint8_t ch, const char *want, uint32_t timeout_ms) {
    char line[64];
    for (int i = 0; i < 3; i++) {
        if (isp_readline(ch, line, sizeof(line), timeout_ms) < 0) return false;
        if (strcmp(line, want) == 0) return true;
    }
    return false;
}

static uint32_t fmt_dec(char *out, uint32_t v) {
    if (v == 0) { out[0] = '0'; return 1; }
    char rev[12];
    int r = 0;
    while (v) { rev[r++] = (char)('0' + (v % 10U)); v /= 10U; }
    uint32_t n = 0;
    while (r--) out[n++] = rev[r];
    return n;
}

static bool parse_dec(const char *s, uint32_t *out) {
    if (!s || !s[0]) return false;
    uint32_t v = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10U + (uint32_t)(*s++ - '0');
    }
    *out = v;
    return true;
}

static bool isp_cmd(uint8_t ch, char op, uint32_t a, uint32_t b, uint32_t c, bool has_c, uint32_t tmo) {
    char cmd[48];
    uint32_t p = 0;
    cmd[p++] = op; cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], a);
    cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], b);
    if (has_c) { cmd[p++] = ' '; p += fmt_dec(&cmd[p], c); }
    cmd[p++] = '\r'; cmd[p++] = '\n'; cmd[p] = '\0';
    isp_flush(ch);
    isp_puts(ch, cmd);
    return isp_expect(ch, "0", tmo);
}

static uint32_t uuencode_line(char *dst, const uint8_t *src, uint32_t srclen) {
    uint32_t p = 0;
    dst[p++] = (char)(0x20U + srclen);
    for (uint32_t i = 0; i < srclen; i += 3U) {
        uint32_t b0 = src[i];
        uint32_t b1 = (i + 1U < srclen) ? src[i + 1U] : 0U;
        uint32_t b2 = (i + 2U < srclen) ? src[i + 2U] : 0U;
        uint32_t g  = (b0 << 16) | (b1 << 8) | b2;
        for (int j = 0; j < 4; j++) {
            uint8_t c = (uint8_t)((g >> 18) & 0x3FU);
            dst[p++] = (char)(c ? (0x20U + c) : 0x60U);
            g <<= 6;
        }
    }
    dst[p++] = '\r'; dst[p++] = '\n';
    return p;
}

static int uudecode_line(const char *src, uint8_t *dst, uint32_t max_out) {
    if (!src[0]) return -1;
    uint32_t n = (uint32_t)((uint8_t)src[0] - 0x20U);
    if (n == 0 || n > 45U || n > max_out) return -1;
    uint32_t si = 1, di = 0;
    while (di < n) {
        if (!src[si] || !src[si+1] || !src[si+2] || !src[si+3]) return -1;
        uint32_t g = 0;
        for (int k = 0; k < 4; k++) {
            char c = src[si++];
            uint8_t v = (c == '`') ? 0U : (uint8_t)((c - 0x20) & 0x3F);
            g = (g << 6) | v;
        }
        if (di < n) dst[di++] = (uint8_t)(g >> 16);
        if (di < n) dst[di++] = (uint8_t)(g >> 8);
        if (di < n) dst[di++] = (uint8_t)(g);
    }
    return (int)di;
}

static bool parse_riser_ch(const char *s, uint8_t *ch) {
    if ((s[0] == '1' || s[0] == '2') && (s[1] == '\0' || s[1] == ' ')) {
        *ch = (uint8_t)(s[0] - '1');
        return true;
    }
    err_reply("CH");
    return false;
}

static void cmd_riser_enter(const char *args) {
    uint8_t ch = 0;
    if (!parse_riser_ch(args, &ch)) return;
    s_riser_isp[ch] = false;
    riser_reset(ch ^ 1U, false);
    riser_reset(ch, false);
    riser_isp(ch, false); // Pull ISP low for ROM UART bootloader
    isp_uart_init(ch);
    delay_ms(5);
    riser_reset(ch, true);
    delay_ms(350); // Reset supervisor delay
    isp_flush(ch);

    char line[48];
    uint32_t pid = 0;
    isp_puts(ch, "?");
    if (!isp_expect(ch, "Synchronized", 500)) goto fail;
    isp_puts(ch, "Synchronized\r\n");
    if (!isp_expect(ch, "OK", 500)) goto fail;
    isp_puts(ch, "12000\r\n");
    if (!isp_expect(ch, "OK", 500)) goto fail;
    isp_puts(ch, "A 0\r\n");
    if (!isp_expect(ch, "0", 500)) goto fail;
    delay_ms(5);
    isp_flush(ch);

    // Verify LPC1315 Part ID (0x3A010523) before unlocking write/erase
    isp_puts(ch, "J\r\n");
    if (!isp_expect(ch, "0", 500) || isp_readline(ch, line, sizeof(line), 500) < 0 ||
        !parse_dec(line, &pid) || pid != RISER_LPC1315_PID) goto fail;
    isp_puts(ch, "U 23130\r\n");
    if (!isp_expect(ch, "0", 500)) goto fail;

    s_riser_isp[ch] = true;
    usb_cdc_puts("PART_ID: 0x"); usb_cdc_put_hex32(pid); usb_cdc_puts("\r\nOK\r\n");
    return;
fail:
    riser_reset(ch, false);
    err_reply("ISP");
}

static void cmd_riser_erase(const char *args) {
    uint8_t ch = 0;
    uint32_t sec_end = 0;
    if (!parse_riser_ch(args, &ch)) return;
    if (!s_riser_isp[ch]) { err_reply("NOISP"); return; }
    if (!parse_hex32(next_tok(args), &sec_end) || sec_end > 7U) { err_reply("SEC"); return; }
    if (!isp_cmd(ch, 'P', 0, sec_end, 0, false, 500) ||
        !isp_cmd(ch, 'E', 0, sec_end, 0, false, 2500)) { err_reply("RERASE"); return; }
    usb_cdc_puts("OK\r\n");
}

static void cmd_riser_write(const char *args) {
    uint8_t ch = 0;
    uint32_t addr = 0;
    if (!parse_riser_ch(args, &ch)) return;
    if (!s_riser_isp[ch]) { err_reply("NOISP"); return; }
    if (!parse_page_args(next_tok(args), &addr)) return;
    if (addr > 0x7F00U || (addr & 0xFFU)) { err_reply("ADDR"); return; }

    // Hard firmware NO CRP & valid vector checksum gates before any Flash write
    if (addr == 0x0200U) {
        uint32_t crp = 0;
        memcpy(&crp, s_page_buf + 0xFCU, 4);
        if (crp != RISER_NO_CRP) { err_reply("CRP"); return; }
    }
    if (addr == 0x0000U) {
        uint32_t vsum = 0;
        for (int i = 0; i < 8; i++) {
            uint32_t w = 0;
            memcpy(&w, s_page_buf + i * 4, 4);
            vsum += w;
        }
        if (vsum != 0) { err_reply("VEC"); return; }
    }

    // 1. Write 256 B to riser SRAM buffer via UU-encoded ISP 'W'
    if (!isp_cmd(ch, 'W', RISER_ISP_RAM_BUF, 256U, 0, false, 500)) { err_reply("RW"); return; }
    uint32_t off = 0, cksum = 0;
    char uu[72];
    while (off < 256U) {
        uint32_t n = (256U - off > 45U) ? 45U : (256U - off);
        for (uint32_t i = 0; i < n; i++) cksum += s_page_buf[off + i];
        isp_send(ch, uu, uuencode_line(uu, s_page_buf + off, n));
        off += n;
    }
    uint32_t cp = fmt_dec(uu, cksum);
    uu[cp++] = '\r'; uu[cp++] = '\n'; uu[cp] = '\0';
    isp_puts(ch, uu);
    if (!isp_expect(ch, "OK", 1000)) { err_reply("RWACK"); return; }

    // 2. Prepare sector & copy 256 B from SRAM -> Flash
    uint32_t sec = addr >> 12;
    if (!isp_cmd(ch, 'P', sec, sec, 0, false, 500) ||
        !isp_cmd(ch, 'C', addr, RISER_ISP_RAM_BUF, 256U, true, 1500)) { err_reply("RPROG"); return; }
    usb_cdc_puts("OK\r\n");
}

static void cmd_riser_verify(const char *args) {
    uint8_t ch = 0;
    uint32_t len = 0, want_crc = 0;
    if (!parse_riser_ch(args, &ch)) return;
    if (!s_riser_isp[ch]) { err_reply("NOISP"); return; }
    const char *t_len = next_tok(args);
    const char *t_crc = next_tok(t_len);
    if (!parse_hex32(t_len, &len) || !parse_hex32(t_crc, &want_crc) ||
        len < 0x400U || len > 0x8000U || (len & 0xFFU)) { err_reply("ARGS"); return; }

    uint32_t crc = 0xFFFFFFFFUL, crp_rb = 0;
    char line[80];
    for (uint32_t addr = 0; addr < len; addr += 256U) {
        if (!isp_cmd(ch, 'R', addr, 256U, 0, false, 500)) { err_reply("RR"); return; }
        uint32_t got = 0, cksum = 0;
        while (got < 256U) {
            if (isp_readline(ch, line, sizeof(line), 500) < 0) { err_reply("RTMO"); return; }
            int dec = uudecode_line(line, s_page_buf + got, 256U - got);
            if (dec <= 0) { err_reply("RUU"); return; }
            for (int i = 0; i < dec; i++) cksum += s_page_buf[got + (uint32_t)i];
            got += (uint32_t)dec;
        }
        uint32_t rx_cs = 0;
        if (isp_readline(ch, line, sizeof(line), 500) < 0 || !parse_dec(line, &rx_cs) || rx_cs != cksum) {
            isp_puts(ch, "RESEND\r\n");
            err_reply("RCSUM");
            return;
        }
        isp_puts(ch, "OK\r\n");
        crc = crc32_update(crc, s_page_buf, 256U);
        if (addr == 0x0200U) memcpy(&crp_rb, s_page_buf + 0xFCU, 4);
    }
    crc = ~crc;
    usb_cdc_puts("CRC32: 0x"); usb_cdc_put_hex32(crc); usb_cdc_puts("\r\n");
    if (crp_rb != RISER_NO_CRP) { err_reply("CRP"); return; }
    if (crc != want_crc)        { err_reply("CRC"); return; }
    usb_cdc_puts("OK\r\n");
}

static void cmd_riser_exit(const char *args) {
    uint8_t ch = 0;
    if (!parse_riser_ch(args, &ch)) return;
    s_riser_isp[ch] = false;
    riser_reset(ch, false);
    riser_isp(ch, true);
    usb_cdc_puts("OK\r\n");
}

static void cmd_flash_verify(const char *args) {
    uint32_t len = 0, want_crc = 0;
    const char *crc_tok = next_tok(args);
    if (!parse_hex32(args, &len) || !parse_hex32(crc_tok, &want_crc) ||
        len < 0x100 || len > APP_MAX_SIZE) {
        err_reply("ARGS");
        return;
    }
    uint32_t got = crc32_flash(APP_BASE, len);
    usb_cdc_puts("CRC32: 0x"); usb_cdc_put_hex32(got); usb_cdc_puts("\r\n");
    if (got != want_crc) {
        err_reply("CRC");
        return;
    }
    if (!app_header_valid()) {
        err_reply("HDR");
        return;
    }
    usb_cdc_puts("OK\r\n");
}

static void dispatch_cmd(const char *line) {
    if (strcmp(line, "*IDN?") == 0) {
        usb_cdc_puts("EA-PS2342-06B,UPDATER,0.2.1,0xB000\r\n");
    } else if (strcmp(line, "INFO?") == 0) {
        cmd_info();
    } else if (strcmp(line, "FLASH:ERASE") == 0) {
        if (iap_erase_app_sectors()) usb_cdc_puts("OK\r\n");
        else err_reply("ERASE");
    } else if (strncmp(line, "FLASH:WRITE ", 12) == 0) {
        cmd_flash_write(line + 12);
    } else if (strncmp(line, "FLASH:VERIFY ", 13) == 0) {
        cmd_flash_verify(line + 13);
    } else if (strncmp(line, "RISER:ENTER ", 12) == 0) {
        cmd_riser_enter(line + 12);
    } else if (strncmp(line, "RISER:ERASE ", 12) == 0) {
        cmd_riser_erase(line + 12);
    } else if (strncmp(line, "RISER:WRITE ", 12) == 0) {
        cmd_riser_write(line + 12);
    } else if (strncmp(line, "RISER:VERIFY ", 13) == 0) {
        cmd_riser_verify(line + 13);
    } else if (strncmp(line, "RISER:EXIT ", 11) == 0) {
        cmd_riser_exit(line + 11);
    } else if (strcmp(line, "REBOOT") == 0) {
        if (!app_header_valid()) {
            err_reply("NOAPP");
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
        err_reply("CMD");
    }
}

int main(void) {
    // L6: latch entry GPREG for INFO? and clear magic immediately so any reset exits updater cleanly
    s_entry_gpreg0    = LPC_RTC->GPREG[0];
    s_entry_gpreg1    = LPC_RTC->GPREG[1];
    LPC_RTC->GPREG[0] = BOOT_MAGIC_NONE;
    LPC_RTC->GPREG[1] = 0;

    SysTick_Config(UPD_CCLK_HZ / 1000U);

    // Safe hardware state: HC244#2 enables low, both risers held in RESET=0
    LPC_GPIO[0].DIR = PORT0_DIR_MASK;
    LPC_GPIO[0].CLR = PORT0_DIR_MASK;
    LPC_GPIO[1].DIR = PORT1_DIR_MASK;
    LPC_GPIO[4].DIR = PORT4_DIR_MASK;
    riser_isp(0, true);  riser_reset(0, false);
    riser_isp(1, true);  riser_reset(1, false);
    led_tracking(true);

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
