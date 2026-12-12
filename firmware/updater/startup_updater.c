#include "chip.h"
#include "updater_abi.h"

#define WEAK     __attribute__((weak))
#define ALIAS(f) __attribute__((weak, alias(#f)))

extern void SystemInit(void);
extern int  main(void);
extern void _vStackTop(void);
extern unsigned int _etext, _data, _edata, _bss, _ebss;

void ResetISR(void) __attribute__((naked, section(".after_vectors")));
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
void USB_IRQHandler(void)     ALIAS(IntDefaultHandler);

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
    (void (*)(void))UPDATER_MAGIC, // Slot 7 (0xB01C): "UPD1" presence signature
    0, 0, 0,
    SVC_Handler,
    DebugMon_Handler,
    0,
    PendSV_Handler,
    SysTick_Handler,
    // External IRQs 0..34 (only IRQ 24 = USB_IRQHandler active)
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 0..3
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 4..7
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 8..11
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 12..15
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 16..19
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 20..23
    USB_IRQHandler,                                                             // 24: USB
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 25..28
    IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, IntDefaultHandler, // 29..32
    IntDefaultHandler, IntDefaultHandler,                                       // 33..34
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
    SCB->VTOR = (uint32_t)g_pfnVectors;
    __DSB();
    __ISB();

    unsigned int *src = &_etext;
    unsigned int *dst = &_data;
    while (dst < &_edata) *dst++ = *src++;
    dst = &_bss;
    while (dst < &_ebss) *dst++ = 0;

    SystemInit();
    __enable_irq();
    main();
    NVIC_SystemReset();
    while (1) {}
}

void IntDefaultHandler(void) {
    while (1) {}
}
