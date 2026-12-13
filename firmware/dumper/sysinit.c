#include "chip.h"
#include "board_pins.h"

const uint32_t OscRateIn    = 12000000;
const uint32_t RTCOscRateIn = 32768;

static volatile uint32_t s_ms = 0;

static const PINMUX_GRP_T s_pinmux[] = {
    {0, 2,  IOCON_MODE_INACT | IOCON_FUNC1}, // UART0 TXD (CH1 riser)
    {0, 3,  IOCON_MODE_INACT | IOCON_FUNC1}, // UART0 RXD (CH1 riser)
    {0, 15, IOCON_MODE_INACT | IOCON_FUNC1}, // UART1 TXD (CH2 riser)
    {0, 16, IOCON_MODE_INACT | IOCON_FUNC1}, // UART1 RXD (CH2 riser)
    {1, 30, IOCON_MODE_INACT | IOCON_FUNC2}, // USB VBUS
    {0, 29, IOCON_MODE_INACT | IOCON_FUNC1}, // USB D+
    {0, 30, IOCON_MODE_INACT | IOCON_FUNC1}, // USB D-
    {2, 9,  IOCON_MODE_INACT | IOCON_FUNC1}, // USB SoftConnect
};

void SystemInit(void) {
    Chip_IOCON_SetPinMuxing(LPC_IOCON, s_pinmux, sizeof(s_pinmux) / sizeof(s_pinmux[0]));
    // L3: raise flash wait states BEFORE switching PLL from 48 MHz (PS2000T) to 96 MHz
    Chip_SYSCTL_SetFLASHAccess(FLASHTIM_100MHZ_CPU);
    Chip_SetupXtalClocking(); // 12 MHz XTAL -> 96 MHz CCLK
}

void SysTick_Handler(void) {
    s_ms++;
}

uint32_t millis(void) {
    return s_ms;
}

void delay_ms(uint32_t ms) {
    uint32_t start = s_ms;
    while ((uint32_t)(s_ms - start) < ms) {
        __WFI();
    }
}
