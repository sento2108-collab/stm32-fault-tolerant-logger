/**
 * @file startup_stm32f103.c
 * @brief Vector table and reset handler for STM32F103x8 (medium density), in C.
 *
 * Reset_Handler: copy .data from flash, zero .bss, leave .noinit untouched
 * (fault record survives soft resets), then main().
 */
#include <stdint.h>

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
extern int main(void);

void Reset_Handler(void);
void Default_Handler(void);

#define WEAK_ALIAS __attribute__((weak, alias("Default_Handler")))
void NMI_Handler(void) WEAK_ALIAS;
void HardFault_Handler(void) WEAK_ALIAS;
void MemManage_Handler(void) WEAK_ALIAS;
void BusFault_Handler(void) WEAK_ALIAS;
void UsageFault_Handler(void) WEAK_ALIAS;
void SVC_Handler(void) WEAK_ALIAS;
void DebugMon_Handler(void) WEAK_ALIAS;
void PendSV_Handler(void) WEAK_ALIAS;
void SysTick_Handler(void) WEAK_ALIAS;
void DMA1_Channel4_IRQHandler(void) WEAK_ALIAS;
void DMA1_Channel5_IRQHandler(void) WEAK_ALIAS;
void USART1_IRQHandler(void) WEAK_ALIAS;

#define IRQ(n) [16 + (n)]

/* 16 system exceptions + 43 device IRQs (RM0008 Table 63). Unused entries
 * point to Default_Handler; designated initialisers keep the indices honest. */
__attribute__((section(".isr_vector"), used))
void (*const g_vectors[16 + 43])(void) = {
    [0] = (void (*)(void))(&_estack),
    [1] = Reset_Handler,
    [2] = NMI_Handler,
    [3] = HardFault_Handler,
    [4] = MemManage_Handler,
    [5] = BusFault_Handler,
    [6] = UsageFault_Handler,
    [11] = SVC_Handler,
    [12] = DebugMon_Handler,
    [14] = PendSV_Handler,
    [15] = SysTick_Handler,
    IRQ(0) = Default_Handler,  IRQ(1) = Default_Handler,  IRQ(2) = Default_Handler,
    IRQ(3) = Default_Handler,  IRQ(4) = Default_Handler,  IRQ(5) = Default_Handler,
    IRQ(6) = Default_Handler,  IRQ(7) = Default_Handler,  IRQ(8) = Default_Handler,
    IRQ(9) = Default_Handler,  IRQ(10) = Default_Handler, IRQ(11) = Default_Handler,
    IRQ(12) = Default_Handler, IRQ(13) = Default_Handler,
    IRQ(14) = DMA1_Channel4_IRQHandler,
    IRQ(15) = DMA1_Channel5_IRQHandler,
    IRQ(16) = Default_Handler, IRQ(17) = Default_Handler, IRQ(18) = Default_Handler,
    IRQ(19) = Default_Handler, IRQ(20) = Default_Handler, IRQ(21) = Default_Handler,
    IRQ(22) = Default_Handler, IRQ(23) = Default_Handler, IRQ(24) = Default_Handler,
    IRQ(25) = Default_Handler, IRQ(26) = Default_Handler, IRQ(27) = Default_Handler,
    IRQ(28) = Default_Handler, IRQ(29) = Default_Handler, IRQ(30) = Default_Handler,
    IRQ(31) = Default_Handler, IRQ(32) = Default_Handler, IRQ(33) = Default_Handler,
    IRQ(34) = Default_Handler, IRQ(35) = Default_Handler, IRQ(36) = Default_Handler,
    IRQ(37) = USART1_IRQHandler,
    IRQ(38) = Default_Handler, IRQ(39) = Default_Handler, IRQ(40) = Default_Handler,
    IRQ(41) = Default_Handler, IRQ(42) = Default_Handler,
};

void Reset_Handler(void)
{
    uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;) {
        *dst++ = *src++;
    }
    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0;
    }
    (void)main();
    for (;;) {
    }
}

/* Unexpected interrupt: spin; the IWDG will reset the part. */
void Default_Handler(void)
{
    for (;;) {
    }
}
