#include "riser_isp_boot.h"
#include "app_board.h"
#include <string.h>

extern const uint8_t riser_blob_start[];
extern const uint8_t riser_blob_end[];

#define RISER_RAM_DEST 0x10000300UL

static void isp_uart_cfg(uint8_t ch, uint32_t baud) {
    LPC_USART_T *u = riser_uart(ch);
    Chip_UART_Init(u);
    Chip_UART_SetBaud(u, baud);
    Chip_UART_ConfigData(u, UART_LCR_WLEN8 | UART_LCR_SBS_1BIT);
    Chip_UART_SetupFIFOS(u, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS);
    Chip_UART_TXEnable(u);
}

static void isp_uart_flush(uint8_t ch) {
    LPC_USART_T *u = riser_uart(ch);
    Chip_UART_SetupFIFOS(u, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS);
    uint8_t d;
    while (Chip_UART_Read(u, &d, 1) > 0) {}
}

static void isp_puts(uint8_t ch, const char *s) {
    Chip_UART_SendBlocking(riser_uart(ch), s, (int)strlen(s));
}

static int isp_readline(uint8_t ch, char *buf, uint32_t max_len, uint32_t timeout_ms) {
    LPC_USART_T *u = riser_uart(ch);
    uint32_t pos = 0;
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < timeout_ms) {
        uint8_t b;
        if (Chip_UART_Read(u, &b, 1) == 1) {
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
    for (int tries = 0; tries < 3; tries++) {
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
    dst[p++] = '\r';
    dst[p++] = '\n';
    return p;
}

static void fallback_stock_boot(uint8_t ch) {
    riser_reset(ch, false);
    riser_isp(ch, true);
    isp_uart_cfg(ch, 500000);
    delay_ms(10);
    riser_reset(ch, true);
    wdt_feed();
    delay_ms(350);
    wdt_feed();
    isp_uart_flush(ch);
}

static uint8_t boot_one_channel_ram(uint8_t ch, const uint8_t *blob, uint32_t len, uint32_t exec_even) {
    isp_uart_flush(ch);

    // 1. ISP autobaud handshake
    isp_puts(ch, "?");
    if (!isp_expect(ch, "Synchronized", 500)) return 1;
    isp_puts(ch, "Synchronized\r\n");
    if (!isp_expect(ch, "OK", 500)) return 2;
    isp_puts(ch, "12000\r\n");
    if (!isp_expect(ch, "OK", 500)) return 3;
    isp_puts(ch, "A 0\r\n");
    if (!isp_expect(ch, "0", 500)) return 4;
    delay_ms(5);
    isp_uart_flush(ch);

    // 2. Unlock & issue Write-to-RAM command
    isp_puts(ch, "U 23130\r\n");
    if (!isp_expect(ch, "0", 500)) return 5;

    char cmd[48];
    uint32_t p = 0;
    cmd[p++] = 'W'; cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], RISER_RAM_DEST);
    cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], len);
    cmd[p++] = '\r'; cmd[p++] = '\n'; cmd[p] = '\0';
    isp_puts(ch, cmd);
    if (!isp_expect(ch, "0", 500)) return 6;

    // 3. Stream uuencoded payload with checksum every 20 lines and at end
    char line[80];
    uint32_t row = 0;
    uint32_t cksum = 0;
    for (uint32_t off = 0; off < len; off += 45U) {
        uint32_t n = (len - off > 45U) ? 45U : (len - off);
        for (uint32_t i = 0; i < n; i++) cksum += blob[off + i];
        uint32_t uulen = uuencode_line(line, &blob[off], n);
        Chip_UART_SendBlocking(riser_uart(ch), line, (int)uulen);
        row++;

        bool last = (off + n >= len);
        if (row == 20U || last) {
            uint32_t cp = fmt_dec(cmd, cksum);
            cmd[cp++] = '\r'; cmd[cp++] = '\n'; cmd[cp] = '\0';
            isp_puts(ch, cmd);
            if (!isp_expect(ch, "OK", 500)) return 7;
            row = 0;
            cksum = 0;
            wdt_feed();
        }
    }

    // 4. Jump to RAM image ResetISR in Thumb mode
    p = 0;
    cmd[p++] = 'G'; cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], exec_even);
    cmd[p++] = ' '; cmd[p++] = 'T';
    cmd[p++] = '\r'; cmd[p++] = '\n'; cmd[p] = '\0';
    isp_puts(ch, cmd);
    if (!isp_expect(ch, "0", 500)) return 8;

    // 5. Switch back to normal 500 kbps riser link
    isp_uart_cfg(ch, 500000);
    return 0;
}

void riser_isp_boot_all(bool booted_ram[2], uint8_t err_stage[2]) {
    booted_ram[0] = false;
    booted_ram[1] = false;
    err_stage[0]  = 0;
    err_stage[1]  = 0;

    uint32_t blob_len = (uint32_t)(riser_blob_end - riser_blob_start);
    uint32_t exec_vec = 0;
    if (blob_len >= 168U && blob_len <= 7392U && ((blob_len & 3U) == 0U)) {
        memcpy(&exec_vec, &riser_blob_start[4], sizeof(exec_vec));
    }
    uint32_t exec_even = exec_vec & ~1UL;
    if (exec_even < RISER_RAM_DEST || exec_even >= (RISER_RAM_DEST + blob_len)) {
        // Invalid blob: safely boot stock Flash on both risers
        err_stage[0] = err_stage[1] = 99;
        fallback_stock_boot(0);
        fallback_stock_boot(1);
        return;
    }

    // Release both risers simultaneously into NXP ROM UART ISP (shared 350 ms reset delay)
    for (uint8_t ch = 0; ch < 2; ch++) {
        riser_reset(ch, false);
        riser_isp(ch, false);
        isp_uart_cfg(ch, 115200);
    }
    delay_ms(10);
    riser_reset(0, true);
    riser_reset(1, true);
    wdt_feed();
    delay_ms(350);
    wdt_feed();

    for (uint8_t ch = 0; ch < 2; ch++) {
        uint8_t err = boot_one_channel_ram(ch, riser_blob_start, blob_len, exec_even);
        err_stage[ch] = err;
        if (err == 0) {
            booted_ram[ch] = true;
        } else {
            fallback_stock_boot(ch);
        }
    }

    // Give RAM-booted risers time to finish 72 MHz PLL, EEPROM load, and initial ADC scan
    delay_ms(50);
    isp_uart_flush(0);
    isp_uart_flush(1);
    wdt_feed();
}
