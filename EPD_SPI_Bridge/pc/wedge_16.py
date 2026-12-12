"""wedge_16：16 档灰阶，每轮固定 2 帧（共 16 轮，累计 2~32 帧）。

依据：acc3 的阶梯之所以出现 7→10 差 31 灰度、20~28 挤成一片，是因为每轮帧数
在 1/2/3/5 之间乱跳。轮内帧数统一后，"每轮掉多少"就近似恒定，档距自然均匀。

条带：第 1 条纸白（不推），第 2~17 条累计 2 4 6 8 10 12 14 16 18 20 22 24 26 28 30 32 帧。
编号 1~17，固定推黑，方便对号。

用法： python wedge_16.py
"""
import time
import numpy as np
from PIL import Image
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

STEP = 2
LEVELS = [STEP * (i + 1) for i in range(16)]      # 2,4,...,32
N = len(LEVELS) + 1
SW = W // N
Y0, RH = 40, 400

FONT = {
    "0": ("111", "101", "101", "101", "111"),
    "1": ("010", "110", "010", "010", "111"),
    "2": ("111", "001", "111", "100", "111"),
    "3": ("111", "001", "111", "001", "111"),
    "4": ("101", "101", "111", "001", "001"),
    "5": ("111", "100", "111", "001", "111"),
    "6": ("111", "100", "111", "101", "111"),
    "7": ("111", "001", "001", "001", "001"),
    "8": ("111", "101", "111", "101", "111"),
    "9": ("111", "101", "111", "001", "111"),
}
SC = 4
LY = 8


def draw_text(mask, txt, x0, y0, sc=SC, gap=4):
    x = x0
    for ch in txt:
        g = FONT[ch]
        for r, row in enumerate(g):
            for c, bit in enumerate(row):
                if bit == "1":
                    mask[y0 + r * sc:y0 + (r + 1) * sc,
                         x + c * sc:x + (c + 1) * sc] = True
        x += 3 * sc + gap


def label_mask():
    m = np.zeros((H, W), dtype=bool)
    for k in range(1, N + 1):
        txt = str(k)
        wpx = len(txt) * 3 * SC + (len(txt) - 1) * 4
        x0 = k * SW - SW // 2 - wpx // 2 if k < N else W - wpx - 2
        draw_text(m, txt, max(0, x0), LY)
    return m


def build(tp):
    strong = bytes([0x40, tp, 0, 0, 0, 1] + [0] * 36)
    G = [bytes(42) for _ in range(6)]
    G[3] = strong
    return G


def pack(mask):
    pl = bytearray(PLANE)
    for y in range(H):
        bits = mask[y]
        base = y * ROW_B
        for xb in range(ROW_B):
            seg = bits[xb * 8:xb * 8 + 8]
            if not seg.any():
                continue
            v = 0
            for b in range(8):
                if seg[b]:
                    v |= 0x80 >> b
            pl[base + xb] = v
    return bytes(pl)


def main():
    print(f"strips {N}: 纸白 + {LEVELS}")
    prev = np.full((H, W), 251, dtype=np.uint8)
    for k in range(N):
        v = 251 if k == 0 else int(245 - 205 * min(1, LEVELS[k - 1] / 42.0))
        prev[Y0:Y0 + RH, k * SW:(k + 1) * SW] = v
    lm = label_mask()
    prev[lm] = 0
    Image.fromarray(prev).save("wedge_16_prev.png")

    br = Bridge("COM5", 2_000_000, timeout=300)
    p = Panel(br)
    p.set_spi(10)
    WBOX = bytes([0, 0, (W - 1) // 256, (W - 1) % 256,
                  0, 0, (H - 1) // 256, (H - 1) % 256, 0x01])

    def shot(old, new, G, to=40000):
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

    acc = np.zeros((H, W), dtype=bool)
    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        t0 = time.perf_counter()
        for n, need in enumerate(LEVELS):
            m = lm.copy()
            for k in range(1, N):
                if LEVELS[k - 1] >= need:
                    m[Y0:Y0 + RH, k * SW:(k + 1) * SW] = True
            old = acc & ~m
            acc |= m
            ms = shot(pack(old), pack(acc), build(STEP))
            print(f"  r{n + 1:2d} +{STEP}帧 累计{need:3d} {ms:5.0f} ms")
        print(f"render total {(time.perf_counter() - t0):.1f} s")
    finally:
        br.close()


if __name__ == "__main__":
    main()
