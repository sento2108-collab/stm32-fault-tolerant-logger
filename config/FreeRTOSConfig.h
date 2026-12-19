/**
 * @file FreeRTOSConfig.h
 * @brief Kernel configuration for the STM32F103 target and the POSIX simulator.
 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* ---- Scheduler ------------------------------------------------------------ */
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configTICK_RATE_HZ                      1000
#define configMAX_PRIORITIES                    5
#define configMAX_TASK_NAME_LEN                 10
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                 1

/* ---- Memory: static only (no heap, no malloc after init) ------------------ */
#define configSUPPORT_STATIC_ALLOCATION         1
#define configSUPPORT_DYNAMIC_ALLOCATION        0
#define configKERNEL_PROVIDED_STATIC_MEMORY     0   /* idle memory: app/rtos_hooks.c */

/* ---- Features --------------------------------------------------------------- */
#define configUSE_MUTEXES                       1   /* priority inheritance */
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configUSE_TASK_NOTIFICATIONS            1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   2   /* [0] UART RX, [1] UART TX done */
#define configUSE_QUEUE_SETS                    0
#define configUSE_TIMERS                        0
#define configUSE_CO_ROUTINES                   0
#define configQUEUE_REGISTRY_SIZE               0
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0
#define configGENERATE_RUN_TIME_STATS           0

/* ---- Hooks & checks ---------------------------------------------------------- */
#define configUSE_IDLE_HOOK                     1
#define configUSE_MALLOC_FAILED_HOOK            0
#define configCHECK_FOR_STACK_OVERFLOW          2   /* pattern check at each switch */
#define configRECORD_STACK_HIGH_ADDRESS         1

#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskDelayUntil                 1
#define INCLUDE_uxTaskGetStackHighWaterMark     1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_vTaskDelete                     0
#define INCLUDE_uxTaskPriorityGet               0
#define INCLUDE_vTaskPrioritySet                0

void app_assert_failed(const char *file, int line);
#define configASSERT(x) do { if ((x) == 0) { app_assert_failed(__FILE__, __LINE__); } } while (0)

#ifdef SIM_HOST
/* ---- POSIX simulator --------------------------------------------------------
 * Tasks are pthreads; the tick is SIGALRM. The tick hook runs the virtual
 * IWDG countdown. Stack sizes are not representative of the target.        */
#define configMINIMAL_STACK_SIZE                ((unsigned short)8192)
#define configUSE_TICK_HOOK                     1
#undef  configUSE_IDLE_HOOK
#define configUSE_IDLE_HOOK                     0
#undef  configCHECK_FOR_STACK_OVERFLOW
#define configCHECK_FOR_STACK_OVERFLOW          0

#else
/* ---- STM32F103C8T6 (Cortex-M3, 72 MHz) --------------------------------------- */
#include <stdint.h>
extern uint32_t SystemCoreClock;              /* 72 MHz (HSE) or 64 MHz (HSI fallback) */
#define configCPU_CLOCK_HZ                      (SystemCoreClock)
#define configMINIMAL_STACK_SIZE                ((unsigned short)96)  /* words */
#define configUSE_TICK_HOOK                     0
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1   /* CLZ instruction */

/* STM32F1 implements 4 priority bits (RM0008 / PM0056: NVIC_IPR uses bits 7:4).
 * IRQs that call FreeRTOS "FromISR" APIs must have a numeric priority >=
 * configMAX_SYSCALL_INTERRUPT_PRIORITY (i.e. logically lower or equal).   */
#define configPRIO_BITS                         4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY 15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY         (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

/* Map the port's handlers straight into the vector table. */
#define vPortSVCHandler     SVC_Handler
#define xPortPendSVHandler  PendSV_Handler
#define xPortSysTickHandler SysTick_Handler
#endif

#endif /* FREERTOS_CONFIG_H */
