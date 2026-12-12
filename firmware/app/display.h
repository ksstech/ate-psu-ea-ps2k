#ifndef APP_DISPLAY_H_
#define APP_DISPLAY_H_

#include <stdbool.h>
#include <stdint.h>

// Annunciator bitmask for virtual LCD snapshot and rendering
#define DISP_FLAG_ON        (1U << 0)
#define DISP_FLAG_OFF       (1U << 1)
#define DISP_FLAG_CV        (1U << 2)
#define DISP_FLAG_CC        (1U << 3)
#define DISP_FLAG_OVP       (1U << 4)
#define DISP_FLAG_OCP       (1U << 5)
#define DISP_FLAG_OT        (1U << 6)
#define DISP_FLAG_REMOTE    (1U << 7)
#define DISP_FLAG_PRESET    (1U << 8)
#define DISP_FLAG_VFINE     (1U << 9)
#define DISP_FLAG_IFINE     (1U << 10)
#define DISP_FLAG_LOCK      (1U << 11)

void display_init(void);
void display_show_text(uint8_t ch, const char text8[8], uint16_t flags);
void display_show_vi(uint8_t ch, uint32_t mv_10, uint32_t ma, uint16_t flags);
void display_get_snapshot(uint8_t ch, char text_out[12], uint16_t *flags_out);

#endif
