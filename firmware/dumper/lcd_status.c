#include "lcd_status.h"
#include "board_pins.h"
#include "stopwatch.h"
#include "seg7_font.h"
#include <string.h>

// HT1621 3-bit command IDs and 9-bit init commands
#define HT_INIT_BITS 30
#define HT_INIT_WORD ((0b100UL << 27) | (0b000000010UL << 18) | (0b000000110UL << 9) | 0b001010010UL)
#define HT_WR_BITS   9
#define HT_WR_WORD   ((0b101UL << 6) | 0x3FUL)

static void lcd_cs(uint8_t mask) {
    gpio_set(1, SPI_CS0_BIT, !(mask & 1));
    gpio_set(1, SPI_CS1_BIT, !(mask & 2));
}

static void lcd_xfer(uint32_t data, uint8_t bits) {
    uint32_t m = 1UL << (bits - 1);
    while (m) {
        gpio_set(1, SPI_CLK_BIT, false);
        gpio_set(1, SPI_DAT_BIT, (data & m) != 0);
        StopWatch_DelayUs(7);
        gpio_set(1, SPI_CLK_BIT, true);
        StopWatch_DelayUs(7);
        m >>= 1;
    }
}

static void lcd_write_buf(uint8_t cs_mask, const uint8_t buf[11]) {
    lcd_cs(cs_mask);
    lcd_xfer(HT_WR_WORD, HT_WR_BITS);
    for (int i = 0; i < 11; i++) lcd_xfer(buf[i], 8);
    lcd_cs(0);
}

static void lcd_encode_str(uint8_t buf[11], const char *s) {
    memset(buf, 0, 11);
    buf[2] = 0x80; // Divider line
    for (int i = 0; i < 8 && s[i]; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c >= 'a' && c <= 'z') c -= 0x20;
        uint32_t idx = (uint32_t)(c - s_seg7_first_char);
        if (idx < sizeof(s_seg7_glyphs)) buf[10 - i] = s_seg7_glyphs[idx];
    }
}

void lcd_init(void) {
    gpio_set(1, SPI_RD_BIT, true);
    lcd_cs(0);
    StopWatch_DelayUs(1000);
    lcd_cs(3);
    lcd_xfer(HT_INIT_WORD, HT_INIT_BITS);
    lcd_cs(0);
    StopWatch_DelayUs(10);
}

void lcd_show(const char *ch1_8, const char *ch2_8) {
    uint8_t buf[11];
    if (ch1_8) { lcd_encode_str(buf, ch1_8); lcd_write_buf(1, buf); }
    if (ch2_8) { lcd_encode_str(buf, ch2_8); lcd_write_buf(2, buf); }
}
