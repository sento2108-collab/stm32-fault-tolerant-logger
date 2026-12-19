#!/usr/bin/env python3
"""Command-line client for the fault-tolerant logger (real board or simulator).

Examples:
    python3 tools/logger_cli.py --port /dev/tty.usbserial-0001 status
    python3 tools/logger_cli.py --port build/ttyLOGGER interval 5
    python3 tools/logger_cli.py --port build/ttyLOGGER dump 20
    python3 tools/logger_cli.py --port build/ttyLOGGER plot --out docs/img/log.png
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from logger_proto import LoggerClient  # noqa: E402


def fmt_ts(ts: int) -> str:
    if ts > 1_000_000_000:
        return time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(ts))
    return f"+{ts}s"


def cmd_plot(cli: LoggerClient, n: int, out: str) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    recs = cli.dump(n)
    if not recs:
        print("log is empty")
        return
    # x = record sequence number: timestamps restart from uptime after a reset
    # until the host re-syncs the clock (the board has no backup battery).
    x = [r["seq"] for r in recs]
    fig, ax1 = plt.subplots(figsize=(9, 3.6), dpi=120)
    ax1.plot(x, [r["temp_c"] for r in recs], ".-", color="#c0392b", ms=3, lw=1)
    ax1.set_xlabel("record sequence number")
    ax1.set_ylabel("Temperature [°C]", color="#c0392b")
    ax2 = ax1.twinx()
    ax2.plot(x, [r["rh_pct"] for r in recs], ".-", color="#2471a3", ms=3, lw=1)
    ax2.set_ylabel("Relative humidity [%]", color="#2471a3")
    # A reboot shows up as the timestamp jumping backwards (clock lost).
    boots = [b["seq"] for a, b in zip(recs, recs[1:]) if b["ts"] < a["ts"]]
    for i, s in enumerate(boots):
        ax1.axvline(s - 0.5, color="#7f8c8d", ls="--", lw=0.8,
                    label="reset (power cut / watchdog / fault)" if i == 0 else None)
    if boots:
        ax1.legend(loc="upper left", fontsize=8)
    ax1.set_title(f"{len(recs)} records read back from external flash (seq {recs[0]['seq']}..{recs[-1]['seq']})")
    ax1.grid(alpha=0.3)
    fig.tight_layout()
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    fig.savefig(out)
    print(f"saved {out}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default=os.environ.get("LOGGER_PORT", "build/ttyLOGGER"))
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ping")
    sub.add_parser("status")
    p = sub.add_parser("interval"); p.add_argument("seconds", type=int)
    p = sub.add_parser("dump"); p.add_argument("n", type=int, nargs="?", default=20)
    p.add_argument("--json", action="store_true")
    sub.add_parser("clear")
    sub.add_parser("time-sync")
    sub.add_parser("fault")
    sub.add_parser("clear-fault")
    sub.add_parser("wdg-test")
    sub.add_parser("hardfault-test")
    p = sub.add_parser("plot"); p.add_argument("n", type=int, nargs="?", default=0)
    p.add_argument("--out", default="docs/img/log_plot.png")
    args = ap.parse_args()

    cli = LoggerClient(args.port)
    try:
        if args.cmd == "ping":
            print(cli.ping())
        elif args.cmd == "status":
            print(json.dumps(cli.status(), indent=2))
        elif args.cmd == "interval":
            cli.set_interval(args.seconds)
            print(f"interval set to {args.seconds} s (persisted in flash)")
        elif args.cmd == "dump":
            recs = cli.dump(args.n)
            if args.json:
                print(json.dumps(recs, indent=1))
            else:
                print(f"{'seq':>7}  {'time':>19}  {'temp °C':>8}  {'RH %':>6}")
                for r in recs:
                    print(f"{r['seq']:>7}  {fmt_ts(r['ts']):>19}  {r['temp_c']:>8.2f}  {r['rh_pct']:>6.2f}")
        elif args.cmd == "clear":
            cli.clear_log()
            print("log cleared (logical clear marker written)")
        elif args.cmd == "time-sync":
            cli.set_time()
            print("node clock set to host time")
        elif args.cmd == "fault":
            f = cli.fault_info()
            for k in ("pc", "lr", "cfsr", "hfsr", "bfar"):
                f[k] = f"0x{f[k]:08X}"
            print(json.dumps(f, indent=2))
        elif args.cmd == "clear-fault":
            cli.clear_fault()
            print("fault record cleared")
        elif args.cmd == "wdg-test":
            cli.force_wdg_test()
            print("SensorTask will deadlock now; expect an IWDG reset in ~3.5 s")
        elif args.cmd == "hardfault-test":
            cli.force_fault()
            print("HardFault triggered; run 'fault' after the node is back")
        elif args.cmd == "plot":
            cmd_plot(cli, args.n, args.out)
    finally:
        cli.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
