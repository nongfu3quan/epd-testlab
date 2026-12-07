"""wedge_vcom：固定 TP=6，扫 VCOM（0x82），看模拟微调能挪多少反射率。

实测：163→145（约 11%），0x28 以上全部饱和。够切半个台阶，不够做第二轴。
"""
import time
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

TP = 6
VCOMS = [0x1C, 0x20, 0x24, 0x28, 0x2C, 0x30, 0x34, 0x38]
BAR = W // len(VCOMS)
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


def shot(old, new, G, vcom, to=90000):
    p.reset()
    p.br.w(0x30, bytes([0x06]))
    p.br.w(0x91)
    p.br.w(0x90, WBOX)
    p.br.w(0x10)
    p.br.data_stream(old)
    p.br.w(0x13)
    p.br.data_stream(new)
    for c, d in [(0x00, b"\x3f"), (0x01, b"\x07\x07\x3F\x3F"), (0x82, bytes([vcom])),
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
    for i, vc in enumerate(VCOMS):
        mk = bar_plane(i)
        old = bytes(acc)
        for k in range(PLANE):
            if mk[k]:
                acc[k] |= mk[k]
        ms = shot(old, bytes(acc), build(TP), vc)
        print(f"bar{i} x={i * BAR:3d} VCOM={vc:#04x}  {ms:6.0f} ms")
finally:
    br.close()
