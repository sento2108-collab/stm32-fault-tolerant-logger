# Memory budget (STM32F103C8T6)

Measured from `build/stm32/logger.map` and `arm-none-eabi-size`
(arm-none-eabi-gcc 15.3, `-Os`, `--gc-sections`, newlib-nano).

```
   text    data     bss     dec     hex filename
  16592      16    6464   23072    5a20 logger.elf
FLASH:  16628 B / 64 KB  (25.4 %)
RAM:     6480 B / 20 KB  (31.6 %)
```

## Flash by layer

| Layer | Bytes |
|---|---|
| FreeRTOS kernel + ARM_CM3 port | 6 270 |
| app/ (4 tasks, fault log, hooks) | 4 455 |
| bsp/stm32f103 (incl. 236 B vector table) | 2 614 |
| middleware/ | 2 206 |
| drivers/ | 948 |
| libc (memcpy/memset/memcmp) | 76 |
| **Total** | **≈ 16.6 KB** |

No `printf` on the target: `bsp_log()` compiles to nothing, because USART1 carries the binary protocol.

## RAM

Everything is allocated statically (`configSUPPORT_DYNAMIC_ALLOCATION 0`, no heap), so this
table is the whole RAM picture, and running out of RAM is a **link error**, not a crash in the field.

| Item | Bytes |
|---|---|
| Task stacks: CLI 1024, Storage 896, Sensor 640, Monitor 512, Idle 384 | 3 456 |
| Main stack (MSP: startup + all ISRs), reserved in the linker script | 1 024 |
| TCBs (4 + idle) | 440 |
| UART: ring buffer 256, DMA RX 64, TX buffer 96 | 416 |
| Kernel lists and state | ≈ 240 |
| Supervisor, app state, log-store state, parser, queue (8 × 8 B) + mutex | ≈ 640 |
| `.noinit` fault record area | 64 |
| **Total** | **≈ 6.5 KB** (13.5 KB free) |

## Stack sizing

Per-function frames from `-fstack-usage` (`*.su`), largest first:

| Function | Frame |
|---|---|
| `cli_task` | 280 B (frame buffers for replies) |
| `log_store_append` | 144 B (blank-check buffer) |
| `send_frame` | 96 B |
| `storage_task` | 64 B |
| `log_store_iter_prev`, `log_store_mount`, `sensor_task` | 56 B each |

The deepest call chain is CliTask → `cmd_dump_log` → `log_store_iter_prev` → W25Q read → SPI,
roughly 500 B, plus the 64-byte exception frame the core pushes on the task stack when an
interrupt arrives (FPU-less Cortex-M3: 8 words + alignment). The CLI stack is 1024 B, so the
margin is about 2×. MonitorTask reports `uxTaskGetStackHighWaterMark()` of every task every 5 s
and in `GET_STATUS`, so the margins can be read from a real board and the sizes trimmed
(see the bring-up checklist). `configCHECK_FOR_STACK_OVERFLOW = 2` (pattern check at every
context switch) catches an overflow and records it as a fault before resetting.

On the host simulator stacks are pthread stacks, so the high-water marks reported there are
meaningless; only the target numbers count.
