#include "riser_if.h"
#include "board_pins.h"
#include "usb_cdc.h"
#include <string.h>

static bool s_isp_active[2] = { false, false };

uint16_t crc16_ccitt(const uint8_t *buf, uint32_t len) {
    uint16_t crc = 0xFFFF;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)buf[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static char hex_nibble(uint8_t v) {
    v &= 0xF;
    return (v < 10) ? (char)('0' + v) : (char)('A' + v - 10);
}

// Emits "AAAAAAAA: <hex bytes> CCCC\r\n" in one USB write
void emit_hex_line(uint32_t addr, const uint8_t *buf, uint32_t len) {
    char line[96];
    uint32_t p = 0;
    for (int s = 28; s >= 0; s -= 4) line[p++] = hex_nibble((uint8_t)(addr >> s));
    line[p++] = ':';
    line[p++] = ' ';
    for (uint32_t i = 0; i < len; i++) {
        line[p++] = hex_nibble(buf[i] >> 4);
        line[p++] = hex_nibble(buf[i]);
    }
    uint16_t crc = crc16_ccitt(buf, len);
    line[p++] = ' ';
    for (int s = 12; s >= 0; s -= 4) line[p++] = hex_nibble((uint8_t)(crc >> s));
    line[p++] = '\r';
    line[p++] = '\n';
    usb_cdc_write((const uint8_t *)line, p);
}

static void uart_cfg(uint8_t ch, uint32_t baud) {
    LPC_USART_T *u = riser_uart(ch);
    Chip_UART_Init(u);
    Chip_UART_SetBaud(u, baud);
    Chip_UART_ConfigData(u, UART_LCR_WLEN8 | UART_LCR_SBS_1BIT);
    Chip_UART_SetupFIFOS(u, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS);
    Chip_UART_TXEnable(u);
}

static void uart_flush(uint8_t ch) {
    LPC_USART_T *u = riser_uart(ch);
    Chip_UART_SetupFIFOS(u, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS);
    uint8_t dummy;
    while (Chip_UART_Read(u, &dummy, 1) > 0) {}
}

static void uart_puts(uint8_t ch, const char *s) {
    Chip_UART_SendBlocking(riser_uart(ch), s, (int)strlen(s));
}

// Read one CR/LF-terminated line from UART with timeout; returns length or -1
static int uart_readline(uint8_t ch, char *buf, uint32_t max_len, uint32_t timeout_ms) {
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

static uint32_t fmt_dec(char *out, uint32_t v) {
    if (v == 0) { out[0] = '0'; return 1; }
    char rev[12];
    int r = 0;
    while (v) { rev[r++] = (char)('0' + (v % 10)); v /= 10; }
    uint32_t n = 0;
    while (r--) out[n++] = rev[r];
    return n;
}

static bool parse_u32_dec(const char *s, uint32_t *out) {
    if (!s || !s[0]) return false;
    uint32_t v = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10 + (uint32_t)(*s - '0');
        s++;
    }
    *out = v;
    return true;
}

static uint8_t sum8(const uint8_t *buf, uint32_t len) {
    uint32_t s = 0;
    for (uint32_t i = 0; i < len; i++) s += buf[i];
    return (uint8_t)s;
}

void riser_init(void) {
    uart_cfg(0, 500000);
    uart_cfg(1, 500000);
    riser_hold_all();
}

void riser_hold_all(void) {
    for (uint8_t ch = 0; ch < 2; ch++) {
        riser_isp(ch, true);
        riser_reset(ch, false);
        s_isp_active[ch] = false;
    }
}

void riser_norm_dump(uint8_t ch) {
    if (ch > 1) { usb_cdc_puts("ERR:BAD_CH\r\n"); return; }

    riser_reset(ch, false);
    riser_isp(ch, true); // Normal Flash boot
    s_isp_active[ch] = false;
    uart_cfg(ch, 500000);
    delay_ms(5);
    riser_reset(ch, true);
    delay_ms(350); // Wait for ~300 ms reset supervisor
    uart_flush(ch);

    static const uint8_t objs[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x08, 0x09, 0x0A,
        0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16
    };

    LPC_USART_T *u = riser_uart(ch);
    for (uint32_t i = 0; i < sizeof(objs); i++) {
        uint8_t obj = objs[i];
        uint8_t tx[3] = { 0x82, obj, (uint8_t)(0x82 + obj) };
        uint8_t rx[24];
        uint32_t n = 0, expected = 0;
        for (int attempt = 0; attempt < 2; attempt++) {
            n = 0;
            expected = 0;
            uart_flush(ch);
            Chip_UART_SendBlocking(u, tx, 3);
            uint32_t t0 = millis();
            while ((uint32_t)(millis() - t0) < 100) {
                uint8_t b;
                if (Chip_UART_Read(u, &b, 1) == 1) {
                    if (n < sizeof(rx)) rx[n++] = b;
                    if (n == 1 && (rx[0] & 0xF0) == 0x80) expected = (uint32_t)(rx[0] & 0x0F) + 1;
                    if (expected && n >= expected) break;
                }
            }
            if (expected >= 3 && n >= expected && sum8(rx, expected - 1) == rx[expected - 1]) break;
            delay_ms(20);
        }

        char line[80];
        uint32_t p = 0;
        line[p++] = 'O'; line[p++] = 'B'; line[p++] = 'J'; line[p++] = ' ';
        line[p++] = hex_nibble(obj >> 4); line[p++] = hex_nibble(obj);
        line[p++] = ':'; line[p++] = ' ';
        if (expected >= 3 && n >= expected && sum8(rx, expected - 1) == rx[expected - 1]) {
            for (uint32_t j = 2; j < expected - 1; j++) {
                line[p++] = hex_nibble(rx[j] >> 4);
                line[p++] = hex_nibble(rx[j]);
            }
        } else {
            line[p++] = 'T'; line[p++] = 'M'; line[p++] = 'O';
        }
        line[p++] = '\r'; line[p++] = '\n';
        usb_cdc_write((const uint8_t *)line, p);
        delay_ms(5);
    }

    riser_reset(ch, false); // Hold safely back in reset
    usb_cdc_puts("OK\r\n");
}

static bool isp_expect_line(uint8_t ch, const char *want, uint32_t timeout_ms) {
    char line[64];
    for (int tries = 0; tries < 3; tries++) {
        if (uart_readline(ch, line, sizeof(line), timeout_ms) < 0) return false;
        if (strcmp(line, want) == 0) return true;
    }
    return false;
}

void riser_isp_enter(uint8_t ch) {
    if (ch > 1) { usb_cdc_puts("ERR:BAD_CH\r\n"); return; }

    s_isp_active[ch] = false;
    riser_reset(ch, false);
    riser_isp(ch, false); // Request NXP ROM UART ISP
    uart_cfg(ch, 115200);
    delay_ms(5);
    riser_reset(ch, true);
    delay_ms(350); // Reset supervisor delay
    uart_flush(ch);

    uart_puts(ch, "?");
    if (!isp_expect_line(ch, "Synchronized", 500)) {
        usb_cdc_puts("ERR:ISP_NO_SYNC\r\n");
        riser_reset(ch, false);
        return;
    }
    uart_puts(ch, "Synchronized\r\n");
    if (!isp_expect_line(ch, "OK", 500)) {
        usb_cdc_puts("ERR:ISP_SYNC_ACK\r\n");
        riser_reset(ch, false);
        return;
    }
    uart_puts(ch, "12000\r\n");
    if (!isp_expect_line(ch, "OK", 500)) {
        usb_cdc_puts("ERR:ISP_XTAL_ACK\r\n");
        riser_reset(ch, false);
        return;
    }
    uart_puts(ch, "A 0\r\n"); // Echo off
    if (!isp_expect_line(ch, "0", 500)) {
        usb_cdc_puts("ERR:ISP_ECHO_OFF\r\n");
        riser_reset(ch, false);
        return;
    }
    delay_ms(5);
    uart_flush(ch);
    s_isp_active[ch] = true;

    char line[48];
    // J: Read Part ID
    uart_puts(ch, "J\r\n");
    if (uart_readline(ch, line, sizeof(line), 500) >= 0) {
        if (strcmp(line, "0") == 0 && uart_readline(ch, line, sizeof(line), 500) >= 0) {
            uint32_t pid = 0;
            usb_cdc_puts("PART_ID_DEC: "); usb_cdc_puts(line); usb_cdc_puts("\r\n");
            if (parse_u32_dec(line, &pid)) {
                usb_cdc_puts("PART_ID_HEX: 0x"); usb_cdc_put_hex32(pid); usb_cdc_puts("\r\n");
            }
        } else {
            usb_cdc_puts("PART_ID_ERR: "); usb_cdc_puts(line); usb_cdc_puts("\r\n");
        }
    }

    // K: Read Boot Code Version (returns 0, minor, major)
    uart_puts(ch, "K\r\n");
    if (uart_readline(ch, line, sizeof(line), 500) >= 0) {
        if (strcmp(line, "0") == 0) {
            char minor[16] = "", major[16] = "";
            uart_readline(ch, minor, sizeof(minor), 500);
            uart_readline(ch, major, sizeof(major), 500);
            usb_cdc_puts("BOOT_VER: "); usb_cdc_puts(major); usb_cdc_puts("."); usb_cdc_puts(minor); usb_cdc_puts("\r\n");
        } else {
            usb_cdc_puts("BOOT_VER_ERR: "); usb_cdc_puts(line); usb_cdc_puts("\r\n");
        }
    }

    // N: Read UID (returns 0 + 4 decimal words)
    uart_puts(ch, "N\r\n");
    if (uart_readline(ch, line, sizeof(line), 500) >= 0) {
        if (strcmp(line, "0") == 0) {
            usb_cdc_puts("UID:");
            for (int i = 0; i < 4; i++) {
                uint32_t w = 0;
                if (uart_readline(ch, line, sizeof(line), 500) >= 0 && parse_u32_dec(line, &w)) {
                    usb_cdc_puts(" 0x"); usb_cdc_put_hex32(w);
                }
            }
            usb_cdc_puts("\r\n");
        } else {
            usb_cdc_puts("UID_ERR: "); usb_cdc_puts(line); usb_cdc_puts("\r\n");
        }
    }

    usb_cdc_puts("OK\r\n");
}

static uint8_t uudec_char(char c) {
    return (c == '`') ? 0 : (uint8_t)((c - 0x20) & 0x3F);
}

static int uudecode_line(const char *src, uint8_t *dst, uint32_t max_out) {
    if (!src[0]) return -1;
    uint32_t n = (uint32_t)((uint8_t)src[0] - 0x20);
    if (n == 0 || n > 45 || n > max_out) return -1;
    uint32_t si = 1, di = 0;
    while (di < n) {
        if (!src[si] || !src[si+1] || !src[si+2] || !src[si+3]) return -1;
        uint32_t g = ((uint32_t)uudec_char(src[si])   << 18) |
                     ((uint32_t)uudec_char(src[si+1]) << 12) |
                     ((uint32_t)uudec_char(src[si+2]) <<  6) |
                     ((uint32_t)uudec_char(src[si+3]));
        si += 4;
        if (di < n) dst[di++] = (uint8_t)((g >> 16) & 0xFF);
        if (di < n) dst[di++] = (uint8_t)((g >>  8) & 0xFF);
        if (di < n) dst[di++] = (uint8_t)( g        & 0xFF);
    }
    return (int)di;
}

static int isp_read_chunk(uint8_t ch, uint32_t addr, uint32_t len, uint8_t *dst) {
    char cmd[40];
    uint32_t p = 0;
    cmd[p++] = 'R'; cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], addr);
    cmd[p++] = ' ';
    p += fmt_dec(&cmd[p], len);
    cmd[p++] = '\r'; cmd[p++] = '\n'; cmd[p] = '\0';

    uart_flush(ch);
    uart_puts(ch, cmd);

    char line[80];
    if (uart_readline(ch, line, sizeof(line), 500) < 0) return -1;
    uint32_t code = 99;
    if (!parse_u32_dec(line, &code)) return -2;
    if (code == 19) return -19; // CODE_READ_PROTECTION_ENABLED
    if (code != 0)  return -(int)code;

    uint32_t got = 0, cksum = 0;
    while (got < len) {
        if (uart_readline(ch, line, sizeof(line), 500) < 0) return -3;
        int dec = uudecode_line(line, &dst[got], len - got);
        if (dec <= 0) return -4;
        for (int i = 0; i < dec; i++) cksum += dst[got + (uint32_t)i];
        got += (uint32_t)dec;
    }

    if (uart_readline(ch, line, sizeof(line), 500) < 0) return -5;
    uint32_t recv_cs = 0;
    if (!parse_u32_dec(line, &recv_cs) || recv_cs != cksum) {
        uart_puts(ch, "RESEND\r\n");
        return -6;
    }
    uart_puts(ch, "OK\r\n");
    return (int)got;
}

void riser_isp_read(uint8_t ch, uint32_t addr, uint32_t len) {
    if (ch > 1) { usb_cdc_puts("ERR:BAD_CH\r\n"); return; }
    if (!s_isp_active[ch]) { usb_cdc_puts("ERR:NOT_IN_ISP\r\n"); return; }
    if (len == 0 || len > 0x1000 || (addr & 3) || (len & 3)) {
        usb_cdc_puts("ERR:BAD_RANGE\r\n");
        return;
    }

    uint8_t buf[256];
    uint32_t done = 0;
    while (done < len) {
        uint32_t chunk = (len - done > 256) ? 256 : (len - done);
        int rc = isp_read_chunk(ch, addr + done, chunk, buf);
        if (rc == -19) {
            usb_cdc_puts("ERR:CRP_ENABLED\r\n");
            return;
        }
        if (rc < 0) {
            usb_cdc_puts("ERR:ISP_READ_FAIL ");
            usb_cdc_put_u32((uint32_t)(-rc));
            usb_cdc_puts("\r\n");
            return;
        }
        for (uint32_t off = 0; off < chunk; off += 16) {
            uint32_t n = (chunk - off > 16) ? 16 : (chunk - off);
            emit_hex_line(addr + done + off, &buf[off], n);
        }
        done += chunk;
    }
    usb_cdc_puts("OK\r\n");
}
