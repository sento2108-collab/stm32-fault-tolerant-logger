"""Host-side implementation of the logger UART protocol (see middleware/protocol.h).

Frame: SOF(0xA5) LEN SEQ CMD PAYLOAD[LEN] CRC16_HI CRC16_LO
CRC-16/CCITT-FALSE over LEN..PAYLOAD. Payload fields are little-endian.
"""
from __future__ import annotations

import struct
import time
from dataclasses import dataclass

import serial

SOF = 0xA5
MAX_PAYLOAD = 64
RESP = 0x80

CMD_PING, CMD_GET_STATUS, CMD_SET_INTERVAL, CMD_DUMP_LOG = 0x00, 0x01, 0x02, 0x03
CMD_CLEAR_LOG, CMD_FORCE_WDG_TEST, CMD_GET_FAULT_INFO = 0x04, 0x05, 0x06
CMD_SET_TIME, CMD_FORCE_FAULT, CMD_CLEAR_FAULT, CMD_NACK = 0x07, 0x08, 0x09, 0x7F

ST_OK, ST_DATA = 0x00, 0x01
ST_ERR_CRC, ST_ERR_LEN, ST_ERR_UNKNOWN, ST_ERR_ARG = 0x10, 0x11, 0x12, 0x13
ST_ERR_STORAGE = 0x15

RESET_CAUSES = ["POWER_ON", "PIN", "SOFTWARE", "IWDG", "WWDG", "LOW_POWER", "UNKNOWN"]
FAULT_TYPES = ["NONE", "HARDFAULT", "WATCHDOG", "STACK_OVERFLOW", "ASSERT"]
TASK_NAMES = ["SensorTask", "StorageTask", "CliTask", "MonitorTask"]


def crc16_ccitt(data: bytes, crc: int = 0xFFFF) -> int:
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def encode(cmd: int, seq: int, payload: bytes = b"") -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too long")
    body = bytes([len(payload), seq & 0xFF, cmd & 0xFF]) + payload
    return bytes([SOF]) + body + struct.pack(">H", crc16_ccitt(body))


@dataclass
class Frame:
    cmd: int
    seq: int
    payload: bytes

    @property
    def status(self) -> int:
        return self.payload[0] if self.payload else -1


class Parser:
    """Byte-stream parser mirroring the firmware state machine."""

    def __init__(self) -> None:
        self.buf = bytearray()

    def feed(self, data: bytes) -> list[Frame]:
        self.buf += data
        out = []
        while True:
            i = self.buf.find(bytes([SOF]))
            if i < 0:
                self.buf.clear()
                break
            del self.buf[:i]
            if len(self.buf) < 2:
                break
            ln = self.buf[1]
            if ln > MAX_PAYLOAD:
                del self.buf[0]
                continue
            total = ln + 6
            if len(self.buf) < total:
                break
            body = bytes(self.buf[1:4 + ln])
            crc = struct.unpack(">H", self.buf[4 + ln:6 + ln])[0]
            if crc == crc16_ccitt(body):
                out.append(Frame(cmd=body[2], seq=body[1], payload=body[3:]))
                del self.buf[:total]
            else:
                del self.buf[0]          # resync on next SOF
        return out


class ProtocolError(Exception):
    pass


class LoggerClient:
    def __init__(self, port: str, baud: int = 115200, timeout: float = 2.0):
        self.ser = serial.Serial(port, baud, timeout=0.05)
        self.timeout = timeout
        self.parser = Parser()
        self.seq = 0
        self.pending: list[Frame] = []

    def close(self) -> None:
        self.ser.close()

    # -- transport --------------------------------------------------------
    def send_raw(self, data: bytes) -> None:
        self.ser.write(data)
        self.ser.flush()

    def _next_seq(self) -> int:
        self.seq = (self.seq + 1) & 0xFF
        return self.seq

    def read_frames(self, timeout: float) -> list[Frame]:
        end = time.monotonic() + timeout
        frames: list[Frame] = []
        while time.monotonic() < end and not frames:
            frames = self.parser.feed(self.ser.read(256))
        return frames

    def transact(self, cmd: int, payload: bytes = b"", timeout: float | None = None,
                 multi: bool = False) -> list[Frame]:
        """Send a command, collect responses (until the final status frame)."""
        seq = self._next_seq()
        self.ser.reset_input_buffer()
        self.parser = Parser()
        self.send_raw(encode(cmd, seq, payload))
        end = time.monotonic() + (timeout or self.timeout)
        got: list[Frame] = []
        while time.monotonic() < end:
            for f in self.read_frames(0.1):
                if f.cmd == CMD_NACK:
                    raise ProtocolError(f"NACK status 0x{f.status:02X}")
                if f.cmd != (cmd | RESP) or f.seq != seq:
                    continue
                got.append(f)
                if not multi or f.status != ST_DATA:
                    return got
                end = time.monotonic() + (timeout or self.timeout)
        raise TimeoutError(f"no response to cmd 0x{cmd:02X}")

    def _simple(self, cmd: int, payload: bytes = b"") -> Frame:
        f = self.transact(cmd, payload)[-1]
        if f.status != ST_OK:
            raise ProtocolError(f"cmd 0x{cmd:02X} failed with status 0x{f.status:02X}")
        return f

    # -- commands ---------------------------------------------------------
    def ping(self) -> dict:
        p = self._simple(CMD_PING).payload
        return {"protocol": p[1], "fw": f"{p[2]}.{p[3]}"}

    def status(self) -> dict:
        p = self._simple(CMD_GET_STATUS).payload
        (uptime, cause, boots, interval, count, next_seq, temp, rh, sens_err, crc_err, recov,
         proto_err, torn, dropped) = struct.unpack_from("<IBHHIIhHHHHHHH", p, 1)
        stacks = struct.unpack_from("<4H", p, 34)
        samples = struct.unpack_from("<I", p, 44)[0]
        return {
            "uptime_s": uptime, "reset_cause": RESET_CAUSES[cause], "boot_count": boots,
            "interval_s": interval, "records": count, "next_seq": next_seq,
            "temp_c": temp / 100.0, "rh_pct": rh / 100.0, "samples": samples,
            "sensor_errors": sens_err, "sensor_crc_errors": crc_err, "bus_recoveries": recov,
            "protocol_errors": proto_err, "torn_records_skipped": torn, "dropped_samples": dropped,
            "stack_free_words": dict(zip(TASK_NAMES, stacks)),
            "storage_ready": bool(p[42]), "time_synced": bool(p[43]),
        }

    def set_interval(self, seconds: int) -> None:
        self._simple(CMD_SET_INTERVAL, struct.pack("<H", seconds))

    def dump(self, n: int = 0) -> list[dict]:
        frames = self.transact(CMD_DUMP_LOG, struct.pack("<H", n), timeout=3.0, multi=True)
        recs = []
        for f in frames:
            if f.status == ST_DATA:
                seq, ts, temp, rh = struct.unpack_from("<IIhH", f.payload, 1)
                recs.append({"seq": seq, "ts": ts, "temp_c": temp / 100.0, "rh_pct": rh / 100.0})
        end = frames[-1]
        if end.status != ST_OK:
            raise ProtocolError(f"dump failed with status 0x{end.status:02X}")
        if struct.unpack_from("<H", end.payload, 1)[0] != len(recs):
            raise ProtocolError("dump: record count mismatch")
        return list(reversed(recs))      # oldest first

    def clear_log(self) -> None:
        self._simple(CMD_CLEAR_LOG)

    def set_time(self, unix: int | None = None) -> None:
        self._simple(CMD_SET_TIME, struct.pack("<I", int(unix if unix is not None else time.time())))

    def force_wdg_test(self) -> None:
        self._simple(CMD_FORCE_WDG_TEST)

    def force_fault(self) -> None:
        self._simple(CMD_FORCE_FAULT)

    def clear_fault(self) -> None:
        self._simple(CMD_CLEAR_FAULT)

    def fault_info(self) -> dict:
        p = self._simple(CMD_GET_FAULT_INFO).payload
        ftype, cause, culprit = p[1], p[2], p[3]
        pc, lr, cfsr, hfsr, bfar, uptime = struct.unpack_from("<6I", p, 4)
        boots = struct.unpack_from("<H", p, 28)[0]
        return {
            "fault": FAULT_TYPES[ftype] if ftype < len(FAULT_TYPES) else ftype,
            "reset_cause": RESET_CAUSES[cause] if cause < len(RESET_CAUSES) else cause,
            "culprit": TASK_NAMES[culprit] if culprit < len(TASK_NAMES) else None,
            "pc": pc, "lr": lr, "cfsr": cfsr, "hfsr": hfsr, "bfar": bfar,
            "uptime_s": uptime, "boot_count": boots,
        }

    def wait_alive(self, timeout: float = 10.0) -> dict:
        """Poll PING until the node answers (e.g. after a reset)."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            try:
                return self.ping()
            except (TimeoutError, ProtocolError):
                time.sleep(0.2)
        raise TimeoutError("node did not come back")
