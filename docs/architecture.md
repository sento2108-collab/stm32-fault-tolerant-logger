# Architecture

## Tasks

| Task | Priority | Stack (words) | Wakes on | Job |
|---|---|---|---|---|
| MonitorTask | 4 (highest) | 128 | every 250 ms (`vTaskDelayUntil`) | checks heartbeats, refreshes IWDG, LED, stack high-water marks |
| SensorTask | 3 | 160 | sample due, or notification "interval changed" (max 500 ms sleep) | SHT31 measurement with retry and bus recovery, pushes `sample_t` to the queue |
| StorageTask | 2 | 224 | item in queue (max 500 ms) | mounts the log, appends records under the flash mutex, config journal |
| CliTask | 1 (lowest) | 256 | RX notification from the UART ISR (max 500 ms) | frame parser, command handlers, DUMP_LOG streaming |

Why this order:

- **MonitorTask is highest** so that a busy lower-priority task can never stop the watchdog
  decision from running. It does almost nothing (a few comparisons), so it cannot starve anyone.
- **SensorTask above StorageTask**: the sample is taken on time even while a flash erase
  (up to ~400 ms on a W25Q32) is in progress; the queue (8 entries) absorbs the delay.
- **CliTask lowest**: the host can wait; logging must not.

Each task sleeps at most 500 ms (`APP_TASK_WAKE_MS`) even when it has nothing to do,
so it can send its heartbeat. The supervisor deadline is 1500 ms: three missed wake-ups.

## Synchronisation

| Object | Between | Why this primitive |
|---|---|---|
| Queue `sample_t[8]` | SensorTask → StorageTask | copies data, decouples timing; `xQueueSend(…, 0)` so the sensor never blocks (drops are counted) |
| Mutex `g_flash_mutex` | StorageTask ↔ CliTask | both use the SPI flash; a **mutex** (not a binary semaphore) gives priority inheritance |
| Task notification, index 0 | USART1 IRQ / DMA IRQ → CliTask | lightest ISR → task signal, no kernel object needed |
| Task notification, index 1 | DMA TX-complete IRQ → task that is sending | the writer blocks until its DMA transfer is done |
| Task notification | CliTask → SensorTask | "interval changed: recompute the schedule now" |

### Priority inversion, concretely

CliTask (prio 1) holds the flash mutex while reading one record for DUMP_LOG.
StorageTask (prio 2) wants to append and blocks on the mutex. Without inheritance, a
medium-priority task that becomes ready (SensorTask, prio 3, during its I2C transfer
and CRC work) would pre-empt CliTask, and StorageTask would wait for SensorTask too, even though
SensorTask does not use the flash at all. With a FreeRTOS mutex, CliTask temporarily
runs at priority 2 while StorageTask waits, so only the short critical section delays it.
The design also keeps that section short: **the mutex is taken per record, not for the whole dump**
(a 4096-record dump takes several seconds at 115200 Bd).

## Data path

```mermaid
sequenceDiagram
    participant S as SensorTask
    participant Q as queue
    participant St as StorageTask
    participant F as W25Q32
    S->>S: SHT31 0x2400, wait ≥ 16 ms, read 6 B, check 2× CRC-8
    S->>Q: sample_t {timestamp, temp centi-°C, RH centi-%}
    Q->>St: xQueueReceive
    St->>F: (lock) blank-check / erase-ahead, page program, read back + verify (unlock)
```

The record payload is 8 bytes: `u32 timestamp, i16 temperature [0.01 °C], u16 humidity [0.01 %RH]`.
No floating point anywhere: the SHT31 conversion is fixed-point, with rounding
(`T = −4500 + (17500·raw + 32767) / 65535` centi-degrees).

## Flash log format (`middleware/log_store.c`)

```
W25Q32 (4 MB)
  0x000000  sector 0-1     config journal (same log format, magic 0xC0F1)
  0x002000  sector 2-1023  data log, 1022 sectors × 256 records (magic 0xDA7A)

record (16 bytes, never straddles a 256-byte page):
  | magic u16 | seq u32 | payload[8] | crc16 u16 |   CRC over the first 14 bytes
```

Rules that make it power-fail safe:

1. **Append only.** A slot is written once; it changes again only when its whole sector is erased.
2. **The sequence number is the only state.** On mount, the newest valid record (highest seq,
   wrap-safe comparison) gives the head; there is no separate "head pointer" that could be half-updated.
3. **Torn records are detectable**: NOR programming can only clear bits, so a cut leaves a
   mix of new bits and 0xFF; the CRC (and magic) fail. The slot is skipped and **never
   reused** (re-programming a partly programmed slot would AND the old and new data together).
4. **Erase ahead with a blank check.** Before writing slot 0 of a sector, the whole sector is
   checked; anything not blank (e.g. an interrupted erase) is erased again.
5. **Reading stops at the first record that breaks the descending seq order**, so stale data
   left by an interrupted erase is never returned as current.
6. **CLEAR_LOG doesn't erase 4 MB.** It persists a *floor* sequence number in the config journal;
   records below it are invisible. Constant time, and atomic, because it is a single record.

Wear: each sector is erased once per 256 records. At one record per 10 s the log wraps every
~30 days, so each sector sees ~12 erases per year, far below the 100k-cycle rating.

## UART reception (`bsp/stm32f103/bsp_stm32f103.c`)

```
USART1 RX ──DMA1 ch5 (circular, 64 B)──► s_rx_dma ──ISR copies new bytes──► ring buffer (256 B) ──► CliTask
                 IRQs: IDLE line, half-transfer, transfer-complete
```

- **Why DMA + IDLE:** no interrupt per byte; the IDLE interrupt fires one character time
  after the host stops sending, which is exactly "a frame (or burst) has arrived".
- HT/TC interrupts guarantee the ISR runs at least twice per lap of the DMA buffer, so a long
  burst cannot overwrite unread bytes without being noticed.
- The ring buffer is single-producer (ISR) / single-consumer (task) with free-running
  16-bit indices, so no lock is needed; an overflow counter records lost bytes.
- TX uses DMA1 ch4; the sending task blocks on a notification until transfer-complete.
- The parser has a 100 ms inter-byte timeout: a half-received frame (cable unplugged) is dropped
  instead of desynchronising the next one.

## Watchdog supervision (`middleware/supervisor.c`, `app/monitor_task.c`)

Feeding the IWDG from one task only proves *that task* runs. Here every supervised task
calls `app_heartbeat(id)` each loop; MonitorTask refreshes the IWDG only if **all** of them
checked in within their deadline. If one is late, MonitorTask writes a `FAULT_WATCHDOG`
record naming the most overdue task (the "culprit") into `.noinit` RAM, then stops
refreshing. The IWDG (independent LSI clock, cannot be disabled once started) resets the chip
≤ 2 s later; after reboot `GET_FAULT_INFO` says which task hung.

Worst-case time from a hang to reset: 1500 ms deadline + 250 ms monitor period + 2000 ms IWDG
≈ 3.75 s (LSI tolerance stretches the IWDG part to 1.3–2.7 s).

## Fault record (`app/fault_log.c`)

A 40-byte struct in a `.noinit` section, which `Reset_Handler` neither copies nor zeroes, so it survives
software and watchdog resets (not power loss). Protected by a magic word and a CRC-16, so
random RAM contents after power-up are recognised as "no record". It also keeps a boot counter.

The HardFault handler is `naked`: it tests bit 2 of `EXC_RETURN` (LR) to find whether the
exception frame was pushed on the MSP or the PSP (FreeRTOS tasks use the PSP), then passes the
frame to C, which saves the stacked PC (`frame[6]`) and LR (`frame[5]`) plus `SCB->CFSR`,
`HFSR` and `BFAR`, and requests a system reset.

## The simulator (`bsp/host/`)

```
logger_sim (board process)                       MCU process (fork per boot)
  ├─ pseudo-terminal  ◄──── host tools ────►     ├─ FreeRTOS POSIX port (pthreads, SIGALRM tick)
  ├─ 4 MB flash image (mmap, shared)             ├─ app/ + middleware/ + drivers/  (unchanged)
  ├─ shared RAM: .noinit + fault-injection flags ├─ bsp_host.c: bsp.h on top of the models
  └─ stdin console: power-cycle, cut-write, …    └─ sim_sht31.c, sim_w25q.c device models
```

- **Reset = process restart.** The MCU process exits with a code (soft reset, IWDG, power
  cut); the board process starts a new one and sets the reset cause. Power loss also
  randomises the shared `.noinit` area, as real SRAM would lose it.
- **W25Q32 model** works at the byte level through the SPI transfer function: it decodes the command
  set, enforces WEL, page wrap-around and NOR "program only clears bits", and keeps busy times.
  `cut-write` / `cut-erase` program only half of the next operation, then kill the MCU process.
- **SHT31 model** NACKs a read before the 15 ms conversion time, can corrupt the CRC, and can
  hold SDA low until it has seen N SCL clocks (the condition the recovery routine fixes).
- **IWDG** is emulated in the FreeRTOS tick hook; a HardFault is emulated with a real
  invalid memory access caught by a SIGSEGV handler that calls the same `fault_log` code.
