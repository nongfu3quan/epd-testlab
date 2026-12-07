"""photo_gray16_v2：十六档灰出图（白 + 16 级）—— 等距标定版。

档位来自楔形条实测（wedge16_v3 上屏后拍照量测，相对末档归一化）：
    TP : 150  39  30  25  21  19  17  14  12  11   9   8   7   6   5   4
    R  :.209 .258 .316 .384 .425 .466 .541 .609 .643 .718 .762 .800 .834 .873 .921 1.00
        第 17 级 = 白（不驱动）

边界取相邻档反射率中点。台阶 0.034~0.075，深端不再塌成一片。

用法：
    python photo_gray16_v2.py <src.png> [gam=1.0] [off=0.196] [hi=1.0]
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"girl_src.png"
PREV = r"gray16_prev.png"

TP_DARK = [150, 39, 30, 25, 21, 19, 17, 14, 12, 11, 9, 8, 7, 6, 5, 4]
REF = [0.196, 0.242, 0.297, 0.361, 0.399, 0.438, 0.508, 0.572,
       0.604, 0.675, 0.716, 0.752, 0.784, 0.820, 0.865, 0.940, 1.000]
CUTS = [(REF[i] + REF[i + 1]) / 2 for i in range(16)]
GAM = 1.0
PREVIEW = [int(round(45 + i * 13)) for i in range(17)]      # 45..253


def _arg(name, default):
    for a in sys.argv[2:]:
        if a.startswith(name + "="):
            return float(a.split("=", 1)[1])
    return default


GAM = _arg("gam", GAM)
SOFF = _arg("off", REF[0])
SHI = _arg("hi", REF[-1])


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
    im = im.filter(ImageFilter.GaussianBlur(1.0))
    L = np.asarray(im).astype(np.float32) / 255.0
    lo, hi = np.percentile(L, 2), np.percentile(L, 99)
    L = np.clip((L - lo) / max(1e-6, hi - lo), 0, 1) ** GAM
    L = SOFF + (SHI - SOFF) * L
    lv = np.digitize(L, CUTS).astype(np.int8)
    print("hist", [(i, int((lv == i).sum())) for i in range(17)])
    print(f"map {SOFF:.3f}..{SHI:.3f} gamma {GAM}")

    prev = np.zeros((H, W), dtype=np.uint8)
    for i in range(17):
        prev[lv == i] = PREVIEW[i]
    Image.fromarray(prev).save(PREV)
    print("preview ->", PREV)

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
