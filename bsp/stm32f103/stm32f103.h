/**
 * @file stm32f103.h
 * @brief Minimal register map for the peripherals this project uses.
 *
 * Written from the reference manual instead of pulling in the vendor CMSIS
 * device pack, to keep the firmware self-contained and every register access
 * traceable. Cross-check against:
 *   RM0008 rev 21  "STM32F101xx/102xx/103xx/105xx/107xx reference manual"
 *     §3.3 memory map, §7.3 RCC, §9.2 GPIO, §13 DMA, §19 IWDG, §25 SPI,
 *     §26 I2C, §27 USART
 *   PM0056          "STM32F10xxx Cortex-M3 programming manual" (SCB, NVIC)
 */
#ifndef STM32F103_H
#define STM32F103_H

#include <stdint.h>

#define __IO volatile

/* ---- RCC (RM0008 §7.3), base 0x4002 1000 ---------------------------------- */
typedef struct {
    __IO uint32_t CR, CFGR, CIR, APB2RSTR, APB1RSTR, AHBENR, APB2ENR, APB1ENR, BDCR, CSR;
} RCC_TypeDef;
#define RCC ((RCC_TypeDef *)0x40021000u)

#define RCC_CR_HSEON        (1u << 16)
#define RCC_CR_HSERDY       (1u << 17)
#define RCC_CR_PLLON        (1u << 24)
#define RCC_CR_PLLRDY       (1u << 25)
#define RCC_CFGR_SW_PLL     (2u << 0)
#define RCC_CFGR_SWS_MASK   (3u << 2)
#define RCC_CFGR_SWS_PLL    (2u << 2)
#define RCC_CFGR_PPRE1_DIV2 (4u << 8)
#define RCC_CFGR_PLLSRC_HSE (1u << 16)
#define RCC_CFGR_PLLMUL(x)  (((uint32_t)(x) - 2u) << 18)
#define RCC_AHBENR_DMA1EN   (1u << 0)
#define RCC_APB2ENR_AFIOEN  (1u << 0)
#define RCC_APB2ENR_IOPAEN  (1u << 2)
#define RCC_APB2ENR_IOPBEN  (1u << 3)
#define RCC_APB2ENR_IOPCEN  (1u << 4)
#define RCC_APB2ENR_SPI1EN  (1u << 12)
#define RCC_APB2ENR_USART1EN (1u << 14)
#define RCC_APB1ENR_I2C1EN  (1u << 21)
#define RCC_CSR_RMVF        (1u << 24)
#define RCC_CSR_PINRSTF     (1u << 26)
#define RCC_CSR_PORRSTF     (1u << 27)
#define RCC_CSR_SFTRSTF     (1u << 28)
#define RCC_CSR_IWDGRSTF    (1u << 29)
#define RCC_CSR_WWDGRSTF    (1u << 30)
#define RCC_CSR_LPWRRSTF    (1u << 31)

/* ---- Flash interface (RM0008 §3.3.3), base 0x4002 2000 --------------------- */
#define FLASH_ACR (*(__IO uint32_t *)0x40022000u)
#define FLASH_ACR_LATENCY_2 (2u << 0)   /* 48 MHz < SYSCLK <= 72 MHz */
#define FLASH_ACR_PRFTBE    (1u << 4)

/* ---- GPIO (RM0008 §9.2) ------------------------------------------------------ */
typedef struct {
    __IO uint32_t CRL, CRH, IDR, ODR, BSRR, BRR, LCKR;
} GPIO_TypeDef;
#define GPIOA ((GPIO_TypeDef *)0x40010800u)
#define GPIOB ((GPIO_TypeDef *)0x40010C00u)
#define GPIOC ((GPIO_TypeDef *)0x40011000u)

/* 4-bit CNF[1:0]:MODE[1:0] field values (RM0008 Table 20) */
#define GPIO_IN_FLOATING    0x4u
#define GPIO_IN_PULL        0x8u
#define GPIO_OUT_PP_2MHZ    0x2u
#define GPIO_OUT_PP_50MHZ   0x3u
#define GPIO_OUT_OD_50MHZ   0x7u
#define GPIO_AF_PP_50MHZ    0xBu
#define GPIO_AF_OD_50MHZ    0xFu

/* ---- DMA1 (RM0008 §13.4), base 0x4002 0000 ----------------------------------- */
typedef struct {
    __IO uint32_t CCR, CNDTR, CPAR, CMAR, RESERVED;
} DMA_Channel_TypeDef;
#define DMA1_ISR  (*(__IO uint32_t *)0x40020000u)
#define DMA1_IFCR (*(__IO uint32_t *)0x40020004u)
#define DMA1_CH(n) ((DMA_Channel_TypeDef *)(0x40020008u + 20u * ((n) - 1u)))
#define DMA_ISR_GIF(n)  (1u << (4u * ((n) - 1u) + 0u))
#define DMA_ISR_TCIF(n) (1u << (4u * ((n) - 1u) + 1u))
#define DMA_ISR_HTIF(n) (1u << (4u * ((n) - 1u) + 2u))
#define DMA_ISR_TEIF(n) (1u << (4u * ((n) - 1u) + 3u))
#define DMA_CCR_EN      (1u << 0)
#define DMA_CCR_TCIE    (1u << 1)
#define DMA_CCR_HTIE    (1u << 2)
#define DMA_CCR_TEIE    (1u << 3)
#define DMA_CCR_DIR     (1u << 4)   /* 1: memory -> peripheral */
#define DMA_CCR_CIRC    (1u << 5)
#define DMA_CCR_MINC    (1u << 7)
#define DMA_CCR_PL_MED  (1u << 12)
#define DMA_CCR_PL_HIGH (2u << 12)
/* Fixed request mapping (RM0008 Table 78): USART1_TX = ch4, USART1_RX = ch5 */
#define DMA_CH_USART1_TX 4u
#define DMA_CH_USART1_RX 5u

/* ---- USART (RM0008 §27.6) ------------------------------------------------------ */
typedef struct {
    __IO uint32_t SR, DR, BRR, CR1, CR2, CR3, GTPR;
} USART_TypeDef;
#define USART1 ((USART_TypeDef *)0x40013800u)
#define USART_SR_ORE    (1u << 3)
#define USART_SR_IDLE   (1u << 4)
#define USART_CR1_RE    (1u << 2)
#define USART_CR1_TE    (1u << 3)
#define USART_CR1_IDLEIE (1u << 4)
#define USART_CR1_UE    (1u << 13)
#define USART_CR3_DMAR  (1u << 6)
#define USART_CR3_DMAT  (1u << 7)

/* ---- I2C (RM0008 §26.6) --------------------------------------------------------- */
typedef struct {
    __IO uint32_t CR1, CR2, OAR1, OAR2, DR, SR1, SR2, CCR, TRISE;
} I2C_TypeDef;
#define I2C1 ((I2C_TypeDef *)0x40005400u)
#define I2C_CR1_PE      (1u << 0)
#define I2C_CR1_START   (1u << 8)
#define I2C_CR1_STOP    (1u << 9)
#define I2C_CR1_ACK     (1u << 10)
#define I2C_CR1_POS     (1u << 11)
#define I2C_CR1_SWRST   (1u << 15)
#define I2C_SR1_SB      (1u << 0)
#define I2C_SR1_ADDR    (1u << 1)
#define I2C_SR1_BTF     (1u << 2)
#define I2C_SR1_RXNE    (1u << 6)
#define I2C_SR1_TXE     (1u << 7)
#define I2C_SR1_BERR    (1u << 8)
#define I2C_SR1_ARLO    (1u << 9)
#define I2C_SR1_AF      (1u << 10)
#define I2C_SR2_BUSY    (1u << 1)

/* ---- SPI (RM0008 §25.5) ---------------------------------------------------------- */
typedef struct {
    __IO uint32_t CR1, CR2, SR, DR, CRCPR, RXCRCR, TXCRCR, I2SCFGR, I2SPR;
} SPI_TypeDef;
#define SPI1 ((SPI_TypeDef *)0x40013000u)
#define SPI_CR1_MSTR    (1u << 2)
#define SPI_CR1_BR_DIV4 (1u << 3)
#define SPI_CR1_SPE     (1u << 6)
#define SPI_CR1_SSI     (1u << 8)
#define SPI_CR1_SSM     (1u << 9)
#define SPI_SR_RXNE     (1u << 0)
#define SPI_SR_TXE      (1u << 1)
#define SPI_SR_BSY      (1u << 7)

/* ---- IWDG (RM0008 §19.4), base 0x4000 3000 ------------------------------------------ */
typedef struct {
    __IO uint32_t KR, PR, RLR, SR;
} IWDG_TypeDef;
#define IWDG ((IWDG_TypeDef *)0x40003000u)
#define IWDG_KEY_UNLOCK  0x5555u
#define IWDG_KEY_REFRESH 0xAAAAu
#define IWDG_KEY_START   0xCCCCu

/* ---- Debug MCU (RM0008 §31.16.3) --------------------------------------------------- */
#define DBGMCU_CR (*(__IO uint32_t *)0xE0042004u)
#define DBGMCU_CR_DBG_IWDG_STOP (1u << 8)

/* ---- Cortex-M3 system (PM0056 §4) ---------------------------------------------------- */
typedef struct {
    __IO uint32_t CPUID, ICSR, VTOR, AIRCR, SCR, CCR;
    __IO uint32_t SHPR[3];
    __IO uint32_t SHCSR, CFSR, HFSR, DFSR, MMFAR, BFAR, AFSR;
} SCB_TypeDef;
#define SCB ((SCB_TypeDef *)0xE000ED00u)
#define SCB_AIRCR_VECTKEY    (0x5FAu << 16)
#define SCB_AIRCR_SYSRESETREQ (1u << 2)

#define NVIC_ISER(n) (*(__IO uint32_t *)(0xE000E100u + 4u * (n)))
#define NVIC_IPR8(irq) (*(__IO uint8_t *)(0xE000E400u + (irq)))

#define DEMCR      (*(__IO uint32_t *)0xE000EDFCu)
#define DEMCR_TRCENA (1u << 24)
#define DWT_CTRL   (*(__IO uint32_t *)0xE0001000u)
#define DWT_CYCCNT (*(__IO uint32_t *)0xE0001004u)

/* IRQ numbers (RM0008 Table 63, medium-density devices) */
#define DMA1_Channel4_IRQn 14
#define DMA1_Channel5_IRQn 15
#define USART1_IRQn        37

static inline void nvic_enable(int irq, uint8_t prio)
{
    NVIC_IPR8(irq) = (uint8_t)(prio << 4);   /* STM32F1: 4 implemented bits [7:4] */
    NVIC_ISER((unsigned)irq >> 5) = 1u << ((unsigned)irq & 31u);
}

static inline void __dsb(void) { __asm volatile("dsb" ::: "memory"); }
static inline void __isb(void) { __asm volatile("isb" ::: "memory"); }

#endif /* STM32F103_H */
