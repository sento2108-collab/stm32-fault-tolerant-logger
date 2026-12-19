/**
 * @file bsp_stm32f103.c
 * @brief Register-level board support for the Blue Pill (STM32F103C8T6).
 *
 * Pinout (see docs/hardware.md):
 *   PA9  USART1_TX  (AF push-pull)      PA10 USART1_RX (input pull-up)
 *   PB6  I2C1_SCL   (AF open-drain)     PB7  I2C1_SDA  (AF open-drain), 4.7k pull-ups
 *   PA5  SPI1_SCK   PA6 SPI1_MISO       PA7  SPI1_MOSI     PA4 flash CS (GPIO)
 *   PC13 LED (active low)
 */
#include "bsp.h"
#include "stm32f103.h"
#include "common.h"
#include "ring_buffer.h"
#include "i2c_recovery.h"
#include "fault_log.h"
#include "FreeRTOS.h"
#include "task.h"

uint32_t SystemCoreClock = 8000000u;   /* HSI after reset; updated by clock_init() */
static uint32_t s_pclk1 = 8000000u;
static uint32_t s_pclk2 = 8000000u;
static reset_cause_t s_reset_cause;

/* .noinit: not touched by Reset_Handler, survives soft / watchdog reset. */
static uint8_t s_noinit[64] __attribute__((section(".noinit"), aligned(4)));

/* ========================================================================== */
/*  Clocks, GPIO, timing                                                       */
/* ========================================================================== */

/* HSE 8 MHz -> PLL x9 = 72 MHz SYSCLK, APB1 = 36 MHz, APB2 = 72 MHz.
 * Falls back to HSI/2 x16 = 64 MHz if the crystal does not start. */
static void clock_init(void)
{
    uint32_t timeout = 100000u;
    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY) && --timeout) {
    }
    bool hse = timeout != 0u;

    FLASH_ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;   /* 2 wait states > 48 MHz */
    RCC->CFGR = RCC_CFGR_PPRE1_DIV2 |
                (hse ? (RCC_CFGR_PLLSRC_HSE | RCC_CFGR_PLLMUL(9)) : RCC_CFGR_PLLMUL(16));
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {
    }
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS_MASK) != RCC_CFGR_SWS_PLL) {
    }
    SystemCoreClock = hse ? 72000000u : 64000000u;
    s_pclk2 = SystemCoreClock;
    s_pclk1 = SystemCoreClock / 2u;
}

static void gpio_mode(GPIO_TypeDef *port, unsigned pin, uint32_t mode)
{
    __IO uint32_t *reg = (pin < 8u) ? &port->CRL : &port->CRH;
    unsigned shift = (pin & 7u) * 4u;
    *reg = (*reg & ~(0xFu << shift)) | (mode << shift);
}

static void dwt_init(void)
{
    DEMCR |= DEMCR_TRCENA;
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;          /* CYCCNTENA */
}

void bsp_delay_us(uint32_t us)
{
    uint32_t start = DWT_CYCCNT;
    uint32_t cycles = us * (SystemCoreClock / 1000000u);
    while ((DWT_CYCCNT - start) < cycles) {
    }
}

static uint32_t us_now(void)
{
    return DWT_CYCCNT / (SystemCoreClock / 1000000u);
}

static reset_cause_t read_reset_cause(void)
{
    uint32_t csr = RCC->CSR;
    RCC->CSR |= RCC_CSR_RMVF;   /* clear flags for the next boot */
    if (csr & RCC_CSR_LPWRRSTF) return RESET_LOW_POWER;
    if (csr & RCC_CSR_WWDGRSTF) return RESET_WWDG;
    if (csr & RCC_CSR_IWDGRSTF) return RESET_IWDG;
    if (csr & RCC_CSR_SFTRSTF)  return RESET_SOFTWARE;
    if (csr & RCC_CSR_PORRSTF)  return RESET_POWER_ON;   /* POR also sets PINRSTF */
    if (csr & RCC_CSR_PINRSTF)  return RESET_PIN;
    return RESET_UNKNOWN;
}

/* ========================================================================== */
/*  USART1: RX via DMA1 ch5 circular + IDLE line, TX via DMA1 ch4              */
/* ========================================================================== */
#define UART_BAUD        115200u
#define UART_RX_DMA_SIZE 64u
#define UART_IRQ_PRIO    6u     /* >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY (5) */

static uint8_t s_rx_dma[UART_RX_DMA_SIZE];
static uint8_t s_rx_storage[256];
static ring_buffer_t s_rx_rb;
static uint16_t s_rx_last;                  /* DMA write index already consumed */
static uint8_t s_tx_buf[96];
static TaskHandle_t s_rx_task;
static TaskHandle_t s_tx_task;

static void uart_init(void)
{
    gpio_mode(GPIOA, 9, GPIO_AF_PP_50MHZ);
    gpio_mode(GPIOA, 10, GPIO_IN_PULL);
    GPIOA->BSRR = 1u << 10;                 /* pull-up keeps RX idle-high if unplugged */

    USART1->BRR = (s_pclk2 + UART_BAUD / 2u) / UART_BAUD;   /* 625 = 39.0625 @72 MHz */
    USART1->CR3 = USART_CR3_DMAR | USART_CR3_DMAT;

    DMA_Channel_TypeDef *rx = DMA1_CH(DMA_CH_USART1_RX);
    rx->CCR = 0;
    rx->CPAR = (uint32_t)&USART1->DR;
    rx->CMAR = (uint32_t)s_rx_dma;
    rx->CNDTR = UART_RX_DMA_SIZE;
    rx->CCR = DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_HTIE | DMA_CCR_TCIE | DMA_CCR_PL_HIGH;

    DMA_Channel_TypeDef *tx = DMA1_CH(DMA_CH_USART1_TX);
    tx->CCR = 0;
    tx->CPAR = (uint32_t)&USART1->DR;
    tx->CCR = DMA_CCR_MINC | DMA_CCR_DIR | DMA_CCR_TCIE | DMA_CCR_PL_MED;

    (void)rb_init(&s_rx_rb, s_rx_storage, sizeof(s_rx_storage));
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_IDLEIE;
}

void bsp_uart_start(void *rx_task)
{
    s_rx_task = (TaskHandle_t)rx_task;
    s_rx_last = 0;
    DMA1_CH(DMA_CH_USART1_RX)->CCR |= DMA_CCR_EN;
    nvic_enable(DMA1_Channel5_IRQn, UART_IRQ_PRIO);
    nvic_enable(DMA1_Channel4_IRQn, UART_IRQ_PRIO);
    nvic_enable(USART1_IRQn, UART_IRQ_PRIO);
}

/* Move bytes the DMA has written since last time into the ring buffer.
 * Called on IDLE line (end of a burst), half-transfer and transfer-complete,
 * so latency is one character time after the sender pauses, and the DMA can
 * never lap us unnoticed while a long burst is streaming in. */
static void uart_rx_collect_isr(void)
{
    uint16_t pos = (uint16_t)(UART_RX_DMA_SIZE - DMA1_CH(DMA_CH_USART1_RX)->CNDTR);
    if (pos == UART_RX_DMA_SIZE) {
        pos = 0;
    }
    if (pos != s_rx_last) {
        if (pos > s_rx_last) {
            (void)rb_write(&s_rx_rb, &s_rx_dma[s_rx_last], pos - s_rx_last);
        } else {
            (void)rb_write(&s_rx_rb, &s_rx_dma[s_rx_last], UART_RX_DMA_SIZE - s_rx_last);
            (void)rb_write(&s_rx_rb, s_rx_dma, pos);
        }
        s_rx_last = pos;
        if (s_rx_task != NULL) {
            BaseType_t woken = pdFALSE;
            vTaskNotifyGiveIndexedFromISR(s_rx_task, 0, &woken);
            portYIELD_FROM_ISR(woken);
        }
    }
}

void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;
    if (sr & (USART_SR_IDLE | USART_SR_ORE)) {
        (void)USART1->DR;                   /* SR then DR read clears IDLE/ORE (RM0008 §27.6.1) */
        uart_rx_collect_isr();
    }
}

void DMA1_Channel5_IRQHandler(void)
{
    DMA1_IFCR = DMA_ISR_GIF(DMA_CH_USART1_RX);
    uart_rx_collect_isr();
}

void DMA1_Channel4_IRQHandler(void)
{
    DMA1_IFCR = DMA_ISR_GIF(DMA_CH_USART1_TX);
    DMA1_CH(DMA_CH_USART1_TX)->CCR &= ~DMA_CCR_EN;
    if (s_tx_task != NULL) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveIndexedFromISR(s_tx_task, 1, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

bool bsp_uart_wait_rx(uint32_t timeout_ms)
{
    if (rb_count(&s_rx_rb) > 0u) {
        return true;
    }
    (void)ulTaskNotifyTakeIndexed(0, pdTRUE, pdMS_TO_TICKS(timeout_ms));
    return rb_count(&s_rx_rb) > 0u;
}

size_t bsp_uart_read(uint8_t *buf, size_t max)
{
    return rb_read(&s_rx_rb, buf, max);
}

int bsp_uart_write(const uint8_t *data, size_t len)
{
    while (len > 0u) {
        size_t n = (len < sizeof(s_tx_buf)) ? len : sizeof(s_tx_buf);
        for (size_t i = 0; i < n; i++) {
            s_tx_buf[i] = data[i];
        }
        s_tx_task = xTaskGetCurrentTaskHandle();
        (void)ulTaskNotifyTakeIndexed(1, pdTRUE, 0);          /* drop stale completion */

        DMA_Channel_TypeDef *tx = DMA1_CH(DMA_CH_USART1_TX);
        tx->CMAR = (uint32_t)s_tx_buf;
        tx->CNDTR = (uint32_t)n;
        tx->CCR |= DMA_CCR_EN;

        /* 96 bytes at 115200 Bd = 8.3 ms; 20 ms means the DMA is stuck. */
        if (ulTaskNotifyTakeIndexed(1, pdTRUE, pdMS_TO_TICKS(20)) == 0u) {
            tx->CCR &= ~DMA_CCR_EN;
            return ERR_TIMEOUT;
        }
        data += n;
        len -= n;
    }
    return ERR_OK;
}

uint32_t bsp_uart_rx_overflows(void)
{
    return s_rx_rb.overflow;
}

/* ========================================================================== */
/*  I2C1 master, 100 kHz, polled with timeouts (SHT31 transactions are short)  */
/* ========================================================================== */
#define I2C_TIMEOUT_US 2000u

static void i2c_hw_init(void)
{
    I2C1->CR1 = I2C_CR1_SWRST;              /* clears a stuck BUSY flag too */
    I2C1->CR1 = 0;
    uint32_t mhz = s_pclk1 / 1000000u;
    I2C1->CR2 = mhz;                        /* FREQ = PCLK1 in MHz */
    I2C1->CCR = s_pclk1 / (2u * 100000u);   /* Sm: Thigh = Tlow = CCR * Tpclk1 -> 180 */
    I2C1->TRISE = mhz + 1u;                 /* 1000 ns max rise time in Sm */
    I2C1->CR1 = I2C_CR1_PE;
}

static void i2c_init(void)
{
    gpio_mode(GPIOB, 6, GPIO_AF_OD_50MHZ);
    gpio_mode(GPIOB, 7, GPIO_AF_OD_50MHZ);
    i2c_hw_init();
}

/* Wait for SR1 flag; map error flags to codes. */
static int i2c_wait(uint32_t flag)
{
    uint32_t start = us_now();
    for (;;) {
        uint32_t sr1 = I2C1->SR1;
        if (sr1 & flag) {
            return ERR_OK;
        }
        if (sr1 & I2C_SR1_AF) {
            I2C1->SR1 = (uint16_t)~I2C_SR1_AF;   /* rc_w0 */
            return ERR_NACK;
        }
        if (sr1 & (I2C_SR1_BERR | I2C_SR1_ARLO)) {
            I2C1->SR1 = (uint16_t)~(I2C_SR1_BERR | I2C_SR1_ARLO);
            return ERR_BUS;
        }
        if ((us_now() - start) > I2C_TIMEOUT_US) {
            return ERR_TIMEOUT;
        }
    }
}

static int i2c_start(uint8_t addr_rw)
{
    if (I2C1->SR2 & I2C_SR2_BUSY) {
        return ERR_BUS;                      /* SDA/SCL held low: needs bus recovery */
    }
    I2C1->CR1 |= I2C_CR1_START;
    int rc = i2c_wait(I2C_SR1_SB);
    if (rc != ERR_OK) {
        return rc;
    }
    I2C1->DR = addr_rw;
    return i2c_wait(I2C_SR1_ADDR);
}

static int i2c_fail(int rc)
{
    I2C1->CR1 |= I2C_CR1_STOP;
    I2C1->CR1 &= ~(I2C_CR1_POS | I2C_CR1_ACK);
    return rc;
}

static int i2c1_write(void *ctx, uint8_t addr, const uint8_t *data, size_t len)
{
    (void)ctx;
    int rc = i2c_start((uint8_t)(addr << 1));
    if (rc != ERR_OK) {
        return i2c_fail(rc);
    }
    (void)I2C1->SR1;
    (void)I2C1->SR2;                         /* clear ADDR */
    for (size_t i = 0; i < len; i++) {
        if ((rc = i2c_wait(I2C_SR1_TXE)) != ERR_OK) {
            return i2c_fail(rc);
        }
        I2C1->DR = data[i];
    }
    if ((rc = i2c_wait(I2C_SR1_BTF)) != ERR_OK) {
        return i2c_fail(rc);
    }
    I2C1->CR1 |= I2C_CR1_STOP;
    return ERR_OK;
}

/* Master receiver following the RM0008 §26.3.3 / AN2824 sequences for
 * N = 1, N = 2 and N > 2 (the last bytes need ACK/STOP set at exact points). */
static int i2c1_read(void *ctx, uint8_t addr, uint8_t *buf, size_t len)
{
    (void)ctx;
    int rc;
    if (len == 0u) {
        return ERR_ARG;
    }
    I2C1->CR1 |= I2C_CR1_ACK;
    rc = i2c_start((uint8_t)((addr << 1) | 1u));
    if (rc != ERR_OK) {
        return i2c_fail(rc);
    }

    if (len == 1u) {
        I2C1->CR1 &= ~I2C_CR1_ACK;
        taskENTER_CRITICAL();
        (void)I2C1->SR1;
        (void)I2C1->SR2;
        I2C1->CR1 |= I2C_CR1_STOP;
        taskEXIT_CRITICAL();
        if ((rc = i2c_wait(I2C_SR1_RXNE)) != ERR_OK) {
            return i2c_fail(rc);
        }
        buf[0] = (uint8_t)I2C1->DR;
    } else if (len == 2u) {
        I2C1->CR1 |= I2C_CR1_POS;
        taskENTER_CRITICAL();
        (void)I2C1->SR1;
        (void)I2C1->SR2;
        I2C1->CR1 &= ~I2C_CR1_ACK;
        taskEXIT_CRITICAL();
        if ((rc = i2c_wait(I2C_SR1_BTF)) != ERR_OK) {
            return i2c_fail(rc);
        }
        taskENTER_CRITICAL();
        I2C1->CR1 |= I2C_CR1_STOP;
        buf[0] = (uint8_t)I2C1->DR;
        taskEXIT_CRITICAL();
        buf[1] = (uint8_t)I2C1->DR;
        I2C1->CR1 &= ~I2C_CR1_POS;
    } else {
        size_t i = 0;
        (void)I2C1->SR1;
        (void)I2C1->SR2;
        while (len - i > 3u) {
            if ((rc = i2c_wait(I2C_SR1_RXNE)) != ERR_OK) {
                return i2c_fail(rc);
            }
            buf[i++] = (uint8_t)I2C1->DR;
        }
        /* DataN-2 in DR, DataN-1 in shift register */
        if ((rc = i2c_wait(I2C_SR1_BTF)) != ERR_OK) {
            return i2c_fail(rc);
        }
        I2C1->CR1 &= ~I2C_CR1_ACK;
        buf[i++] = (uint8_t)I2C1->DR;
        if ((rc = i2c_wait(I2C_SR1_BTF)) != ERR_OK) {
            return i2c_fail(rc);
        }
        taskENTER_CRITICAL();
        I2C1->CR1 |= I2C_CR1_STOP;
        buf[i++] = (uint8_t)I2C1->DR;
        taskEXIT_CRITICAL();
        buf[i++] = (uint8_t)I2C1->DR;
    }

    uint32_t start = us_now();
    while ((I2C1->CR1 & I2C_CR1_STOP) && (us_now() - start) < I2C_TIMEOUT_US) {
    }
    return ERR_OK;
}

static const i2c_bus_t s_i2c = { i2c1_write, i2c1_read, NULL };

const i2c_bus_t *bsp_i2c(void)
{
    return &s_i2c;
}

/* Bus recovery: PB6/PB7 temporarily become open-drain GPIOs. */
static void rec_scl(void *ctx, bool high) { (void)ctx; if (high) GPIOB->BSRR = 1u << 6; else GPIOB->BRR = 1u << 6; }
static void rec_sda(void *ctx, bool high) { (void)ctx; if (high) GPIOB->BSRR = 1u << 7; else GPIOB->BRR = 1u << 7; }
static bool rec_sda_read(void *ctx) { (void)ctx; return (GPIOB->IDR & (1u << 7)) != 0u; }
static void rec_delay(void *ctx, uint32_t us) { (void)ctx; bsp_delay_us(us); }

int bsp_i2c_recover(uint8_t *clocks_used)
{
    static const i2c_recovery_io_t io = { rec_scl, rec_sda, rec_sda_read, rec_delay, NULL };

    I2C1->CR1 &= ~I2C_CR1_PE;
    GPIOB->BSRR = (1u << 6) | (1u << 7);
    gpio_mode(GPIOB, 6, GPIO_OUT_OD_50MHZ);
    gpio_mode(GPIOB, 7, GPIO_OUT_OD_50MHZ);

    int rc = i2c_bus_recover(&io, clocks_used);

    gpio_mode(GPIOB, 6, GPIO_AF_OD_50MHZ);
    gpio_mode(GPIOB, 7, GPIO_AF_OD_50MHZ);
    i2c_hw_init();                            /* SWRST clears the latched BUSY flag */
    return rc;
}

/* ========================================================================== */
/*  SPI1 master for the W25Q32, mode 0, 18 MHz, software CS on PA4             */
/* ========================================================================== */
static void spi_init(void)
{
    gpio_mode(GPIOA, 4, GPIO_OUT_PP_50MHZ);
    GPIOA->BSRR = 1u << 4;                    /* CS idle high */
    gpio_mode(GPIOA, 5, GPIO_AF_PP_50MHZ);
    gpio_mode(GPIOA, 6, GPIO_IN_FLOATING);
    gpio_mode(GPIOA, 7, GPIO_AF_PP_50MHZ);
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_BR_DIV4 | SPI_CR1_SSM | SPI_CR1_SSI;
    SPI1->CR1 |= SPI_CR1_SPE;
}

static void spi_select(void *ctx, bool active)
{
    (void)ctx;
    if (active) {
        GPIOA->BRR = 1u << 4;
    } else {
        while (SPI1->SR & SPI_SR_BSY) {
        }
        GPIOA->BSRR = 1u << 4;
    }
}

/* Polled full-duplex transfer: at 18 MHz a byte takes 0.44 us, less than the
 * cost of setting up DMA + an interrupt for the 16-byte records we move. */
static int spi_transfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len)
{
    (void)ctx;
    for (size_t i = 0; i < len; i++) {
        uint32_t guard = 10000u;
        while (!(SPI1->SR & SPI_SR_TXE) && --guard) {
        }
        SPI1->DR = tx ? tx[i] : 0xFFu;
        guard = 10000u;
        while (!(SPI1->SR & SPI_SR_RXNE) && --guard) {
        }
        if (guard == 0u) {
            return ERR_TIMEOUT;
        }
        uint8_t b = (uint8_t)SPI1->DR;
        if (rx) {
            rx[i] = b;
        }
    }
    return ERR_OK;
}

static const spi_dev_t s_spi = { spi_select, spi_transfer, NULL };

const spi_dev_t *bsp_flash_spi(void)
{
    return &s_spi;
}

/* ========================================================================== */
/*  IWDG: LSI ~40 kHz / 64 = 625 Hz, reload 1250 -> 2.0 s nominal              */
/*  (LSI is specified 30..60 kHz: 1.33 .. 2.67 s, DS5319 "LSI characteristics") */
/* ========================================================================== */
#define IWDG_PRESCALER_64 4u
#define IWDG_RELOAD       1250u

void bsp_iwdg_start(void)
{
    DBGMCU_CR |= DBGMCU_CR_DBG_IWDG_STOP;     /* don't reset while halted in the debugger */
    IWDG->KR = IWDG_KEY_UNLOCK;
    IWDG->PR = IWDG_PRESCALER_64;
    IWDG->RLR = IWDG_RELOAD;
    while (IWDG->SR != 0u) {                   /* PVU/RVU: registers updated */
    }
    IWDG->KR = IWDG_KEY_REFRESH;
    IWDG->KR = IWDG_KEY_START;
}

void bsp_iwdg_refresh(void)
{
    IWDG->KR = IWDG_KEY_REFRESH;
}

uint32_t bsp_iwdg_timeout_ms(void)
{
    return (IWDG_RELOAD * 64u * 1000u) / 40000u;
}

/* ========================================================================== */
/*  Faults and reset                                                            */
/* ========================================================================== */
void *bsp_noinit(size_t size)
{
    return (size <= sizeof(s_noinit)) ? s_noinit : NULL;
}

void bsp_system_reset(void)
{
    __dsb();
    SCB->AIRCR = SCB_AIRCR_VECTKEY | SCB_AIRCR_SYSRESETREQ;
    __dsb();
    for (;;) {
    }
}

void bsp_force_hardfault(void)
{
    /* Branch to an address with bit0 = 0: the core would leave Thumb state,
     * which Cortex-M cannot -> UsageFault INVSTATE, escalated to HardFault
     * (UsageFault is not enabled in SHCSR). Expect CFSR = 0x00020000,
     * HFSR.FORCED = 1, stacked PC = 0x08000000. */
    void (*bad)(void) = (void (*)(void))0x08000000u;
    bad();
}

/* Called from the naked HardFault_Handler with the stacked exception frame:
 * frame[0..7] = r0, r1, r2, r3, r12, lr, pc, xpsr (PM0056 §2.3.7). */
__attribute__((used)) void hardfault_handler_c(uint32_t *frame)
{
    fault_log_record_hardfault(frame[6], frame[5], SCB->CFSR, SCB->HFSR, SCB->BFAR);
    bsp_system_reset();
}

/* EXC_RETURN bit 2 tells which stack the frame was pushed to (MSP or PSP). */
__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4            \n"
        "ite   eq                \n"
        "mrseq r0, msp           \n"
        "mrsne r0, psp           \n"
        "b     hardfault_handler_c \n");
}

/* ========================================================================== */
/*  Misc                                                                        */
/* ========================================================================== */
void bsp_led_toggle(void)
{
    GPIOC->ODR ^= 1u << 13;
}

void bsp_idle(void)
{
    __asm volatile("wfi");   /* Sleep mode: CPU clock stops, peripherals + DMA keep running */
}

void bsp_log(const char *fmt, ...)
{
    (void)fmt;               /* USART1 carries the binary protocol; no text logging */
}

reset_cause_t bsp_reset_cause(void)
{
    return s_reset_cause;
}

void bsp_init(void)
{
    s_reset_cause = read_reset_cause();
    clock_init();
    dwt_init();

    RCC->AHBENR |= RCC_AHBENR_DMA1EN;
    RCC->APB2ENR |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN |
                    RCC_APB2ENR_IOPCEN | RCC_APB2ENR_SPI1EN | RCC_APB2ENR_USART1EN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;

    gpio_mode(GPIOC, 13, GPIO_OUT_PP_2MHZ);
    GPIOC->BSRR = 1u << 13;                   /* LED off */

    uart_init();
    i2c_init();
    spi_init();
}

int main(void)
{
    bsp_init();
    extern void app_start(void);
    app_start();
    return 0;
}
