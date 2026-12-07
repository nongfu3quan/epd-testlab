"""UC8179 / GDEW075Z08 驱动栈 —— 全部跑在 PC 上，板子只转发字节。

命令顺序照已经实测过的 w21 配方：
  黑白快刷 / 局刷：0x91 -> 0x90 窗口 -> 0x10(旧,反相) + 0x13(新) -> 0x00=0x3f
                   -> 0x01 PWR -> 0x82 VCOM -> 0x50 -> 0x20..0x25 六组 LUT(各42字节)
                   -> 0x04 上电 -> 0x90 窗口 -> 0x12 -> busy -> 0x92 -> 0x02
  三色全刷：0x01/0x06/0x04/0x00=0x0f/0x61/0x15/0x50/0x60 -> 数据 -> 0x12
"""
import struct
import time

W, H = 800, 480
ROW_B = W // 8              # 100 字节/行
PLANE = ROW_B * H           # 48000
BUSY_LEVEL = 1              # 屏的 BUSY 空闲为高

# 252 字节 = 6 组 x 42 字节（7 行 x 6 列），来自 GxEPD2 的 OTP 局刷表
LUT_DEFAULT = bytes([
    0x00,0x03,0x05,0x00,0x00,0x02, 0x00,0x05,0x05,0x00,0x00,0x01,
    0x00,0x05,0x05,0x00,0x00,0x01, 0x00,0x05,0x05,0x00,0x00,0x03,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,                      # LUT0 VCOM
    0x00,0x03,0x05,0x00,0x00,0x02, 0x00,0x05,0x05,0x00,0x00,0x01,
    0x00,0x05,0x05,0x00,0x00,0x01, 0x00,0x05,0x05,0x00,0x00,0x03,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,                      # LUT1 WW
    0x20,0x03,0x05,0x00,0x00,0x02, 0x20,0x05,0x05,0x00,0x00,0x01,
    0x00,0x05,0x05,0x00,0x00,0x01, 0x20,0x05,0x05,0x00,0x00,0x03,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,                      # LUT2 KW
    0x40,0x03,0x05,0x00,0x00,0x02, 0x40,0x05,0x05,0x00,0x00,0x01,
    0x00,0x05,0x05,0x00,0x00,0x01, 0x40,0x05,0x05,0x00,0x00,0x03,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,                      # LUT3 WK
    0x00,0x03,0x05,0x00,0x00,0x02, 0x00,0x05,0x05,0x00,0x00,0x01,
    0x00,0x05,0x05,0x00,0x00,0x01, 0x00,0x05,0x05,0x00,0x00,0x03,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,                      # LUT4 KK
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,                      # LUT5 保留
])


class Panel:
    def __init__(self, bridge, verbose=True):
        self.br = bridge
        self.verbose = verbose
        # 可调寄存器
        self.pwr = bytearray([0x07, 0x07, 0x3F, 0x3F])
        self.bst = bytearray([0x17, 0x17, 0x28, 0x17])
        self.cdi_full = bytearray([0x11, 0x07])
        self.psr_full = 0x0F
        self.vcom = 0x28
        self.lut = bytearray(LUT_DEFAULT)
        self.timing = {}

    # ------------------------------------------------------------------ 工具
    def _log(self, *a):
        if self.verbose:
            print(*a)

    @staticmethod
    def _win(x, y, w, h):
        x -= x % 8
        w -= w % 8
        xe, ye = x + w - 1, y + h - 1
        return x, y, w, h, bytes([x // 256, x % 256, xe // 256, xe % 256,
                                  y // 256, y % 256, ye // 256, ye % 256, 0x01])

    @staticmethod
    def _crop(plane, x, y, w, h):
        stride = w // 8
        out = bytearray(stride * h)
        for r in range(h):
            src = (y + r) * ROW_B + x // 8
            out[r * stride:(r + 1) * stride] = plane[src:src + stride]
        return bytes(out)

    def reset(self):
        self.br.reset_pulse(10)
        self.br.busy(BUSY_LEVEL, 45000)

    def set_spi(self, mhz):
        self.br.set_spi(mhz)

    # ------------------------------------------------------------------ 三色全刷
    def full_3c(self, bw, red):
        """bw/red: 各 48000 字节；注意屏侧传入位 1 = 黑 / 1 = 红（函数内部对 0x10 做了 b^0xFF）"""
        assert len(bw) == PLANE and len(red) == PLANE
        t = {}
        t0 = time.perf_counter()

        self.reset()
        for c, d in [(0x01, bytes(self.pwr)), (0x06, bytes(self.bst))]:
            self.br.w(c, d)
        self.br.w(0x04)
        self.br.busy(BUSY_LEVEL, 45000)
        for c, d in [(0x00, bytes([self.psr_full])),
                     (0x61, bytes([W // 256, W % 256, H // 256, H % 256])),
                     (0x15, b"\x00"),
                     (0x50, bytes(self.cdi_full)),
                     (0x60, b"\x22")]:
            self.br.w(c, d)
        t["init"] = time.perf_counter() - t0

        t1 = time.perf_counter()
        self.br.w(0x10)
        self.br.data_stream(bytes(b ^ 0xFF for b in bw))
        self.br.w(0x13)
        self.br.data_stream(red)
        t["write"] = time.perf_counter() - t1

        t2 = time.perf_counter()
        self.br.w(0x12)
        time.sleep(0.001)
        self.br.busy(BUSY_LEVEL, 60000)
        t["refresh"] = time.perf_counter() - t2
        t["total"] = sum(t.values())
        self.timing = t
        return t

    # ------------------------------------------------------------------ 黑白快刷 / 局刷
    def bw_fast(self, bw, x=0, y=0, w=W, h=H, lut=None, clear_after=False):
        x, y, w, h, win = self._win(x, y, w, h)
        sub = self._crop(bw, x, y, w, h) if (w != W or h != H) else bytes(bw)
        inv = bytes(b ^ 0xFF for b in sub)
        lut = bytes(self.lut if lut is None else lut)
        t = {}
        t0 = time.perf_counter()

        self.reset()
        # 0x91 进局刷模式 + 0x90 设窗口
        self.br.w(0x91)
        self.br.w(0x90, win)
        t["win"] = time.perf_counter() - t0

        t1 = time.perf_counter()
        self.br.w(0x10)
        self.br.data_stream(bytes(b ^ 0xFF for b in sub))
        self.br.w(0x13)
        self.br.data_stream(sub)
        t["write"] = time.perf_counter() - t1

        t2 = time.perf_counter()
        for c, d in [(0x00, b"\x3f"), (0x01, bytes(self.pwr)),
                     (0x82, bytes([self.vcom])), (0x50, b"\x10\x07")]:
            self.br.w(c, d)
        for k in range(6):
            self.br.w(0x20 + k, lut[k * 42:(k + 1) * 42])
        self.br.w(0x04)
        self.br.busy(BUSY_LEVEL, 45000)
        t["setup"] = time.perf_counter() - t2

        t3 = time.perf_counter()
        self.br.w(0x90, win)
        self.br.w(0x12)
        time.sleep(0.001)
        self.br.busy(BUSY_LEVEL, 45000)
        t["refresh"] = time.perf_counter() - t3

        t4 = time.perf_counter()
        self.br.w(0x92)
        self.br.w(0x02)
        self.br.busy(BUSY_LEVEL, 45000)
        t["poweroff"] = time.perf_counter() - t4

        t["total"] = sum(t.values())
        self.timing = t
        return t

    # ------------------------------------------------------------------ 灰度（早期实验，已被时间调制取代）
    def _lut4(self):
        """库里的 4 灰表（l4_2x），按 6 组 x 42 字节重排，缺的行补 0。"""
        rows = [
            [(0x00, 10, 0, 0, 0, 1), (0x60, 20, 20, 0, 0, 2), (0x00, 20, 0, 0, 0, 1)],   # 0x20 VCOM
            [(0x40, 10, 0, 0, 0, 1), (0x90, 20, 20, 0, 0, 2), (0x10, 20, 10, 0, 0, 1)],  # 0x21 WW
            [(0x40, 10, 0, 0, 0, 1), (0x90, 20, 20, 0, 0, 2), (0x00, 20, 10, 0, 0, 1)],  # 0x22 深灰
            [(0x40, 10, 0, 0, 0, 1), (0x90, 20, 20, 0, 0, 2), (0x00, 20, 10, 0, 0, 1)],  # 0x23 浅灰
            [(0x80, 10, 0, 0, 0, 1), (0x90, 20, 20, 0, 0, 2), (0x08, 20, 10, 0, 0, 1)],  # 0x24 黑
            [(0x40, 10, 0, 0, 0, 1), (0x90, 20, 20, 0, 0, 2), (0x10, 20, 10, 0, 0, 1)],  # 0x25 BD
        ]
        buf = bytearray()
        for grp in rows:
            for row in grp:
                buf += bytes(row)
            buf += bytes(42 - len(grp) * 6)
        return bytes(buf)

    def gray4(self, old, new):
        """一次刷新出 4 级：像素的 (old,new) 两位组合选 LUT 组，一级一组。"""
        t = {}
        t0 = time.perf_counter()
        self.reset()
        t["reset"] = time.perf_counter() - t0

        t1 = time.perf_counter()
        self.br.w(0x10)
        self.br.data_stream(bytes(b ^ 0xFF for b in old))
        self.br.w(0x13)
        self.br.data_stream(bytes(b ^ 0xFF for b in new))
        t["write"] = time.perf_counter() - t1

        t2 = time.perf_counter()
        for c, d in [(0x00, b"\x3f"), (0x01, bytes([0x17, 0x17, 0x3F, 0x3F, 0x11])),
                     (0x82, b"\x2f"), (0x50, b"\x00\x07")]:
            self.br.w(c, d)
        lut = self._lut4()
        for k in range(6):
            self.br.w(0x20 + k, lut[k * 42:(k + 1) * 42])
        self.br.w(0x04)
        self.br.busy(BUSY_LEVEL, 45000)
        t["setup"] = time.perf_counter() - t2

        t3 = time.perf_counter()
        self.br.w(0x12)
        self.br.busy(BUSY_LEVEL, 60000)
        t["refresh"] = time.perf_counter() - t3

        t4 = time.perf_counter()
        self.br.w(0x02)
        self.br.busy(BUSY_LEVEL, 45000)
        t["poweroff"] = time.perf_counter() - t4

        t["total"] = sum(t.values())
        self.timing = t
        return t

    def gray_stack(self, passes, hold_power=True):
        """位权叠堆（已弃用）：passes = [(plane, frames[, vs_byte]), ...]。"""
        assert passes, "至少要一遍"
        t = {}
        t0 = time.perf_counter()

        self.reset()
        lut = bytearray(252)
        for grp in (2, 4):
            off = grp * 42
            lut[off + 0] = 0x80
        for c, d in [(0x00, b"\x3f"), (0x01, bytes([0x17, 0x17, 0x3F, 0x3F, 0x11])),
                     (0x82, b"\x2f"), (0x50, b"\x00\x07")]:
            self.br.w(c, d)
        self.br.w(0x04)
        self.br.busy(BUSY_LEVEL, 45000)
        t["setup"] = time.perf_counter() - t0

        t["pass"] = []
        for item in passes:
            plane, frames = item[0], item[1]
            vs = item[2] if len(item) > 2 else 0x80
            tp = max(1, min(255, int(frames)))
            l2 = bytearray(lut)
            for grp in (2, 4):
                off = grp * 42
                l2[off + 0] = vs
                l2[off + 1] = tp
                l2[off + 5] = 1
            p0 = time.perf_counter()
            for k in range(6):
                self.br.w(0x20 + k, bytes(l2[k * 42:(k + 1) * 42]))
            self.br.w(0x10)
            self.br.data_stream(bytes(b ^ 0xFF for b in plane))
            self.br.w(0x13)
            self.br.data_stream(plane)
            self.br.w(0x12)
            self.br.busy(BUSY_LEVEL, 60000)
            t["pass"].append(time.perf_counter() - p0)

        t3 = time.perf_counter()
        if not hold_power:
            self.br.w(0x02)
            self.br.busy(BUSY_LEVEL, 45000)
        t["poweroff"] = time.perf_counter() - t3

        t["total"] = t["setup"] + sum(t["pass"]) + t["poweroff"]
        self.timing = t
        return t


# ---------------------------------------------------------------------- 图形
def pat_bars(w=W, h=H, bars=20):
    plane = bytearray(PLANE)
    for y in range(h):
        base = y * ROW_B
        for x in range(w):
            if ((x * bars) // w) % 2 == 0:
                plane[base + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(plane)


def pat_solid(v):
    return bytes([v]) * PLANE


# 这块屏（UC8179 + 三色膜）数据位 1 = 黑、0 = 白，全刷与快刷一致。
def pat_white():
    return pat_solid(0x00)


def pat_black():
    return pat_solid(0xFF)


def pat_red_on(bw=None):
    r = bytearray(PLANE)
    for y in range(180, 300):
        for x in range(100, 700):
            r[y * ROW_B + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(r)
