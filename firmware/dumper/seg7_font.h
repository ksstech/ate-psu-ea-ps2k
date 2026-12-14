#ifndef SEG7_FONT_H_
#define SEG7_FONT_H_

#include <stdint.h>

/* HT1621B digit byte bit assignments on the EA-PS 2000B front LCD */
#define SEG_D  (1U << 0)
#define SEG_E  (1U << 1)
#define SEG_F  (1U << 2)
#define SEG_A  (1U << 3)
#define SEG_DP (1U << 4)
#define SEG_C  (1U << 5)
#define SEG_G  (1U << 6)
#define SEG_B  (1U << 7)

static const uint8_t s_seg7_first_char = 0x2D; /* '-' */
static const uint8_t s_seg7_glyphs[] = {
    SEG_G,                                               /* '-' */
    0,                                                   /* '.' */
    SEG_G | SEG_B | SEG_C,                               /* '/' (-1) */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,       /* '0' */
    SEG_B | SEG_C,                                       /* '1' */
    SEG_A | SEG_B | SEG_G | SEG_E | SEG_D,               /* '2' */
    SEG_A | SEG_B | SEG_G | SEG_C | SEG_D,               /* '3' */
    SEG_F | SEG_G | SEG_B | SEG_C,                       /* '4' */
    SEG_A | SEG_F | SEG_G | SEG_C | SEG_D,               /* '5' */
    SEG_A | SEG_F | SEG_G | SEG_E | SEG_C | SEG_D,       /* '6' */
    SEG_A | SEG_B | SEG_C | SEG_F,                       /* '7' */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G, /* '8' */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,       /* '9' */
    0, 0, 0,                                             /* ':', ';', '<' */
    SEG_G | SEG_D,                                       /* '=' */
    0, 0, 0,                                             /* '>', '?', '@' */
    SEG_A | SEG_B | SEG_C | SEG_E | SEG_F | SEG_G,       /* 'A' */
    SEG_F | SEG_E | SEG_D | SEG_C | SEG_G,               /* 'b' */
    SEG_A | SEG_F | SEG_E | SEG_D,                       /* 'C' */
    SEG_B | SEG_C | SEG_D | SEG_E | SEG_G,               /* 'd' */
    SEG_A | SEG_F | SEG_E | SEG_D | SEG_G,               /* 'E' */
    SEG_A | SEG_F | SEG_E | SEG_G,                       /* 'F' */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,       /* 'g' */
    SEG_F | SEG_E | SEG_C | SEG_G,                       /* 'h' */
    SEG_C,                                               /* 'i' */
    SEG_B | SEG_C | SEG_D | SEG_E,                       /* 'J' */
    SEG_F | SEG_E | SEG_C | SEG_G | SEG_A,               /* 'k' */
    SEG_F | SEG_E | SEG_D,                               /* 'L' */
    SEG_A | SEG_B | SEG_F | SEG_D,                       /* 'M' */
    SEG_A | SEG_B | SEG_C | SEG_E | SEG_F,               /* 'N' */
    SEG_C | SEG_D | SEG_E | SEG_G,                       /* 'o' */
    SEG_A | SEG_B | SEG_F | SEG_E | SEG_G,               /* 'P' */
    SEG_A | SEG_B | SEG_C | SEG_F | SEG_G,               /* 'q' */
    SEG_E | SEG_G,                                       /* 'r' */
    SEG_A | SEG_F | SEG_G | SEG_C | SEG_D,               /* 'S' */
    SEG_F | SEG_E | SEG_D | SEG_G,                       /* 't' */
    SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,               /* 'U' */
    SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,               /* 'V' */
    SEG_A | SEG_C | SEG_D | SEG_E,                       /* 'W' */
    SEG_A | SEG_G | SEG_D,                               /* 'X' */
    SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,               /* 'y' */
    SEG_A | SEG_B | SEG_G | SEG_E | SEG_D                /* 'Z' */
};

#endif /* SEG7_FONT_H_ */
