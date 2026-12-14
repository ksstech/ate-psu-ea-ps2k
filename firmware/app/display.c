#include "display.h"
#include "app_board.h"
#include "stopwatch.h"
#include "seg7_font.h"
#include <string.h>

#define HT_INIT_BITS 30
#define HT_INIT_WORD ((0b100UL << 27) | (0b000000010UL << 18) | (0b000000110UL << 9) | 0b001010010UL)
#define HT_WR_BITS   9
#define HT_WR_WORD   ((0b101UL << 6) | 0x3FUL)

static char     s_snap_txt[2][12];
static uint16_t s_snap_flags[2];
static uint8_t  s_last_raw[2][11];
static bool     s_dirty_init[2] = { true, true };

static void ht_cs(uint8_t mask) {
    gpio_set(1, SPI_CS0_BIT, !(mask & 1));
    gpio_set(1, SPI_CS1_BIT, !(mask & 2));
}

static void ht_xfer(uint32_t data, uint8_t bits) {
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

static void ht_flush(uint8_t ch, const uint8_t buf[11]) {
    if (ch > 1) return;
    if (!s_dirty_init[ch] && memcmp(s_last_raw[ch], buf, 11) == 0) return;
    memcpy(s_last_raw[ch], buf, 11);
    s_dirty_init[ch] = false;
    ht_cs((uint8_t)(1U << ch));
    ht_xfer(HT_WR_WORD, HT_WR_BITS);
    for (int i = 0; i < 11; i++) ht_xfer(buf[i], 8);
    ht_cs(0);
}

static uint8_t glyph_for(char ch) {
    uint8_t c = (uint8_t)ch;
    if (c >= 'a' && c <= 'z') c -= 0x20;
    uint32_t idx = (uint32_t)(c - s_seg7_first_char);
    return (idx < sizeof(s_seg7_glyphs)) ? s_seg7_glyphs[idx] : 0;
}

static void apply_flags(uint8_t buf[11], uint16_t flags, bool show_units) {
    buf[2] |= 0x80; // Divider bar
    if (show_units) {
        buf[2] |= (1U << 3) | (1U << 0); // V and A units
    }
    if (flags & DISP_FLAG_ON)     buf[2] |= (1U << 5);
    if (flags & DISP_FLAG_OFF)    buf[2] |= (1U << 6);
    if (flags & DISP_FLAG_CV)     buf[7] |= (1U << 4); // Digit 4 DP = CV
    if (flags & DISP_FLAG_CC)     buf[2] |= (1U << 1);
    if (flags & DISP_FLAG_OVP)    buf[1] |= (1U << 7);
    if (flags & DISP_FLAG_OCP)    buf[1] |= (1U << 5);
    if (flags & DISP_FLAG_OT)     buf[2] |= (1U << 2);
    if (flags & DISP_FLAG_REMOTE) buf[1] |= (1U << 1);
    if (flags & DISP_FLAG_PRESET) buf[0] |= (1U << 2);
    if (flags & DISP_FLAG_VFINE)  buf[0] |= (1U << 3);
    if (flags & DISP_FLAG_IFINE)  buf[3] |= (1U << 4); // Digit 8 DP = CurrFine
    if (flags & DISP_FLAG_LOCK)   buf[1] |= (1U << 3);
}

void display_init(void) {
    gpio_set(1, SPI_RD_BIT, true);
    ht_cs(0);
    StopWatch_DelayUs(1000);
    ht_cs(3);
    ht_xfer(HT_INIT_WORD, HT_INIT_BITS);
    ht_cs(0);
    StopWatch_DelayUs(10);
    s_dirty_init[0] = true;
    s_dirty_init[1] = true;
}

void display_show_text(uint8_t ch, const char text8[8], uint16_t flags) {
    if (ch > 1) return;
    uint8_t buf[11];
    memset(buf, 0, sizeof(buf));
    for (int i = 0; i < 8; i++) {
        char c = text8[i] ? text8[i] : ' ';
        buf[10 - i] = glyph_for(c);
        s_snap_txt[ch][i] = c;
    }
    s_snap_txt[ch][8] = '\0';
    s_snap_flags[ch] = flags;
    apply_flags(buf, flags, false);
    ht_flush(ch, buf);
}

// Formats voltage (in 10 mV units, e.g. 4200 = 42.00 V) and current (in mA, e.g. 6000 = 6.000 A)
void display_show_vi(uint8_t ch, uint32_t v_centiv, uint32_t i_ma, uint16_t flags) {
    if (ch > 1) return;
    if (v_centiv > 9999U) v_centiv = 9999U;
    if (i_ma > 9999U)     i_ma = 9999U;

    uint8_t buf[11];
    memset(buf, 0, sizeof(buf));

    char vd[4] = {
        (v_centiv >= 1000U) ? (char)('0' + (v_centiv / 1000U) % 10U) : ' ',
        (char)('0' + (v_centiv / 100U) % 10U),
        (char)('0' + (v_centiv / 10U)  % 10U),
        (char)('0' + (v_centiv % 10U)),
    };
    char id[4] = {
        (char)('0' + (i_ma / 1000U) % 10U),
        (char)('0' + (i_ma / 100U)  % 10U),
        (char)('0' + (i_ma / 10U)   % 10U),
        (char)('0' + (i_ma % 10U)),
    };

    for (int i = 0; i < 4; i++) {
        buf[10 - i] = glyph_for(vd[i]);
        buf[6 - i]  = glyph_for(id[i]);
    }
    buf[9] |= (1U << 4); // Voltage decimal point (XX.XX)
    buf[6] |= (1U << 4); // Current decimal point (X.XXX)
    apply_flags(buf, flags, true);
    ht_flush(ch, buf);

    // Human-readable virtual LCD snapshot: "XX.XX X.XXX" (11 chars + NUL)
    s_snap_txt[ch][0] = vd[0];
    s_snap_txt[ch][1] = vd[1];
    s_snap_txt[ch][2] = '.';
    s_snap_txt[ch][3] = vd[2];
    s_snap_txt[ch][4] = vd[3];
    s_snap_txt[ch][5] = ' ';
    s_snap_txt[ch][6] = id[0];
    s_snap_txt[ch][7] = '.';
    s_snap_txt[ch][8] = id[1];
    s_snap_txt[ch][9] = id[2];
    s_snap_txt[ch][10] = id[3];
    s_snap_txt[ch][11] = '\0';
    s_snap_flags[ch] = flags;
}

void display_get_snapshot(uint8_t ch, char text_out[12], uint16_t *flags_out) {
    if (ch > 1) return;
    memcpy(text_out, s_snap_txt[ch], 12);
    if (flags_out) *flags_out = s_snap_flags[ch];
}
