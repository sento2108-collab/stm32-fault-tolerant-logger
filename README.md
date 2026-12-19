# Fault-Tolerant Data Logger — STM32F103 + FreeRTOS

[![CI](https://github.com/sento2108-collab/stm32-fault-tolerant-logger/actions/workflows/ci.yml/badge.svg)](https://github.com/sento2108-collab/stm32-fault-tolerant-logger/actions/workflows/ci.yml)

A temperature/humidity logger for the STM32F103C8T6 ("Blue Pill") that is built to
**keep its data and keep running when things go wrong**: power cuts in the middle of a
flash write, a stuck I2C bus, a corrupted sensor reading, a hung task, a HardFault,
or garbage on the serial line.

- **Sensor:** SHT31 over I2C, CRC-8 checked, with 9-clock bus recovery
- **Storage:** W25Q32 SPI NOR flash, append-only circular log designed so a power cut loses at most the record being written
- **Link:** USART1 with DMA + IDLE-line interrupt, binary framed protocol with CRC-16
- **RTOS:** FreeRTOS (static allocation only): 4 tasks, a queue, a mutex, task notifications
- **Supervision:** per-task heartbeats gate the independent watchdog (IWDG); fault records (PC/LR/CFSR/HFSR/BFAR) survive resets in `.noinit` RAM

> **Project status — read this first.** The firmware builds for the STM32F103C8T6
> (16.6 KB flash, 6.5 KB RAM) and the **same application, middleware and driver code** is
> verified in a full-system simulator on the host (51 unit tests and 13 end-to-end fault-injection tests, run in CI).
> **It has not yet been run on a physical board**: the register-level BSP
> (`bsp/stm32f103/`) is written from the reference manual but is not yet validated on hardware.
> Hardware bring-up is the next step; see [docs/hardware.md](docs/hardware.md).

![Data logged through three resets](docs/img/log_plot.png)
*93 records read back over the UART protocol after a power cut during a flash write,
a watchdog reset and a HardFault (dashed lines). No record lost except the one being written
at the moment of the power cut; the sequence numbers stay strictly increasing.*

---

## Quick start (macOS / Linux)

Requirements: CMake ≥ 3.20, Ninja, a C compiler, Python 3 with `pyserial` and `pytest`
(`matplotlib` for plots). For the firmware: [Arm GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads) (`arm-none-eabi-gcc`).

```bash
make test          # unit tests (Unity) under ASan/UBSan
make integration   # end-to-end tests: real firmware code + simulated hardware
make demo          # scripted walkthrough of every fault scenario
make firmware      # build/stm32/logger.elf / .bin / .hex + size report
make flash         # ST-Link V2 + OpenOCD (once you have a board)
```

Run the simulator interactively. It creates a pseudo-terminal that behaves like the board's
USB-UART adapter, and reads fault-injection commands on stdin:

```bash
make sim                                          # terminal 1: prints "PTY /dev/ttys00X"
python3 tools/logger_cli.py time-sync             # terminal 2
python3 tools/logger_cli.py interval 2
python3 tools/logger_cli.py status
python3 tools/logger_cli.py dump 10
```

Then type `cut-write`, `sda-stuck 5`, `sht-crc 3` or `power-cycle` in terminal 1,
or run `python3 tools/logger_cli.py wdg-test` / `hardfault-test`.
A full transcript of `make demo` is in [docs/demo_output.txt](docs/demo_output.txt).

---

## Architecture

```mermaid
flowchart LR
    subgraph HW[Hardware / simulator]
      SHT[SHT31<br/>I2C1]
      FL[W25Q32<br/>SPI1]
      UART[USART1<br/>DMA + IDLE]
      WDG[IWDG]
    end
    S[SensorTask<br/>prio 3] -- sample_t queue --> ST[StorageTask<br/>prio 2]
    S -->|I2C| SHT
    ST -->|flash mutex| FL
    C[CliTask<br/>prio 1] -->|flash mutex| FL
    UART -- notify from ISR --> C
    C -- notify: interval changed --> S
    M[MonitorTask<br/>prio 4] -- heartbeats OK? --> WDG
    S & ST & C -. heartbeat .-> M
```

| Layer | Contents | Depends on |
|---|---|---|
| `app/` | 4 tasks, fault log, RTOS hooks | everything below |
| `drivers/` | SHT31, W25Q32: talk to abstract `i2c_bus_t` / `spi_dev_t` | `middleware/` |
| `middleware/` | CRC, ring buffer, frame protocol, log store, supervisor, I2C recovery. **Pure C, no RTOS, no hardware.** Unit-tested on the host | nothing |
| `bsp/stm32f103/` | Registers: clocks, GPIO, USART+DMA, I2C, SPI, IWDG, HardFault, startup, linker script | `bsp.h` |
| `bsp/host/` | Simulator: SHT31 and W25Q32 models, pty UART, IWDG emulation, power-cut injection | `bsp.h` |

Both BSPs implement the same `bsp/bsp.h`, so the simulator runs the **unmodified**
`app/`, `middleware/` and `drivers/` sources on the FreeRTOS POSIX port. Details:
[docs/architecture.md](docs/architecture.md).

## Fault tolerance at a glance

| Fault | Mechanism | Verified by |
|---|---|---|
| Power cut during page program | 16-byte records with magic + CRC-16; torn slot detected on mount, skipped, never reused | `test_log_store` (cut at **every byte** of a write), `test_power_cut_during_flash_write…` |
| Power cut during sector erase | Blank-check before use, re-erase; ordering check on read stops at stale data | `test_log_store` |
| I2C slave holding SDA low | Up to 9 SCL pulses + STOP, then peripheral reset (SWRST) | `test_i2c_recovery`, `test_i2c_bus_recovery_after_stuck_sda` |
| Corrupted sensor data | SHT31 CRC-8 (poly 0x31) per word, one retry, never stored | `test_sht31`, `test_sensor_crc_errors_are_retried` |
| Hung task | Supervisor: IWDG is refreshed only if **every** task checked in within 1.5 s; culprit saved | `test_supervisor`, `test_watchdog_resets_on_hung_task` |
| HardFault | Naked handler picks MSP/PSP, saves stacked PC/LR + CFSR/HFSR/BFAR to `.noinit` | `test_hardfault_is_recorded_across_reset` |
| Garbage / corrupted frames on UART | SOF + length bound + CRC-16, resync, inter-byte timeout, NACK | `test_protocol`, `test_fuzzing_does_not_break_the_node` |
| Stack overflow / failed assert | FreeRTOS hooks record the fault, then reset | (target only) |

More in [docs/fault_tests.md](docs/fault_tests.md).

## Serial protocol

```
| 0xA5 | LEN | SEQ | CMD | PAYLOAD (0..64) | CRC16 hi | CRC16 lo |
```

CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over LEN..PAYLOAD; multi-byte fields
little-endian. A response echoes SEQ with `CMD | 0x80` and starts with a status byte.

| CMD | Name | Request | Response |
|---|---|---|---|
| 0x00 | PING | – | protocol and firmware version |
| 0x01 | GET_STATUS | – | 48 bytes: uptime, reset cause, boot count, record count, last sample, error counters, stack high-water marks |
| 0x02 | SET_INTERVAL | u16 seconds (1..3600) | saved in a flash journal |
| 0x03 | DUMP_LOG | u16 n (0 = all) | n × DATA frames (newest first), then OK + count |
| 0x04 | CLEAR_LOG | – | logical clear (a persisted floor sequence number, no erase) |
| 0x05 | FORCE_WDG_TEST | – | SensorTask deadlocks → watchdog reset |
| 0x06 | GET_FAULT_INFO | – | last fault: type, culprit task, PC, LR, CFSR, HFSR, BFAR |
| 0x07 | SET_TIME | u32 unix time | – |
| 0x08 / 0x09 | FORCE_FAULT / CLEAR_FAULT | – | – |

## Resource usage (STM32F103C8T6, `-Os`)

| | Used | Available |
|---|---|---|
| Flash | 16.6 KB | 64 KB (26 %) |
| RAM (static, incl. all task stacks and 1 KB MSP) | 6.5 KB | 20 KB (32 %) |

Everything is statically allocated (`configSUPPORT_DYNAMIC_ALLOCATION 0`): no heap, so
the linker proves the RAM budget at build time. Breakdown and stack sizing:
[docs/memory_budget.md](docs/memory_budget.md). Power estimate: [docs/low_power.md](docs/low_power.md).

## Repository layout

```
app/            tasks, fault log, FreeRTOS hooks, app_config.h
middleware/     crc, ring_buffer, protocol, log_store, supervisor, i2c_recovery
drivers/        sht31, w25q
bsp/bsp.h       hardware interface used by app/
bsp/stm32f103/  registers, startup, linker script
bsp/host/       simulator (board process, MCU process, device models)
config/         FreeRTOSConfig.h (target and simulator sections)
tests/unit/     Unity tests + NOR flash model with power-cut injection
tests/integration/  pytest end-to-end tests against the simulator
tools/          logger_proto.py, logger_cli.py, demo.py
third_party/    FreeRTOS-Kernel V11.1.0 (subset), Unity 2.5.2
```

## Limitations and next steps

- **Hardware bring-up** on a Blue Pill + SHT31 + W25Q32 (see the checklist in [docs/hardware.md](docs/hardware.md)).
- Timestamps restart from uptime after a reset until the host sends `SET_TIME`; the on-chip RTC with a backup battery would fix this.
- The current low-power strategy is Sleep mode (WFI) in the idle hook; tickless idle with Stop mode is the next step ([docs/low_power.md](docs/low_power.md)).
- The simulator models devices at the transaction level; it does not emulate the Cortex-M3 core or the STM32 registers, so the register-level BSP is covered only by compiling it.

## License

MIT, see [LICENSE](LICENSE). FreeRTOS-Kernel (MIT) and Unity (MIT) are vendored under `third_party/` with their licenses.
