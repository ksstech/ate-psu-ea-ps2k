#include "keypad.h"
#include "app_board.h"

static volatile int8_t   s_enc_state[4];
static volatile int32_t  s_enc_delta[4];
static volatile uint32_t s_enc_last_ms[4];

static uint16_t          s_key_stable  = 0;
static uint16_t          s_key_pressed = 0;
static uint8_t           s_key_cnt[9];

static void quad_step(uint8_t id, uint32_t ab) {
    int32_t old = s_enc_state[id];
    ab &= 3U;
    uint32_t tmp = ((uint32_t)old ^ ab) & 7U;
    if (tmp != 0b010 && tmp != 0b101 && tmp != 0b001 && tmp != 0b110) return;

    old = (old & ~3) | (int32_t)ab;
    old += (tmp == 0b010 || tmp == 0b101) ? 4 : -4;
    if (old <= -12 || old >= 12) {
        int32_t dir = (old < 0) ? -1 : 1;
        uint32_t now = millis();
        uint32_t dt = now - s_enc_last_ms[id];
        s_enc_last_ms[id] = now;
        // Smooth velocity acceleration: <25ms = 10x, <60ms = 4x, else 1x
        int32_t mult = (dt < 25U) ? 10 : (dt < 60U) ? 4 : 1;
        s_enc_delta[id] += dir * mult;
        old = (int32_t)ab;
    }
    s_enc_state[id] = (int8_t)old;
}

void EINT3_IRQHandler(void) {
    uint32_t p0_stat = LPC_GPIOINT->IO0.STATF | LPC_GPIOINT->IO0.STATR;
    if (p0_stat) LPC_GPIOINT->IO0.CLR = p0_stat;
    uint32_t p2_stat = LPC_GPIOINT->IO2.STATF | LPC_GPIOINT->IO2.STATR;
    if (p2_stat) LPC_GPIOINT->IO2.CLR = p2_stat;

    uint32_t g0 = LPC_GPIO[0].PIN;
    uint32_t g2 = LPC_GPIO[2].PIN;

    quad_step(ENC_CH1_V, (!(g0 & BV(ENC_B_CH1_VOLT_BIT))) | ((!(g0 & BV(ENC_A_CH1_VOLT_BIT))) << 1));
    quad_step(ENC_CH1_I, (!(g0 & BV(ENC_B_CH1_CURR_BIT))) | ((!(g0 & BV(ENC_A_CH1_CURR_BIT))) << 1));
    quad_step(ENC_CH2_V, (!(g2 & BV(ENC_B_CH2_VOLT_BIT))) | ((!(g2 & BV(ENC_A_CH2_VOLT_BIT))) << 1));
    quad_step(ENC_CH2_I, (!(g2 & BV(ENC_B_CH2_CURR_BIT))) | ((!(g2 & BV(ENC_A_CH2_CURR_BIT))) << 1));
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

// 25 ms per-key integration debounce called from 1 ms main loop tick
void keypad_poll_1ms(void) {
    uint16_t raw = read_raw_keys();
    for (uint8_t i = 0; i < 9; i++) {
        uint16_t bit = (uint16_t)(1U << i);
        if (raw & bit) {
            if (s_key_cnt[i] < 25) {
                s_key_cnt[i]++;
                if (s_key_cnt[i] == 25 && !(s_key_stable & bit)) {
                    s_key_stable  |= bit;
                    s_key_pressed |= bit;
                }
            }
        } else {
            if (s_key_cnt[i] > 0) {
                s_key_cnt[i]--;
                if (s_key_cnt[i] == 0) {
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

void keypad_init(void) {
    uint32_t g0 = LPC_GPIO[0].PIN;
    uint32_t g2 = LPC_GPIO[2].PIN;
    s_enc_state[ENC_CH1_V] = (int8_t)((!(g0 & BV(ENC_B_CH1_VOLT_BIT))) | ((!(g0 & BV(ENC_A_CH1_VOLT_BIT))) << 1));
    s_enc_state[ENC_CH1_I] = (int8_t)((!(g0 & BV(ENC_B_CH1_CURR_BIT))) | ((!(g0 & BV(ENC_A_CH1_CURR_BIT))) << 1));
    s_enc_state[ENC_CH2_V] = (int8_t)((!(g2 & BV(ENC_B_CH2_VOLT_BIT))) | ((!(g2 & BV(ENC_A_CH2_VOLT_BIT))) << 1));
    s_enc_state[ENC_CH2_I] = (int8_t)((!(g2 & BV(ENC_B_CH2_CURR_BIT))) | ((!(g2 & BV(ENC_A_CH2_CURR_BIT))) << 1));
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
