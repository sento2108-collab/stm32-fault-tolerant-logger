#!/usr/bin/env python3
"""Scripted walkthrough: boots the simulator, logs data, injects every fault
the firmware is designed to survive, and shows how the node reacts.

    python3 tools/demo.py              # needs build/host/logger_sim (make test)
    python3 tools/demo.py --plot docs/img/log_plot.png
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from logger_proto import LoggerClient  # noqa: E402

BOLD, DIM, RST = "\033[1m", "\033[2m", "\033[0m"


def step(title: str) -> None:
    print(f"\n{BOLD}== {title} =={RST}")


def show(d: dict, keys: list[str]) -> None:
    print("   " + ", ".join(f"{k}={d[k]}" for k in keys))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--sim", default=os.path.join(ROOT, "build", "host", "logger_sim"))
    ap.add_argument("--plot", help="save a PNG of the logged data")
    ap.add_argument("--quiet-board", action="store_true", help="hide firmware log lines")
    args = ap.parse_args()

    flash = os.path.join(tempfile.mkdtemp(), "flash.bin")
    sim = subprocess.Popen([args.sim, "--flash", flash, "--fresh"], stdin=subprocess.PIPE,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    port = sim.stdout.readline().split()[1]

    def pump():
        for line in sim.stderr:
            if not args.quiet_board:
                print(f"   {DIM}{line.rstrip()}{RST}")
    threading.Thread(target=pump, daemon=True).start()

    def board(cmd: str) -> None:
        print(f"   {BOLD}[inject]{RST} {cmd}")
        sim.stdin.write(cmd + "\n")
        sim.stdin.flush()

    node = LoggerClient(port)
    try:
        step("1. Boot, sync clock, sample every second")
        print("  ", node.wait_alive(5))
        node.set_time()
        node.set_interval(1)
        time.sleep(4.2)
        show(node.status(), ["reset_cause", "boot_count", "records", "temp_c", "rh_pct"])

        step("2. Garbage + corrupted frames on the UART")
        node.send_raw(bytes(range(256)) + b"\xA5\x02\x01\x02\x05\x00\x00\x00")
        time.sleep(0.3)
        show(node.status(), ["protocol_errors", "reset_cause"])

        step("3. Sensor returns bad CRC twice -> retried, never stored")
        board("sht-crc 2")
        time.sleep(2.5)
        show(node.status(), ["sensor_crc_errors", "records"])

        step("4. SHT31 holds SDA low -> 9-clock bus recovery")
        board("sda-stuck 5")
        time.sleep(2.5)
        show(node.status(), ["bus_recoveries", "sensor_errors", "records"])

        step("5. Brown-out in the middle of a flash page program")
        board("cut-write")
        time.sleep(2.5)
        node.wait_alive(8)
        time.sleep(1.5)
        st = node.status()
        show(st, ["reset_cause", "boot_count", "records", "torn_records_skipped"])
        recs = node.dump(0)
        seqs = [r["seq"] for r in recs]
        print(f"   log intact: {len(recs)} records, seq {seqs[0]}..{seqs[-1]}, strictly increasing: "
              f"{all(b > a for a, b in zip(seqs, seqs[1:]))}")

        step("6. SensorTask deadlocks -> supervisor stops feeding IWDG")
        node.set_time()
        node.force_wdg_test()
        end = time.monotonic() + 10           # deadline 1.5 s + IWDG 2 s + reboot
        st = node.status()
        while st["reset_cause"] != "IWDG" and time.monotonic() < end:
            time.sleep(0.5)
            try:
                st = node.status()
            except (TimeoutError, OSError):
                pass
        show(st, ["reset_cause", "boot_count"])
        f = node.fault_info()
        print(f"   fault record: {f['fault']} culprit={f['culprit']} at uptime {f['uptime_s']} s")

        step("7. HardFault (bad memory access) -> registers saved in .noinit")
        node.force_fault()
        time.sleep(1.0)
        node.wait_alive(8)
        f = node.fault_info()
        print(f"   fault record: {f['fault']} PC=0x{f['pc']:08X} CFSR=0x{f['cfsr']:08X} "
              f"BFAR=0x{f['bfar']:08X} reset_cause={f['reset_cause']}")

        step("8. Data survived all of it")
        node.set_time()
        time.sleep(2.2)
        st = node.status()
        show(st, ["boot_count", "records", "next_seq", "interval_s"])
        if args.plot:
            from logger_cli import cmd_plot
            cmd_plot(node, 0, args.plot)
    finally:
        node.close()
        sim.stdin.write("quit\n")
        sim.stdin.flush()
        sim.wait(5)
    return 0


if __name__ == "__main__":
    sys.exit(main())
