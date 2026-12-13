#ifndef APP_KEYPAD_H_
#define APP_KEYPAD_H_

#include <stdint.h>

typedef enum {
    ENC_CH1_V = 0,
    ENC_CH1_I = 1,
    ENC_CH2_V = 2,
    ENC_CH2_I = 3,
} enc_id_t;

#define KEY_CH1_PRESET (1U << 0)
#define KEY_CH1_ONOFF  (1U << 1)
#define KEY_CH1_VPUSH  (1U << 2)
#define KEY_CH1_IPUSH  (1U << 3)
#define KEY_CH2_PRESET (1U << 4)
#define KEY_CH2_ONOFF  (1U << 5)
#define KEY_CH2_VPUSH  (1U << 6)
#define KEY_CH2_IPUSH  (1U << 7)
#define KEY_TRACKING   (1U << 8)

void     keypad_init(void);
void     keypad_poll_ms(uint32_t dt_ms);
uint16_t keypad_take_pressed(void);
uint16_t keypad_held_mask(void);
int32_t  keypad_take_enc_delta(enc_id_t enc);
uint8_t  keypad_get_enc_ab(enc_id_t enc);

#endif
