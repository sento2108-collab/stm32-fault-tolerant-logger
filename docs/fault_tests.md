# Fault-injection tests

All of these run in CI. Unit tests (`tests/unit`, Unity, ASan + UBSan) exercise one module
against a model; end-to-end tests (`tests/integration`, pytest) run the full firmware in the
simulator and talk to it only through the UART protocol, like a host would talk to a real board.

## Unit level

| Suite | What is attacked | Pass criterion |
|---|---|---|
| `test_log_store` | NOR model cuts power after **every possible byte** of a record write (and mid-erase), then remounts | every acknowledged record is still readable; at most the in-flight one is lost; seq strictly increasing; torn slot never reused |
| | wrap-around after filling all sectors | oldest record = 257 after one sector is recycled; erase count matches the wear model |
| `test_protocol` | reference frames computed independently in Python; bit flips; oversize LEN; split delivery | exact bytes; CRC/LEN errors reported; parser resynchronises |
| `test_crc` | CRC-16/CCITT-FALSE check value `0x29B1` ("123456789"), SHT31 CRC-8 example `0xBEEF → 0x92` | equal to the published values |
| `test_ring_buffer` | wrap-around, full/empty, overflow, 16-bit index wrap | no loss when not full; overflow counted |
| `test_i2c_recovery` | slave releases SDA after N clocks, or never | ≤ 9 clocks then STOP; error when the line stays low |
| `test_sht31` | CRC errors, NACKs, conversion formula at the range limits | errors propagated, values match the datasheet formula |
| `test_supervisor` | one task stops, tasks with different deadlines, tick wrap-around | the most overdue task is reported |

## System level (`tests/integration/test_system.py`)

| Test | Injection | Observed behaviour |
|---|---|---|
| `test_power_cut_during_flash_write_loses_at_most_one_record` | `cut-write`: power dies after half of a page program | node reboots (`POWER_ON`), mount reports 1 torn slot, dump strictly increasing, no garbage values |
| `test_watchdog_resets_on_hung_task` | `FORCE_WDG_TEST`: SensorTask blocks forever | "SensorTask missed its heartbeat" → IWDG reset; `reset_cause = IWDG`, boot counter survived, fault record names SensorTask |
| `test_hardfault_is_recorded_across_reset` | `FORCE_FAULT`: invalid memory access | fault record HARDFAULT with PC/BFAR after reboot; `CLEAR_FAULT` clears it |
| `test_i2c_bus_recovery_after_stuck_sda` | sensor holds SDA low for 5 clocks | "bus recovered with 5 clocks", sampling continues |
| `test_permanently_stuck_bus_is_reported_not_fatal` | SDA stuck forever | recovery fails, errors counted, system and CLI stay up, resumes when released |
| `test_sensor_crc_errors_are_retried` | next 2 readings with bad CRC | both counted, retried, none stored |
| `test_bad_crc_frame_is_nacked_and_counted` | 1 flipped CRC byte | NACK, `protocol_errors = 1` |
| `test_unknown_command_and_bad_length` | unknown CMD, wrong payload length, out-of-range value | specific error status, no side effects |
| `test_fuzzing_does_not_break_the_node` | 300 random byte bursts | node answers PING afterwards, no reset |
| `test_interval_is_validated_and_persisted` | interval 0 and 5000 rejected; 7 s survives a power cycle | config journal works |
| `test_clear_log_survives_power_cycle` | CLEAR_LOG then power cycle | old records stay hidden |

A human-readable run of the same scenarios: [demo_output.txt](demo_output.txt) (`make demo`).

## What these tests do not cover

- Register-level behaviour of the STM32 peripherals (DMA, I2C state machine, IWDG): the
  simulator replaces `bsp/stm32f103` entirely. These are covered by the hardware bring-up checklist.
- Real NOR flash behaviour under brown-out, such as marginal bits that read back differently later.
  The model writes a clean half record; real flash can be less kind, which is one more reason
  each record has a CRC and the write is verified by reading back.
