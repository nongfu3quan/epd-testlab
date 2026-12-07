"""wedge32：三十二档灰阶条（探边界用）。

受整数 TP 限制，32 个目标只落成 25 个不同档位，浅端与中段会出现重样条，
正好用来确认这块屏的分辨率上限。
"""
import time
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

TPS = [150, 85, 39, 35, 31, 28, 27, 25, 22, 20, 19, 18, 18, 17, 16, 15,
       14, 12, 12, 11, 11, 10, 9, 8, 7, 7, 6, 5, 5, 5, 4, 4]
BAR = W // len(TPS)
TOP, BOTTOM = 20, H - 20

br = Bridge("COM5", 2_000_000, timeout=300)
p = Panel(br)
p.set_spi(10)
WBOX = bytes([0, 0, (W - 1) // 256, (W - 1) % 256,
              0, 0, (H - 1) // 256, (H - 1) % 256, 0x01])


def build(tp):
    G = [bytes(42) for _ in range(6)]
    G[3] = bytes([0x40, tp, 0, 0, 0, 1] + [0] * 36)
    return G


def shot(old, new, G, to=90000):
    p.reset()
    p.br.w(0x30, bytes([0x06]))
    p.br.w(0x91)
    p.br.w(0x90, WBOX)
    p.br.w(0x10)
    p.br.data_stream(old)
    p.br.w(0x13)
    p.br.data_stream(new)
    for c, d in [(0x00, b"\x3f"), (0x01, b"\x07\x07\x3F\x3F"), (0x82, b"\x28"),
                 (0x50, b"\x10\x07")]:
        p.br.w(c, d)
    for k, gg in enumerate(G):
        p.br.w(0x20 + k, gg)
    p.br.w(0x04)
    p.br.busy(BUSY_LEVEL, 45000)
    p.br.w(0x90, WBOX)
    t0 = time.perf_counter()
    p.br.w(0x12)
    p.br.busy(BUSY_LEVEL, to)
    ms = (time.perf_counter() - t0) * 1000
    p.br.w(0x92)
    p.br.w(0x02)
    p.br.busy(BUSY_LEVEL, 45000)
    return ms


def bar_plane(i):
    x0, x1 = i * BAR, (i + 1) * BAR
    pl = bytearray(PLANE)
    for y in range(TOP, BOTTOM):
        base = y * ROW_B
        for x in range(x0, x1):
            pl[base + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(pl)


try:
    t = p.full_3c(bytes(PLANE), bytes(PLANE))
    print(f"full clear {t['total'] * 1000:.0f} ms")
    acc = bytearray(PLANE)
    t0 = time.perf_counter()
    for i, tp in enumerate(TPS):
        mk = bar_plane(i)
        old = bytes(acc)
        for k in range(PLANE):
            if mk[k]:
                acc[k] |= mk[k]
        ms = shot(old, bytes(acc), build(tp))
        print(f"bar{i:2d} x={i * BAR:3d} TP={tp:3d}  {ms:6.0f} ms")
    print(f"total {(time.perf_counter() - t0):.2f} s")
finally:
    br.close()
