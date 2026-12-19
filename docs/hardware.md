# Hardware

> Status: the board-level code is written from the reference manual and compiles,
> but **has not been run on hardware yet**. This page is the wiring plan and the bring-up checklist.

## Bill of materials

| Part | Notes |
|---|---|
| STM32F103C8T6 "Blue Pill" | 64 KB flash / 20 KB RAM, 8 MHz crystal. Many boards carry a clone MCU (CKS32F103, APM32, GD32): see the OpenOCD note below |
| ST-Link V2 (or clone) | SWD programming/debugging |
| USB-UART adapter, 3.3 V logic | CP2102 / CH340 / FT232 |
| SHT31 breakout | I2C address 0x44 (ADDR pin low). Most breakouts already have 10 kΩ pull-ups |
| W25Q32 module (SOIC-8 breakout) | 4 MB SPI NOR, 3.3 V |
| 2 × 4.7 kΩ | I2C pull-ups if the breakout has none |
| 100 nF | decoupling at the flash VCC pin if the module has none |

## Pinout

| Signal | MCU pin | Mode | Connects to |
|---|---|---|---|
| USART1_TX | PA9 | AF push-pull | adapter RX |
| USART1_RX | PA10 | input, pull-up | adapter TX |
| I2C1_SCL | PB6 | AF open-drain | SHT31 SCL (+ pull-up to 3.3 V) |
| I2C1_SDA | PB7 | AF open-drain | SHT31 SDA (+ pull-up to 3.3 V) |
| SPI1_SCK | PA5 | AF push-pull | W25Q32 CLK |
| SPI1_MISO | PA6 | input floating | W25Q32 DO |
| SPI1_MOSI | PA7 | AF push-pull | W25Q32 DI |
| Flash CS | PA4 | GPIO push-pull (software NSS) | W25Q32 /CS |
| LED | PC13 | GPIO, active low | on-board LED |
| SWDIO / SWCLK | PA13 / PA14 | — | ST-Link |

W25Q32 `/WP` and `/HOLD` go to 3.3 V. All parts run at 3.3 V; nothing is 5 V tolerant on the sensor side.

## Peripheral configuration

| Peripheral | Setting | Derivation |
|---|---|---|
| SYSCLK | 72 MHz | HSE 8 MHz × PLL 9; flash latency 2 WS; APB1 = 36 MHz (max), APB2 = 72 MHz. Falls back to HSI/2 × 16 = 64 MHz if the crystal does not start |
| USART1 | 115200 8N1 | BRR = 72 MHz / 115200 = 625 (0x271) |
| DMA1 | ch5 = USART1_RX (circular), ch4 = USART1_TX | fixed request mapping, RM0008 §13.3.7 |
| I2C1 | 100 kHz standard mode | FREQ = 36, CCR = 36 MHz / (2 × 100 kHz) = 180, TRISE = 36 + 1 = 37 |
| SPI1 | mode 0, 18 MHz | 72 MHz / 4 (APB2 max for SPI1 is 18 MHz); below the W25Q32 limit for the plain Read Data command 0x03 (cross-check f_R in the datasheet) |
| IWDG | ≈ 2 s | LSI 40 kHz / 64 × 1250; LSI tolerance 30–60 kHz → 1.3–2.7 s |
| NVIC | USART1, DMA1 ch4/ch5 at priority 6 | must be numerically ≥ `configMAX_SYSCALL_INTERRUPT_PRIORITY` (5) to call `…FromISR` APIs |

## Build, flash, debug

```bash
make firmware                 # build/stm32/logger.elf, .bin, .hex, .map
make flash                    # openocd -f interface/stlink.cfg -f target/stm32f1x.cfg
```

Clone MCUs report a different SWD IDCODE and OpenOCD stops with
`UNEXPECTED idcode`. Add the expected ID:

```bash
openocd -f interface/stlink.cfg -c "set CPUTAPID 0x2ba01477" -f target/stm32f1x.cfg \
        -c "program build/stm32/logger.elf verify reset exit"
```

VS Code: `.vscode/launch.json` has a Cortex-Debug configuration with FreeRTOS thread awareness.
`DBGMCU_CR.DBG_IWDG_STOP` is set, so the watchdog pauses while the core is halted in the debugger.

## Bring-up checklist

1. **Clock:** toggle PC13 in a loop; check the frequency with a logic analyser (confirms 72 MHz, not the HSI fallback).
2. **UART:** `python3 tools/logger_cli.py --port /dev/tty.usbserial-XXXX ping`.
3. **SPI flash:** boot log / `status` shows `storage_ready: true` (JEDEC ID EF 40 16 read back).
4. **I2C:** `status` shows changing temperature; breathe on the sensor.
5. **DMA RX under load:** `pytest tests/integration` style fuzzing over the real port; `protocol_errors` should count only the corrupted frames.
6. **Watchdog:** `logger_cli.py wdg-test` → after ~4 s, `status` shows `reset_cause: IWDG`, `fault` shows culprit SensorTask.
7. **HardFault:** `logger_cli.py hardfault-test` → `fault` should show CFSR = 0x00020000 (INVSTATE), HFSR.FORCED set.
8. **Power cut:** pull the supply repeatedly while logging at 1 s; after each boot the dump must still be strictly increasing.
9. **Stack margins:** `status` → `stack_free_words`; resize the stacks in `app_config.h` to keep ≥ 25 % free.
10. **Current:** measure in series with the 3.3 V supply and compare with [low_power.md](low_power.md).
