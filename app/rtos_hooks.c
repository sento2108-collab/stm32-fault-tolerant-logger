/**
 * @file rtos_hooks.c
 * @brief FreeRTOS application hooks: idle sleep, stack overflow, assert.
 */
#include "app.h"
#include "fault_log.h"
#include <string.h>

/* Idle task memory (static allocation, no timer task since configUSE_TIMERS = 0). */
void vApplicationGetIdleTaskMemory(StaticTask_t **tcb, StackType_t **stack,
                                   configSTACK_DEPTH_TYPE *stack_words)
{
    static StaticTask_t s_idle_tcb;
    static StackType_t s_idle_stack[configMINIMAL_STACK_SIZE];
    *tcb = &s_idle_tcb;
    *stack = s_idle_stack;
    *stack_words = configMINIMAL_STACK_SIZE;
}

void vApplicationIdleHook(void)
{
    bsp_idle();   /* WFI: core sleeps until the next interrupt (SysTick, DMA, UART) */
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    uint8_t id = 0xFF;
    for (uint8_t i = 0; i < TASK_ID_COUNT; i++) {
        if (g_task[i] == task) {
            id = i;
        }
    }
    (void)name;
    fault_log_record(FAULT_STACK_OVERFLOW, id, 0);
    bsp_system_reset();
}

void app_assert_failed(const char *file, int line)
{
    (void)file;
    bsp_log("[assert] %s:%d", file, line);
    fault_log_record(FAULT_ASSERT, 0xFF, (uint32_t)line);
    bsp_system_reset();
}
