"""End-to-end tests against the simulator: the real firmware (app + middleware +
drivers on FreeRTOS) with virtual SHT31 / W25Q32 and injected faults."""
from __future__ import annotations

import random
import time

import pytest

from conftest import wait_records
from logger_proto import (CMD_GET_STATUS, ProtocolError, ST_ERR_ARG, ST_ERR_UNKNOWN,
                          encode, CMD_SET_INTERVAL)


# --- normal operation ---------------------------------------------------------
def test_boot_and_status(node):
    assert node.ping() == {"protocol": 1, "fw": "1.0"}
    st = node.status()
    assert st["reset_cause"] == "POWER_ON"
    assert st["storage_ready"]
    assert st["interval_s"] == 10


def test_sampling_and_dump_are_consistent(node):
    node.set_time(1_766_000_000)
    node.set_interval(1)
    wait_records(node, 5)
    recs = node.dump(0)
    seqs = [r["seq"] for r in recs]
    assert seqs == sorted(seqs) and len(set(seqs)) == len(seqs)
    assert all(15.0 < r["temp_c"] < 40.0 and 30.0 < r["rh_pct"] < 90.0 for r in recs)
    ts = [r["ts"] for r in recs if r["ts"] > 1_000_000_000]
    assert ts and all(b - a in (0, 1, 2) for a, b in zip(ts, ts[1:]))


def test_interval_is_validated_and_persisted(sim, node):
    with pytest.raises(ProtocolError):
        node.set_interval(0)
    with pytest.raises(ProtocolError):
        node.set_interval(5000)
    node.set_interval(7)
    sim.console("power-cycle")
    node.wait_alive(5)
    time.sleep(0.5)                           # let StorageTask mount and load config
    assert node.status()["interval_s"] == 7


def test_clear_log_survives_power_cycle(sim, node):
    node.set_interval(1)
    wait_records(node, 3)
    node.clear_log()
    assert node.status()["records"] <= 1
    sim.console("power-cycle")
    node.wait_alive(5)
    time.sleep(0.5)
    first = node.dump(0)
    assert len(first) <= 2                    # only samples taken after the clear


# --- protocol robustness ------------------------------------------------------
def test_bad_crc_frame_is_nacked_and_counted(node):
    frame = bytearray(encode(CMD_GET_STATUS, 1))
    frame[-1] ^= 0xFF
    node.send_raw(bytes(frame))
    time.sleep(0.2)
    assert node.status()["protocol_errors"] == 1


def test_unknown_command_and_bad_length(node):
    f = node.transact(0x55)[-1]
    assert f.status == ST_ERR_UNKNOWN
    f = node.transact(CMD_SET_INTERVAL, b"\x01")[-1]       # needs 2 bytes
    assert f.status != 0
    f = node.transact(CMD_SET_INTERVAL, b"\x00\x00")[-1]
    assert f.status == ST_ERR_ARG


def test_fuzzing_does_not_break_the_node(node):
    rnd = random.Random(1234)
    for _ in range(300):
        node.send_raw(bytes(rnd.randrange(256) for _ in range(rnd.randrange(1, 80))))
    time.sleep(0.5)
    node.ser.reset_input_buffer()
    assert node.ping()["protocol"] == 1
    assert node.status()["reset_cause"] == "POWER_ON"     # no reset happened


# --- fault tolerance ----------------------------------------------------------
def test_watchdog_resets_on_hung_task(sim, node):
    node.force_wdg_test()
    sim.wait_log("SensorTask missed its heartbeat", timeout=5)
    sim.wait_log("IWDG timeout", timeout=5)
    node.wait_alive(8)
    st = node.status()
    assert st["reset_cause"] == "IWDG"
    assert st["boot_count"] == 2              # .noinit survived the reset
    f = node.fault_info()
    assert f["fault"] == "WATCHDOG" and f["culprit"] == "SensorTask"


def test_hardfault_is_recorded_across_reset(sim, node):
    node.force_fault()
    sim.wait_log("HardFault", timeout=5)
    node.wait_alive(8)
    f = node.fault_info()
    assert f["fault"] == "HARDFAULT"
    assert f["reset_cause"] == "SOFTWARE"
    assert f["pc"] != 0 and f["bfar"] == 0x10
    node.clear_fault()
    assert node.fault_info()["fault"] == "NONE"


def test_power_cut_during_flash_write_loses_at_most_one_record(sim, node):
    node.set_interval(1)
    wait_records(node, 4)
    sim.console("cut-write")
    sim.wait_log("POWER CUT during page program", timeout=5)
    node.wait_alive(8)
    st = wait_records(node, 6)
    assert st["reset_cause"] == "POWER_ON"
    assert st["torn_records_skipped"] >= 1
    recs = node.dump(0)
    seqs = [r["seq"] for r in recs]
    assert seqs == sorted(seqs) and len(set(seqs)) == len(seqs)
    assert all(15.0 < r["temp_c"] < 40.0 for r in recs)    # no garbage returned


def test_i2c_bus_recovery_after_stuck_sda(sim, node):
    node.set_interval(1)
    wait_records(node, 1)
    sim.console("sda-stuck 5")
    sim.wait_log("bus recovered with 5 clocks", timeout=5)
    before = node.status()["records"]
    wait_records(node, before + 2)
    st = node.status()
    assert st["bus_recoveries"] >= 1


def test_permanently_stuck_bus_is_reported_not_fatal(sim, node):
    node.set_interval(1)
    sim.console("sda-stuck 99")
    sim.wait_log("bus recovery FAILED", timeout=5)
    st = node.status()
    assert st["reset_cause"] == "POWER_ON"    # system keeps running, CLI responsive
    sim.console("sda-release")
    wait_records(node, st["records"] + 2)


def test_sensor_crc_errors_are_retried(sim, node):
    node.set_interval(1)
    wait_records(node, 1)
    sim.console("sht-crc 2")
    time.sleep(3)
    st = node.status()
    assert st["sensor_crc_errors"] == 2
    recs = node.dump(0)
    assert all(15.0 < r["temp_c"] < 40.0 for r in recs)
