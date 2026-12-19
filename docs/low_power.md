# Power estimate

> An **estimate from datasheet typical values**, not a measurement (no hardware yet).
> Figures to cross-check: STM32F103x8 datasheet (DS5319) "Supply current characteristics",
> SHT3x-DIS datasheet "Electrical specifications", W25Q32 datasheet "DC electrical characteristics".

## Current firmware: Sleep mode in the idle hook

The FreeRTOS idle hook executes `WFI`. The core clock stops until the next interrupt
(the 1 kHz SysTick, UART/DMA), while peripherals keep running. Since the CPU is busy for only a few
milliseconds per sample, the MCU spends > 99 % of the time in Sleep.

| Consumer | State | Typical current (order of magnitude) |
|---|---|---|
| STM32F103 @ 72 MHz | Sleep, peripherals clocked | ≈ 14 mA |
| STM32F103 @ 72 MHz | Run (≈ 1 % duty) | ≈ 36 mA → ≈ 0.4 mA average |
| SHT31 | measuring 15 ms every 10 s / idle | 0.8 mA × 0.15 % + 0.2 µA ≈ 1.2 µA |
| W25Q32 | standby (CS high) | ≈ 10–50 µA; program 16 B every 10 s is negligible |
| **MCU + sensor + flash** | | **≈ 15 mA** |

A 2000 mAh battery lasts about 2000 / 15 ≈ 130 h ≈ **5–6 days**. On a real Blue Pill the
power LED (2–5 mA) and the LDO's quiescent current add to this and should be removed for battery use.

The conclusion: at this duty cycle the **Sleep current of the MCU is everything**. Optimising
the sensor or the flash changes nothing until the MCU sleeps deeper.

## Next step: tickless idle + Stop mode

| Change | Effect |
|---|---|
| `configUSE_TICKLESS_IDLE` with a custom `portSUPPRESS_TICKS_AND_SLEEP()` that enters **Stop** mode and wakes from the RTC alarm (LSE 32.768 kHz) | MCU drops from ≈ 14 mA to the tens-of-µA range between samples |
| Re-initialise the PLL after Stop (the core wakes on HSI) | needed: SysTick and UART baud rate depend on SYSCLK |
| UART wake-up: EXTI on the RX pin (PA10) as a wake source; the first byte is lost, so the host sends a wake-up byte first | CLI keeps working |
| W25Q32 deep power-down (0xB9) between writes, release (0xAB) before use; `w25q_power_down()` is already in the driver | ≈ 1 µA instead of tens of µA |
| IWDG cannot be stopped in Stop mode: the RTC wake-up period must be shorter than the IWDG timeout, or use the option byte that freezes the IWDG in Stop on parts that have it (not on the F103) | the watchdog stays valid |

Rough target with those changes: ≈ 50 µA average → a 2000 mAh battery lasts **a year or more**,
then limited by self-discharge. The watchdog and the 500 ms heartbeat design must change with it:
tasks would then sleep for the whole sampling interval, and the supervisor deadlines would follow the RTC period.
