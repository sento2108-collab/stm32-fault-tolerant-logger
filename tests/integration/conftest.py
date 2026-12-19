"""pytest fixtures: boot the full-system simulator and connect the protocol client."""
from __future__ import annotations

import os
import subprocess
import sys
import time

import pytest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from logger_proto import LoggerClient  # noqa: E402

SIM_BIN = os.environ.get("LOGGER_SIM", os.path.join(ROOT, "build", "host", "logger_sim"))


class Sim:
    """Runs logger_sim; `console()` types commands on the board's fault console."""

    def __init__(self, tmp_path):
        self.log_path = tmp_path / "board.log"
        self.flash = tmp_path / "flash.bin"
        self._log = open(self.log_path, "w")
        self.proc = subprocess.Popen(
            [SIM_BIN, "--flash", str(self.flash), "--fresh"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self._log, text=True)
        first = self.proc.stdout.readline().split()
        assert first and first[0] == "PTY", f"simulator did not start: {first}"
        self.port = first[1]

    def console(self, line: str) -> None:
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()
        time.sleep(0.1)

    def log(self) -> str:
        self._log.flush()
        return self.log_path.read_text()

    def wait_log(self, text: str, timeout: float = 10.0) -> None:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if text in self.log():
                return
            time.sleep(0.1)
        raise AssertionError(f"'{text}' not in simulator log:\n{self.log()[-3000:]}")

    def stop(self) -> None:
        if self.proc.poll() is None:
            try:
                self.console("quit")
                self.proc.wait(timeout=5)
            except (subprocess.TimeoutExpired, BrokenPipeError):
                self.proc.kill()
        self._log.close()


@pytest.fixture
def sim(tmp_path):
    if not os.path.exists(SIM_BIN):
        pytest.skip("build the simulator first: cmake --preset host && cmake --build --preset host")
    s = Sim(tmp_path)
    yield s
    s.stop()


@pytest.fixture
def node(sim):
    c = LoggerClient(sim.port)
    c.wait_alive(5)
    yield c
    c.close()


def wait_records(node: LoggerClient, n: int, timeout: float = 15.0) -> dict:
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        st = node.status()
        if st["records"] >= n:
            return st
        time.sleep(0.25)
    raise AssertionError(f"fewer than {n} records after {timeout} s: {node.status()}")
