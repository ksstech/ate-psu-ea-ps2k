#include "chip.h"

#define WEAK     __attribute__((weak))
#define ALIAS(f) __attribute__((weak, alias(#f)))

extern void SystemInit(void);
extern int  main(void);
extern void _vStackTop(void);
extern unsigned int _bss, _ebss;

void ResetISR(void) __attribute__((naked, aligned(4), section(".after_vectors")));
void ResetISR_C(void) __attribute__((noreturn, used, section(".after_vectors")));
WEAK void IntDefaultHandler(void);

void NMI_Handler(void)        ALIAS(IntDefaultHandler);
void HardFault_Handler(void)  ALIAS(IntDefaultHandler);
void MemManage_Handler(void)  ALIAS(IntDefaultHandler);
void BusFault_Handler(void)   ALIAS(IntDefaultHandler);
void UsageFault_Handler(void) ALIAS(IntDefaultHandler);
void SVC_Handler(void)        ALIAS(IntDefaultHandler);
void DebugMon_Handler(void)   ALIAS(IntDefaultHandler);
void PendSV_Handler(void)     ALIAS(IntDefaultHandler);
void SysTick_Handler(void)    ALIAS(IntDefaultHandler);
void UART_IRQHandler(void)    ALIAS(IntDefaultHandler);

extern void (*const g_pfnVectors[])(void);

__attribute__((used, section(".isr_vector")))
void (*const g_pfnVectors[])(void) = {
    &_vStackTop,
    ResetISR,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    0, 0, 0, 0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,
    // External IRQs 0..24 (IRQ 21 = UART)
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 0..3
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 4..7
    IntDefaultHandler, IntDefaultHandler, 0, 0,                                 // 8..11
    IntDefaultHandler, 0, IntDefaultHandler, IntDefaultHandler,                 // 12..15
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 16..19
    IntDefaultHandler, UART_IRQHandler,   IntDefaultHandler, IntDefaultHandler, // 20..23
    IntDefaultHandler,                                                          // 24: ADC
};

void ResetISR(void) {
    __asm volatile(
        "cpsid i             \n"
        "ldr r0, =_vStackTop \n"
        "msr msp, r0         \n"
        "bl  ResetISR_C      \n"
    );
}

void ResetISR_C(void) {
    // Wait for ROM ISP "0\r\n" reply to finish shifting out at 115200 bps before changing PLL/UART
    for (volatile uint32_t i = 0; i < 20000U; i++) {
        if (LPC_USART->LSR & UART_LSR_TEMT) break;
    }

    SCB->VTOR = (uint32_t)g_pfnVectors;
    __DSB();
    __ISB();

    unsigned int *dst = &_bss;
    while (dst < &_ebss) *dst++ = 0;

    SystemInit();
    __enable_irq();
    main();
    while (1) {}
}

void IntDefaultHandler(void) {
    // Fail-safe: force output disable HIGH on any unhandled fault
    LPC_GPIO_PORT->B[0][17] = 1;
    while (1) {}
}
