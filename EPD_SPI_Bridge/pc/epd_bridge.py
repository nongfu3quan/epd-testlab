"""EPD_SPI_Bridge 的 PC 端协议封装（纯字节透传）。

板子只做 CS/DC/RST/BUSY + SPI 转发；这里负责把"命令/数据/等待"打包成帧。
"""
import struct
import time

import serial


def crc8(data: bytes) -> int:
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if (c & 0x80) else ((c << 1) & 0xFF)
    return c


class Bridge:
    OP_PING, OP_SETPIN, OP_RSTP, OP_W, OP_DATA, OP_BUSY, OP_SPI, OP_INFO, OP_SCRIPT, OP_HB = range(1, 11)

    PINS = {"cs": 0, "dc": 1, "rst": 2}

    def __init__(self, port="COM5", baud=2_000_000, timeout=8.0):
        self.port = port
        self.baud = baud
        self.s = serial.Serial(port, baud, timeout=timeout, write_timeout=20)
        self.s.reset_input_buffer()
        time.sleep(1.5)          # 等板子重启完
        self.s.reset_input_buffer()
        self.t_roundtrip = 0.0

    # ------------------------------------------------------------------ 底层
    def _frame(self, op, payload=b"", want_reply=True):
        body = bytes([op]) + struct.pack("<H", len(payload)) + payload
        pkt = b"\xA5\x5A" + body + bytes([crc8(body)])
        t0 = time.perf_counter()
        self.s.write(pkt)
        if not want_reply:
            return 0, 0.0, b""
        hdr = self._read_header()
        if hdr[1] != op:
            # 迟到的旧回包，再读一帧
            hdr = self._read_header()
        st = hdr[2]
        us = struct.unpack("<I", hdr[3:7])[0]
        n = hdr[7]
        extra = b""
        if n:
            extra = self._read_exact(n)
            c = self._read_exact(1)[0]
            if crc8(extra) != c:
                raise RuntimeError("payload crc 错")
        self.t_roundtrip = time.perf_counter() - t0
        return st, us / 1000.0, extra

    def _read_header(self):
        """扫到 0x5B 对齐再读 7 字节，容忍迟到/残留的回包。"""
        b = self._read_exact(1)[0]
        guard = 0
        while b != 0x5B and guard < 512:
            b = self._read_exact(1)[0]
            guard += 1
        return bytes([b]) + self._read_exact(7)

    def _read_exact(self, n):
        b = b""
        while len(b) < n:
            chunk = self.s.read(n - len(b))
            if not chunk:
                raise RuntimeError("串口超时（板子没回包）")
            b += chunk
        return b

    def _check(self, op, payload=b""):
        st, ms, extra = self._frame(op, payload)
        if st != 0:
            raise RuntimeError(f"op={op:#04x} status={st}")
        return ms, extra

    # ------------------------------------------------------------------ 原语
    def ping(self):
        self._check(self.OP_PING)
        return True

    def info(self):
        _, extra = self._check(self.OP_INFO)
        return extra.decode("ascii", "replace")

    def set_pin(self, name, level):
        self._check(self.OP_SETPIN, bytes([self.PINS[name], 1 if level else 0]))

    def reset_pulse(self, ms=10):
        return self._check(self.OP_RSTP, struct.pack("<H", ms))[0]

    def w(self, cmd, data=b""):
        """一条命令（DC=0）+ 若干数据（DC=1），一次 CS。"""
        return self._check(self.OP_W, bytes([cmd]) + bytes(data))[0]

    def data(self, block):
        """整块数据（DC=1），一次 CS。"""
        return self._check(self.OP_DATA, b"\x00" + bytes(block))[0]

    def data_stream(self, block, chunk=8192):
        """分块流式写，避免高波特率下一次压太多字节日志溢出。"""
        block = bytes(block)
        n = len(block)
        if n == 0:
            return 0.0
        t0 = time.perf_counter()
        off = 0
        first = True
        while off < n:
            part = block[off:off + chunk]
            off += len(part)
            last = off >= n
            mode = 3 if last else (1 if first else 2)
            self._check(self.OP_DATA, bytes([mode]) + part)
            first = False
        return (time.perf_counter() - t0) * 1000.0

    def busy(self, level=1, timeout_ms=45000):
        return self._check(self.OP_BUSY, struct.pack("<BH", level, timeout_ms & 0xFFFF))[0]

    def set_spi(self, mhz):
        self._check(self.OP_SPI, bytes([int(mhz)]))

    def script(self, ops):
        """ops = [(dc, bytes), ...]，一次往返发完一串短写。"""
        payload = b""
        for dc, b in ops:
            payload += bytes([1 if dc else 0]) + struct.pack("<H", len(b)) + bytes(b)
        return self._check(self.OP_SCRIPT, payload)[0]

    def hb(self):
        self._check(self.OP_HB)

    def close(self):
        try:
            self.s.close()
        except Exception:
            pass
