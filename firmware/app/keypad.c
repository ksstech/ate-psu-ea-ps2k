#include "keypad.h"
#include "app_board.h"

static volatile uint8_t  s_enc_ab[4];
static volatile int8_t   s_enc_acc[4];
static volatile int8_t   s_enc_last_dir[4];
static volatile uint8_t  s_enc_fast_cnt[4];
static volatile int32_t  s_enc_delta[4];
static volatile uint32_t s_enc_last_ms[4];

static uint16_t          s_key_stable  = 0;
static uint16_t          s_key_pressed = 0;
static uint8_t           s_key_cnt[9];

// Standard 16-entry Gray-code quadrature table: index = (prev_ab << 2) | cur_ab
// CW: 00->10->11->01->00 (+1); CCW: 00->01->11->10->00 (-1); bounce cancels to 0
static const int8_t k_qtab[16] = {
     0, -1, +1,  0,
    +1,  0,  0, -1,
    -1,  0,  0, +1,
     0, +1, -1,  0,
};

static inline uint8_t read_ab(uint32_t g, uint8_t bit_a, uint8_t bit_b) {
    uint8_t a = !(g & BV(bit_a));
    uint8_t b = !(g & BV(bit_b));
    return (uint8_t)((a << 1) | b);
}

static void quad_step(uint8_t id, uint8_t ab) {
    uint8_t prev = s_enc_ab[id] & 3U;
    if (ab == prev) return;
    s_enc_ab[id] = ab;

    int8_t step = k_qtab[(prev << 2) | ab];
    if (step == 0) return;

    int8_t acc = (int8_t)(s_enc_acc[id] + step);
    if (acc >= 4 || acc <= -4) {
        int8_t dir = (acc > 0) ? 1 : -1;
        uint32_t now = millis();
        uint32_t dt = now - s_enc_last_ms[id];
        int32_t mult = 1;
        // Require 2 consecutive fast clicks in same direction before accelerating
        if (dir == s_enc_last_dir[id] && dt >= 8U && dt < 55U) {
            if (s_enc_fast_cnt[id] < 10) s_enc_fast_cnt[id]++;
            if (s_enc_fast_cnt[id] >= 2) {
                mult = (dt < 25U) ? 5 : 2;
            }
        } else {
            s_enc_fast_cnt[id] = 0;
        }
        s_enc_last_ms[id]  = now;
        s_enc_last_dir[id] = dir;
        s_enc_delta[id]   += (int32_t)dir * mult;
        acc = 0;
    }
    s_enc_acc[id] = acc;
}

void EINT3_IRQHandler(void) {
    for (int guard = 0; guard < 8; guard++) {
        uint32_t p0_stat = LPC_GPIOINT->IO0.STATF | LPC_GPIOINT->IO0.STATR;
        if (p0_stat) LPC_GPIOINT->IO0.CLR = p0_stat;
        uint32_t p2_stat = LPC_GPIOINT->IO2.STATF | LPC_GPIOINT->IO2.STATR;
        if (p2_stat) LPC_GPIOINT->IO2.CLR = p2_stat;

        uint32_t g0 = LPC_GPIO[0].PIN;
        uint32_t g2 = LPC_GPIO[2].PIN;

        quad_step(ENC_CH1_V, read_ab(g0, ENC_A_CH1_VOLT_BIT, ENC_B_CH1_VOLT_BIT));
        quad_step(ENC_CH1_I, read_ab(g0, ENC_A_CH1_CURR_BIT, ENC_B_CH1_CURR_BIT));
        quad_step(ENC_CH2_V, read_ab(g2, ENC_A_CH2_VOLT_BIT, ENC_B_CH2_VOLT_BIT));
        quad_step(ENC_CH2_I, read_ab(g2, ENC_A_CH2_CURR_BIT, ENC_B_CH2_CURR_BIT));

        if (!p0_stat && !p2_stat) break;
    }
}

static uint16_t read_raw_keys(void) {
    uint32_t g0 = LPC_GPIO[0].PIN;
    uint32_t g2 = LPC_GPIO[2].PIN;
    uint16_t m = 0;
    if (!(g0 & BV(BTN_CH1_PRESET_BIT))) m |= KEY_CH1_PRESET;
    if (!(g0 & BV(BTN_CH1_ON_OFF_BIT))) m |= KEY_CH1_ONOFF;
    if (!(g0 & BV(BTN_CH1_VOLT_BIT)))   m |= KEY_CH1_VPUSH;
    if (!(g0 & BV(BTN_CH1_CURR_BIT)))   m |= KEY_CH1_IPUSH;
    if (!(g2 & BV(BTN_CH2_PRESET_BIT))) m |= KEY_CH2_PRESET;
    if (!(g2 & BV(BTN_CH2_ON_OFF_BIT))) m |= KEY_CH2_ONOFF;
    if (!(g2 & BV(BTN_CH2_VOLT_BIT)))   m |= KEY_CH2_VPUSH;
    if (!(g2 & BV(BTN_CH2_CURR_BIT)))   m |= KEY_CH2_IPUSH;
    if (!(g0 & BV(BTN_TRACKING_BIT)))   m |= KEY_TRACKING;
    return m;
}

// 25 ms per-key integration debounce advancing by actual elapsed ms (A4)
void keypad_poll_ms(uint32_t dt_ms) {
    if (dt_ms == 0U) return;
    if (dt_ms > 25U) dt_ms = 25U;
    uint16_t raw = read_raw_keys();
    for (uint8_t i = 0; i < 9; i++) {
        uint16_t bit = (uint16_t)(1U << i);
        if (raw & bit) {
            if (s_key_cnt[i] < 25U) {
                uint32_t next = (uint32_t)s_key_cnt[i] + dt_ms;
                s_key_cnt[i] = (next >= 25U) ? 25U : (uint8_t)next;
                if (s_key_cnt[i] == 25U && !(s_key_stable & bit)) {
                    s_key_stable  |= bit;
                    s_key_pressed |= bit;
                }
            }
        } else {
            if (s_key_cnt[i] > 0U) {
                s_key_cnt[i] = (dt_ms >= s_key_cnt[i]) ? 0U : (uint8_t)(s_key_cnt[i] - dt_ms);
                if (s_key_cnt[i] == 0U) {
                    s_key_stable &= (uint16_t)~bit;
                }
            }
        }
    }
}

uint16_t keypad_take_pressed(void) {
    uint16_t p = s_key_pressed;
    s_key_pressed = 0;
    return p;
}

uint16_t keypad_held_mask(void) {
    return s_key_stable;
}

int32_t keypad_take_enc_delta(enc_id_t enc) {
    NVIC_DisableIRQ(EINT3_IRQn);
    int32_t d = s_enc_delta[enc];
    s_enc_delta[enc] = 0;
    NVIC_EnableIRQ(EINT3_IRQn);
    return d;
}

uint8_t keypad_get_enc_ab(enc_id_t enc) {
    return (enc < 4) ? (s_enc_ab[enc] & 3U) : 0;
}

void keypad_init(void) {
    uint32_t g0 = LPC_GPIO[0].PIN;
    uint32_t g2 = LPC_GPIO[2].PIN;
    s_enc_ab[ENC_CH1_V] = read_ab(g0, ENC_A_CH1_VOLT_BIT, ENC_B_CH1_VOLT_BIT);
    s_enc_ab[ENC_CH1_I] = read_ab(g0, ENC_A_CH1_CURR_BIT, ENC_B_CH1_CURR_BIT);
    s_enc_ab[ENC_CH2_V] = read_ab(g2, ENC_A_CH2_VOLT_BIT, ENC_B_CH2_VOLT_BIT);
    s_enc_ab[ENC_CH2_I] = read_ab(g2, ENC_A_CH2_CURR_BIT, ENC_B_CH2_CURR_BIT);
    for (int i = 0; i < 4; i++) {
        s_enc_acc[i] = 0;
        s_enc_last_dir[i] = 0;
        s_enc_fast_cnt[i] = 0;
        s_enc_delta[i] = 0;
    }
    s_key_stable = read_raw_keys();

    uint32_t p0_enc = BV(ENC_A_CH1_VOLT_BIT) | BV(ENC_B_CH1_VOLT_BIT) |
                      BV(ENC_A_CH1_CURR_BIT) | BV(ENC_B_CH1_CURR_BIT);
    uint32_t p2_enc = BV(ENC_A_CH2_VOLT_BIT) | BV(ENC_B_CH2_VOLT_BIT) |
                      BV(ENC_A_CH2_CURR_BIT) | BV(ENC_B_CH2_CURR_BIT);

    LPC_GPIOINT->IO0.CLR = 0xFFFFFFFFUL;
    LPC_GPIOINT->IO2.CLR = 0xFFFFFFFFUL;
    LPC_GPIOINT->IO0.ENF = p0_enc;
    LPC_GPIOINT->IO0.ENR = p0_enc;
    LPC_GPIOINT->IO2.ENF = p2_enc;
    LPC_GPIOINT->IO2.ENR = p2_enc;

    NVIC_SetPriority(EINT3_IRQn, 3);
    NVIC_EnableIRQ(EINT3_IRQn);
}
