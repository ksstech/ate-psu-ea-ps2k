#ifndef BOARD_PINS_H_
#define BOARD_PINS_H_

#include "chip.h"

#define BV(x) (1UL << (x))

// Port 0: HC244#2 enables (keep low)
#define OE1_BIT         6
#define OE2_BIT         7
#define PORT0_DIR_MASK  (BV(OE1_BIT) | BV(OE2_BIT))

// Port 1: HT1621 LCD SPI, CH1 riser RESET/ISP, Tracking LED
#define SPI_CS0_BIT     1
#define SPI_RD_BIT      4
#define SPI_CLK_BIT     8
#define SPI_DAT_BIT     9
#define SPI_CS1_BIT     10
#define CH1_RESET_BIT   14
#define CH1_ISP_BIT     15
#define LED_TRACK_BIT   29

// Fixed parenthesization vs upstream UE gpiomap.h
#define PORT1_DIR_MASK  (BV(CH1_RESET_BIT) | BV(CH1_ISP_BIT) | BV(LED_TRACK_BIT) | \
                         BV(SPI_RD_BIT) | BV(SPI_CS0_BIT) | BV(SPI_CS1_BIT) | \
                         BV(SPI_DAT_BIT) | BV(SPI_CLK_BIT))

// Port 4: CH2 riser RESET/ISP
#define CH2_RESET_BIT   28
#define CH2_ISP_BIT     29
#define PORT4_DIR_MASK  (BV(CH2_RESET_BIT) | BV(CH2_ISP_BIT))

static inline void gpio_set(uint8_t port, uint8_t bit, bool high) {
    if (high) LPC_GPIO[port].SET = BV(bit);
    else      LPC_GPIO[port].CLR = BV(bit);
}

static inline void led_tracking(bool on) { gpio_set(1, LED_TRACK_BIT, !on); }

static inline void riser_reset(uint8_t ch, bool high) {
    if (ch == 0) gpio_set(1, CH1_RESET_BIT, high);
    else         gpio_set(4, CH2_RESET_BIT, high);
}

static inline void riser_isp(uint8_t ch, bool high) {
    if (ch == 0) gpio_set(1, CH1_ISP_BIT, high);
    else         gpio_set(4, CH2_ISP_BIT, high);
}

static inline LPC_USART_T *riser_uart(uint8_t ch) {
    return (ch == 0) ? LPC_UART0 : LPC_UART1;
}

uint32_t millis(void);
void     delay_ms(uint32_t ms);

#endif
