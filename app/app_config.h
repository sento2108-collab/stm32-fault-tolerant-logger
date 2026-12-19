/**
 * @file app_config.h
 * @brief Compile-time configuration: task layout, timing, flash map.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "flash_if.h"

#define APP_FW_VERSION_MAJOR 1u
#define APP_FW_VERSION_MINOR 0u
#define APP_PROTOCOL_VERSION 1u

/* ---- Tasks ----------------------------------------------------------------
 * Priority rationale (higher number = higher priority):
 *   Monitor  4  must run even when a worker misbehaves, to judge heartbeats
 *   Sensor   3  sampling period accuracy matters most
 *   Storage  2  flash writes can lag behind; the queue absorbs bursts
 *   Cli      1  human/PC interaction is the least time-critical
 */
#define APP_PRIO_MONITOR 4u
#define APP_PRIO_SENSOR  3u
#define APP_PRIO_STORAGE 2u
#define APP_PRIO_CLI     1u

/* Stack sizes in words (4 bytes on Cortex-M3). Sized from measured
 * high-water marks (GET_STATUS) plus ~30 % margin, see docs/memory_budget.md.
 * The POSIX simulator runs tasks on pthreads, so it needs far larger stacks. */
#ifdef SIM_HOST
#define APP_STACK(words) (8192u)
#else
#define APP_STACK(words) (words)
#endif
#define APP_STACK_MONITOR APP_STACK(128u)
#define APP_STACK_SENSOR  APP_STACK(160u)
#define APP_STACK_STORAGE APP_STACK(224u)
#define APP_STACK_CLI     APP_STACK(256u)

/* Supervisor ids (also reported as "culprit" in GET_FAULT_INFO). */
enum { TASK_ID_SENSOR = 0, TASK_ID_STORAGE, TASK_ID_CLI, TASK_ID_MONITOR, TASK_ID_COUNT };

/* ---- Timing --------------------------------------------------------------- */
#define APP_DEFAULT_INTERVAL_S    10u
#define APP_MIN_INTERVAL_S        1u
#define APP_MAX_INTERVAL_S        3600u
#define APP_TASK_WAKE_MS          500u   /* every worker checks in at least this often */
#define APP_HEARTBEAT_DEADLINE_MS 1500u  /* 3 missed wakes => considered hung        */
#define APP_MONITOR_PERIOD_MS     250u
#define APP_UART_FRAME_TIMEOUT_MS 100u   /* drop a half-received frame after this    */
#define APP_SAMPLE_QUEUE_LEN      8u     /* ~80 s of samples at 10 s if flash stalls */
#define APP_DUMP_MAX              4096u

/* ---- External flash map (W25Q32, 4 MB = 1024 x 4 KB sectors) --------------
 *   sectors 0..1     config journal (interval, clear marker), 512 entries
 *   sectors 2..1023  data log, 1022 x 256 = 261,632 records
 *                    = 30.3 days at 10 s, 8.3 years at 1 h                   */
#define APP_CONFIG_BASE     0u
#define APP_CONFIG_SECTORS  2u
#define APP_DATA_BASE       (APP_CONFIG_SECTORS * FLASH_SECTOR_SIZE)
#define APP_DATA_SECTORS    1022u
#define APP_DATA_MAGIC      0xDA7Au
#define APP_CONFIG_MAGIC    0xC0F1u

#endif /* APP_CONFIG_H */
