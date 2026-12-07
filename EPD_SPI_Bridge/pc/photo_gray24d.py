"""photo_gray24d：二十四档 + 相邻两级 4×4 Bayer 抖动（台阶之间做空间混合）。

档位同 photo_gray24（0x40 强电压，VCOM 0x28）：
    150 67 37 32 28 26 23 21 19 18 17 16 15 14 13 12 11 10 9 8 7 6 5 2

抖动只混「相邻两级」：把每个像素的连续灰度换算成连续级号 u，
取 base=floor(u)，再按 4×4 Bayer 阈值决定落到 base 还是 base+1。
两级之间等效插入 16 个中间调，但不产生新的驱动档，出图仍是 24 遍。

实测：台阶确实消失，但会露出源图底噪（大理石纹）与 4 px 颗粒，已否决，留证。

用法： python photo_gray24d.py <src.png> [blur=1.0] [dith=4] [gam=1.0] [off=0.209] [hi=1.0]
      dith=0 关闭抖动；dith=8 用 8×8 矩阵（更细，颗粒更散）
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"girl_src.png"
PREV = r"gray24d_prev.png"

TP_DARK = [150, 67, 37, 32, 28, 26, 23, 21, 19, 18, 17, 16, 15, 14, 13, 12,
           11, 10, 9, 8, 7, 6, 5, 2]
REF = [0.209, 0.241, 0.271, 0.303, 0.343, 0.370, 0.404, 0.425,
       0.466, 0.504, 0.541, 0.564, 0.586, 0.609, 0.626, 0.643,
       0.718, 0.740, 0.762, 0.800, 0.834, 0.873, 0.921, 0.952, 1.000]
IDX = np.arange(25, dtype=np.float32)

BAYER4 = np.array([[0, 8, 2, 10],
                   [12, 4, 14, 6],
                   [3, 11, 1, 9],
                   [15, 7, 13, 5]], dtype=np.float32) / 16.0

BAYER8 = (np.array([[0, 32, 8, 40, 2, 34, 10, 42],
                    [48, 16, 56, 24, 50, 18, 58, 26],
                    [12, 44, 4, 36, 14, 46, 6, 38],
                    [60, 28, 52, 20, 62, 30, 54, 22],
                    [3, 35, 11, 43, 1, 33, 9, 41],
                    [51, 19, 59, 27, 49, 17, 57, 25],
                    [15, 47, 7, 39, 13, 45, 5, 37],
                    [63, 31, 55, 23, 61, 29, 53, 21]], dtype=np.float32) + 0.5) / 64.0


def _arg(name, default):
    for a in sys.argv[2:]:
        if a.startswith(name + "="):
            return float(a.split("=", 1)[1])
    return default


GAM = _arg("gam", 1.0)
SOFF = _arg("off", REF[0])
SHI = _arg("hi", REF[-1])
BLUR = _arg("blur", 1.0)
DITH = int(_arg("dith", 4))


def build(tp):
    G = [bytes(42) for _ in range(6)]
    G[3] = bytes([0x40, tp, 0, 0, 0, 1] + [0] * 36)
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
    br = Bridge("COM5", 2_000_000, timeout=240)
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

    im = ImageOps.fit(Image.open(SRC).convert("L"), (W, H), method=Image.LANCZOS)
    if BLUR > 0:
        im = im.filter(ImageFilter.GaussianBlur(BLUR))
    L = np.asarray(im).astype(np.float32) / 255.0
    lo, hi = np.percentile(L, 2), np.percentile(L, 99)
    L = np.clip((L - lo) / max(1e-6, hi - lo), 0, 1) ** GAM
    L = SOFF + (SHI - SOFF) * L

    # 连续级号：在 REF 上做单调插值，u=0 对应最深，u=24 对应纸白
    u = np.interp(L, REF, IDX).astype(np.float32)
    base = np.floor(u).astype(np.int32)
    frac = u - base
    if DITH == 8:
        T = np.tile(BAYER8, (H // 8 + 1, W // 8 + 1))[:H, :W]
    elif DITH == 4:
        T = np.tile(BAYER4, (H // 4 + 1, W // 4 + 1))[:H, :W]
    else:
        T = np.full((H, W), 0.5, dtype=np.float32)
    lv = base + (frac > T).astype(np.int32)
    lv = np.clip(lv, 0, 24).astype(np.int8)
    print("hist", [(i, int((lv == i).sum())) for i in range(25)])

    # 预览按真实反射率映射（gamma 2.2 编码），抖动平均后应看不到台阶
    lut = [int(round(255 * (r ** (1 / 2.2)))) for r in REF]
    prev = np.zeros((H, W), dtype=np.uint8)
    for i in range(25):
        prev[lv == i] = lut[i]
    Image.fromarray(prev).save(PREV)
    print("preview ->", PREV, f"blur={BLUR} dith={DITH}")

    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        acc = bytearray(PLANE)
        t0 = time.perf_counter()
        for i, tp in enumerate(TP_DARK):
            mask = (lv == i)
            n = int(mask.sum())
            if not n:
                continue
            mk = pack(mask)
            old = bytes(acc)
            for k in range(PLANE):
                if mk[k]:
                    acc[k] |= mk[k]
            ms = shot(old, bytes(acc), build(tp))
            print(f"  pass{i:2d} TP={tp:3d} px={n:6d} {ms:5.0f} ms")
        print(f"render total {(time.perf_counter() - t0):.2f} s")
    finally:
        br.close()


if __name__ == "__main__":
    main()
