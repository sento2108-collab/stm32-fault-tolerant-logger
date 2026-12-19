/**
 * @file bsp_host.c
 * @brief bsp.h implemented on top of the simulator models (MCU process side).
 */
#define _XOPEN_SOURCE 700   /* ucontext_t on macOS */
#define _DARWIN_C_SOURCE
#define _GNU_SOURCE
#include "bsp.h"
#include "sim.h"
#include "common.h"
#include "ring_buffer.h"
#include "i2c_recovery.h"
#include "fault_log.h"
#include "FreeRTOS.h"
#include "task.h"

#include <errno.h>
#include <stddef.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define IWDG_TIMEOUT_MS 2000u   /* same as target: LSI 40 kHz, /64, reload 1250 */

static sim_shared_t *S;
static int s_uart_fd = -1;
static const char *s_flash_path;
static uint32_t s_boot_ms;

static ring_buffer_t s_rx_rb;
static uint8_t s_rx_storage[512];

static volatile int32_t s_iwdg_remaining = -1;   /* -1: not started */

/* ------------------------------------------------------------------------ */
uint32_t sim_millis(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

void bsp_log(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    uint32_t t = sim_millis() - s_boot_ms;
    fprintf(stderr, "[mcu %4u.%03u] %s\n", (unsigned)(t / 1000u), (unsigned)(t % 1000u), line);
}

/* ---- HardFault emulation: SIGSEGV/SIGBUS -> same fault_log path as target */
static void fault_handler(int sig, siginfo_t *info, void *uctx)
{
    uint32_t pc = 0, lr = 0;
#if defined(__APPLE__)
    /* The kernel only 8-byte aligns the ucontext it passes; copy the
     * mcontext pointer out instead of dereferencing a misaligned struct. */
    mcontext_t mc;
    memcpy(&mc, (const char *)uctx + offsetof(ucontext_t, uc_mcontext), sizeof(mc));
#if defined(__aarch64__)
    pc = (uint32_t)mc->__ss.__pc;
    lr = (uint32_t)mc->__ss.__lr;
#else
    pc = (uint32_t)mc->__ss.__rip;
#endif
#elif defined(__linux__) && defined(__x86_64__)
    ucontext_t *uc = (ucontext_t *)uctx;
    pc = (uint32_t)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__linux__) && defined(__aarch64__)
    ucontext_t *uc = (ucontext_t *)uctx;
    pc = (uint32_t)uc->uc_mcontext.pc;
    lr = (uint32_t)uc->uc_mcontext.regs[30];
#else
    (void)uctx;
#endif
    /* No real SCB on the host: report a synthetic precise bus fault
     * (CFSR.PRECISERR | BFARVALID) with the faulting address in BFAR. */
    fault_log_record_hardfault(pc, lr, 0x00008200u, 0x40000000u,
                               (uint32_t)(uintptr_t)info->si_addr);
    static const char msg[] = "[mcu] *** HardFault (signal) -> fault record saved, system reset ***\n";
    (void)!write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)sig;
    _exit(SIM_EXIT_SOFT_RESET);
}

void sim_mcu_run(sim_shared_t *shared, int uart_fd, const char *flash_path)
{
    S = shared;
    s_uart_fd = uart_fd;
    s_flash_path = flash_path;
    s_boot_ms = sim_millis();

    bsp_init();
    extern void app_start(void);
    app_start();
    _exit(1);
}

/* ------------------------------------------------------------------------ */
void bsp_init(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = fault_handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    (void)rb_init(&s_rx_rb, s_rx_storage, sizeof(s_rx_storage));
    if (sim_w25q_open(S, s_flash_path) != 0) {
        _exit(2);
    }
    sim_sht31_init(S);
}

reset_cause_t bsp_reset_cause(void)
{
    return (reset_cause_t)S->reset_cause;
}

/* ---- I2C ----------------------------------------------------------------- */
static int i2c_write(void *ctx, uint8_t addr, const uint8_t *d, size_t n)
{
    (void)ctx;
    return sim_sht31_i2c_write(addr, d, (unsigned)n);
}

static int i2c_read(void *ctx, uint8_t addr, uint8_t *d, size_t n)
{
    (void)ctx;
    return sim_sht31_i2c_read(addr, d, (unsigned)n);
}

static const i2c_bus_t s_i2c = { i2c_write, i2c_read, NULL };

const i2c_bus_t *bsp_i2c(void)
{
    return &s_i2c;
}

static void rec_scl(void *ctx, bool high) { (void)ctx; sim_sht31_scl(high); }
static void rec_sda(void *ctx, bool high) { (void)ctx; (void)high; }
static bool rec_sda_read(void *ctx) { (void)ctx; return sim_sht31_sda(); }
static void rec_delay(void *ctx, uint32_t us) { (void)ctx; bsp_delay_us(us); }

int bsp_i2c_recover(uint8_t *clocks_used)
{
    static const i2c_recovery_io_t io = { rec_scl, rec_sda, rec_sda_read, rec_delay, NULL };
    return i2c_bus_recover(&io, clocks_used);
}

/* ---- SPI ----------------------------------------------------------------- */
static void spi_select(void *ctx, bool active)
{
    (void)ctx;
    sim_w25q_select(active);
}

static int spi_transfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len)
{
    (void)ctx;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = sim_w25q_xfer_byte(tx ? tx[i] : 0xFF);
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

/* ---- UART on the pseudo-terminal ------------------------------------------ */
void bsp_uart_start(void *rx_task)
{
    (void)rx_task;
}

static void uart_poll(void)
{
    uint8_t tmp[128];
    for (;;) {
        ssize_t n = read(s_uart_fd, tmp, sizeof(tmp));
        if (n <= 0) {
            break;
        }
        (void)rb_write(&s_rx_rb, tmp, (size_t)n);
    }
}

bool bsp_uart_wait_rx(uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    for (;;) {
        uart_poll();
        if (rb_count(&s_rx_rb) > 0u) {
            return true;
        }
        if ((xTaskGetTickCount() - start) >= pdMS_TO_TICKS(timeout_ms)) {
            return false;
        }
        vTaskDelay(1);                       /* one tick, never a busy yield */
    }
}

size_t bsp_uart_read(uint8_t *buf, size_t max)
{
    uart_poll();
    return rb_read(&s_rx_rb, buf, max);
}

int bsp_uart_write(const uint8_t *data, size_t len)
{
    size_t off = 0;
    int retries = 0;
    while (off < len) {
        ssize_t n = write(s_uart_fd, data + off, len - off);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EINTR) {
            return ERR_BUS;
        }
        if (++retries > 100) {
            return ERR_TIMEOUT;          /* nobody reading the port */
        }
        vTaskDelay(1);                       /* one tick, never a busy yield */
    }
    return ERR_OK;
}

uint32_t bsp_uart_rx_overflows(void)
{
    return s_rx_rb.overflow;
}

/* ---- Watchdog: counted down in the tick hook (SIGALRM context) ------------ */
void bsp_iwdg_start(void)
{
    s_iwdg_remaining = (int32_t)IWDG_TIMEOUT_MS;
}

void bsp_iwdg_refresh(void)
{
    if (s_iwdg_remaining >= 0) {
        s_iwdg_remaining = (int32_t)IWDG_TIMEOUT_MS;
    }
}

uint32_t bsp_iwdg_timeout_ms(void)
{
    return IWDG_TIMEOUT_MS;
}

void vApplicationTickHook(void)
{
    if (s_iwdg_remaining > 0) {
        s_iwdg_remaining -= (int32_t)portTICK_PERIOD_MS;
        if (s_iwdg_remaining <= 0) {
            static const char msg[] = "[mcu] *** IWDG timeout -> hardware reset ***\n";
            (void)!write(STDERR_FILENO, msg, sizeof(msg) - 1);
            _exit(SIM_EXIT_IWDG);
        }
    }
}

/* ---- Reset / faults ------------------------------------------------------- */
void *bsp_noinit(size_t size)
{
    return (size <= SIM_NOINIT_SIZE) ? S->noinit : NULL;
}

void bsp_system_reset(void)
{
    _exit(SIM_EXIT_SOFT_RESET);
}

void bsp_force_hardfault(void)
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGSEGV);
    sigaddset(&set, SIGBUS);
    pthread_sigmask(SIG_UNBLOCK, &set, NULL);
    *(volatile uint32_t *)(uintptr_t)0x10u = 0xDEADBEEFu;   /* unmapped page */
}

/* ---- Misc ----------------------------------------------------------------- */
void bsp_led_toggle(void)
{
}

void bsp_delay_us(uint32_t us)
{
    usleep(us);
}

void bsp_idle(void)
{
}
