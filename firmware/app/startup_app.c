#include "chip.h"
#include "updater_abi.h"

#define WEAK     __attribute__((weak))
#define ALIAS(f) __attribute__((weak, alias(#f)))

extern void SystemInit(void);
extern int  main(void);
extern void _vStackTop(void);

void ResetISR(void) __attribute__((naked, section(".after_vectors")));
void ResetISR_C(void) __attribute__((noreturn, used, section(".after_vectors")));
void FaultRecoveryHandler(void);
WEAK void IntDefaultHandler(void);

void NMI_Handler(void)        ALIAS(IntDefaultHandler);
void HardFault_Handler(void)  ALIAS(FaultRecoveryHandler);
void MemManage_Handler(void)  ALIAS(FaultRecoveryHandler);
void BusFault_Handler(void)   ALIAS(FaultRecoveryHandler);
void UsageFault_Handler(void) ALIAS(FaultRecoveryHandler);
void SVC_Handler(void)        ALIAS(IntDefaultHandler);
void DebugMon_Handler(void)   ALIAS(IntDefaultHandler);
void PendSV_Handler(void)     ALIAS(IntDefaultHandler);
void SysTick_Handler(void)    ALIAS(IntDefaultHandler);

void WDT_IRQHandler(void)         ALIAS(IntDefaultHandler);
void TIMER0_IRQHandler(void)      ALIAS(IntDefaultHandler);
void TIMER1_IRQHandler(void)      ALIAS(IntDefaultHandler);
void TIMER2_IRQHandler(void)      ALIAS(IntDefaultHandler);
void TIMER3_IRQHandler(void)      ALIAS(IntDefaultHandler);
void UART0_IRQHandler(void)       ALIAS(IntDefaultHandler);
void UART1_IRQHandler(void)       ALIAS(IntDefaultHandler);
void UART2_IRQHandler(void)       ALIAS(IntDefaultHandler);
void UART3_IRQHandler(void)       ALIAS(IntDefaultHandler);
void PWM1_IRQHandler(void)        ALIAS(IntDefaultHandler);
void I2C0_IRQHandler(void)        ALIAS(IntDefaultHandler);
void I2C1_IRQHandler(void)        ALIAS(IntDefaultHandler);
void I2C2_IRQHandler(void)        ALIAS(IntDefaultHandler);
void SPI_IRQHandler(void)         ALIAS(IntDefaultHandler);
void SSP0_IRQHandler(void)        ALIAS(IntDefaultHandler);
void SSP1_IRQHandler(void)        ALIAS(IntDefaultHandler);
void PLL0_IRQHandler(void)        ALIAS(IntDefaultHandler);
void RTC_IRQHandler(void)         ALIAS(IntDefaultHandler);
void EINT0_IRQHandler(void)       ALIAS(IntDefaultHandler);
void EINT1_IRQHandler(void)       ALIAS(IntDefaultHandler);
void EINT2_IRQHandler(void)       ALIAS(IntDefaultHandler);
void EINT3_IRQHandler(void)       ALIAS(IntDefaultHandler);
void ADC_IRQHandler(void)         ALIAS(IntDefaultHandler);
void BOD_IRQHandler(void)         ALIAS(IntDefaultHandler);
void USB_IRQHandler(void)         ALIAS(IntDefaultHandler);
void CAN_IRQHandler(void)         ALIAS(IntDefaultHandler);
void DMA_IRQHandler(void)         ALIAS(IntDefaultHandler);
void I2S_IRQHandler(void)         ALIAS(IntDefaultHandler);
void ETH_IRQHandler(void)         ALIAS(IntDefaultHandler);
void RIT_IRQHandler(void)         ALIAS(IntDefaultHandler);
void MCPWM_IRQHandler(void)       ALIAS(IntDefaultHandler);
void QEI_IRQHandler(void)         ALIAS(IntDefaultHandler);
void PLL1_IRQHandler(void)        ALIAS(IntDefaultHandler);
void USBActivity_IRQHandler(void) ALIAS(IntDefaultHandler);
void CANActivity_IRQHandler(void) ALIAS(IntDefaultHandler);

extern void (*const g_pfnVectors[])(void);

// PS2000T bootloader jumps to 0x2000|1: harmless MSP slide -> ldr.w pc, [pc, #24] -> 0x2020
__attribute__((used, section(".isr_vector")))
void (*const g_pfnVectors[])(void) = {
    &_vStackTop,
    (void (*)(void))0xF018F8DFUL,
    NMI_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    0,
    ResetISR,
    0,
    0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,
    WDT_IRQHandler,
    TIMER0_IRQHandler,
    TIMER1_IRQHandler,
    TIMER2_IRQHandler,
    TIMER3_IRQHandler,
    UART0_IRQHandler,
    UART1_IRQHandler,
    UART2_IRQHandler,
    UART3_IRQHandler,
    PWM1_IRQHandler,
    I2C0_IRQHandler,
    I2C1_IRQHandler,
    I2C2_IRQHandler,
    SPI_IRQHandler,
    SSP0_IRQHandler,
    SSP1_IRQHandler,
    PLL0_IRQHandler,
    RTC_IRQHandler,
    EINT0_IRQHandler,
    EINT1_IRQHandler,
    EINT2_IRQHandler,
    EINT3_IRQHandler,
    ADC_IRQHandler,
    BOD_IRQHandler,
    USB_IRQHandler,
    CAN_IRQHandler,
    DMA_IRQHandler,
    I2S_IRQHandler,
    ETH_IRQHandler,
    RIT_IRQHandler,
    MCPWM_IRQHandler,
    QEI_IRQHandler,
    PLL1_IRQHandler,
    USBActivity_IRQHandler,
    CANActivity_IRQHandler,
};

extern unsigned int __data_section_table;
extern unsigned int __data_section_table_end;
extern unsigned int __bss_section_table;
extern unsigned int __bss_section_table_end;

void ResetISR(void) {
    __asm volatile(
        "cpsid i             \n"
        "ldr r0, =_vStackTop \n"
        "msr msp, r0         \n"
        "bl  ResetISR_C      \n"
    );
}

void ResetISR_C(void) {
    // Check updater/recovery request BEFORE enabling WDT (WDT is disabled after reset)
    uint32_t g0 = LPC_RTC->GPREG[0];
    uint32_t g1 = LPC_RTC->GPREG[1];
    bool wdt_tripped = (LPC_WWDT->MOD & WWDT_WDMOD_WDTOF) != 0;
    if (wdt_tripped) {
        LPC_WWDT->MOD &= ~WWDT_WDMOD_WDTOF;
    }
    if (updater_is_present() &&
        (g0 == BOOT_MAGIC_UPDATER || g0 == BOOT_MAGIC_FAULT || wdt_tripped ||
         (g1 >= 2U && g1 <= 16U))) {
        updater_jump_now(wdt_tripped ? BOOT_MAGIC_FAULT : g0);
    }

    // Track consecutive unfinished boots (main clears GPREG[1]=0 once healthy)
    LPC_RTC->GPREG[1] = (g1 < 16U) ? (g1 + 1U) : 1U;

    SCB->VTOR = (uint32_t)g_pfnVectors;
    __DSB();
    __ISB();

    unsigned int *tbl = &__data_section_table;
    while (tbl < &__data_section_table_end) {
        unsigned int *src = (unsigned int *)(*tbl++);
        unsigned int *dst = (unsigned int *)(*tbl++);
        unsigned int len  = *tbl++;
        for (unsigned int i = 0; i < len; i += 4) *dst++ = *src++;
    }
    while (tbl < &__bss_section_table_end) {
        unsigned int *dst = (unsigned int *)(*tbl++);
        unsigned int len  = *tbl++;
        for (unsigned int i = 0; i < len; i += 4) *dst++ = 0;
    }

    SystemInit();
    __enable_irq();
    main();
    NVIC_SystemReset();
    while (1) {}
}

void FaultRecoveryHandler(void) {
    __disable_irq();
    // Hold both risers safely in reset, flag fault, and reset so WDT clears before 0xB000
    LPC_GPIO[1].CLR = (1UL << 14);
    LPC_GPIO[4].CLR = (1UL << 28);
    LPC_RTC->GPREG[0] = BOOT_MAGIC_FAULT;
    NVIC_SystemReset();
    while (1) {}
}

void IntDefaultHandler(void) {
    while (1) {}
}
