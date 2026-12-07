"""photo_gray24：二十四档灰出图（白 + 24 级）—— 定版。

档位（纯 0x40 强电压，VCOM 0x28，整数 TP）：
    150 67 37 32 28 26 23 21 19 18 17 16 15 14 13 12 11 10 9 8 7 6 5 2
反射率（相对纸白，实测外推）：
    .209 .241 .271 .303 .343 .370 .404 .425 .466 .504 .541 .564 .586 .609
    .626 .643 .718 .740 .762 .800 .834 .873 .921 .952
    第 25 级 = 纸白（不驱动）

台阶约 0.034，仅 12→11（.075）一处偏大。
出图耗时：全刷清场 26 s + 二十四遍 ~40 s ≈ 66 s。

用法： python photo_gray24.py <src.png> [rev=1] [blur=1.0] [gam=1.0] [off=0.209] [hi=1.0]
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"girl_src.png"
PREV = r"gray24_prev.png"

TP_DARK = [150, 67, 37, 32, 28, 26, 23, 21, 19, 18, 17, 16, 15, 14, 13, 12,
           11, 10, 9, 8, 7, 6, 5, 2]
REF = [0.209, 0.241, 0.271, 0.303, 0.343, 0.370, 0.404, 0.425,
       0.466, 0.504, 0.541, 0.564, 0.586, 0.609, 0.626, 0.643,
       0.718, 0.740, 0.762, 0.800, 0.834, 0.873, 0.921, 0.952, 1.000]
CUTS = [(REF[i] + REF[i + 1]) / 2 for i in range(24)]
GAM = 1.0
PREVIEW = [int(round(35 + i * 9)) for i in range(25)]      # 35..251


def _arg(name, default):
    for a in sys.argv[2:]:
        if a.startswith(name + "="):
            return float(a.split("=", 1)[1])
    return default


GAM = _arg("gam", GAM)
SOFF = _arg("off", REF[0])
SHI = _arg("hi", REF[-1])
BLUR = _arg("blur", 1.0)      # 平滑半径：1.0 保细节，3~4 消细线（缓变图改大）
REV = int(_arg("rev", 1))     # 1 = 由浅往深推（先 TP2，最后 TP150）—— 实测观感更好，已设为默认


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
    im = im.filter(ImageFilter.GaussianBlur(BLUR))
    L = np.asarray(im).astype(np.float32) / 255.0
    lo, hi = np.percentile(L, 2), np.percentile(L, 99)
    L = np.clip((L - lo) / max(1e-6, hi - lo), 0, 1) ** GAM
    L = SOFF + (SHI - SOFF) * L
    lv = np.digitize(L, CUTS).astype(np.int8)
    print("hist", [(i, int((lv == i).sum())) for i in range(25)])
    print(f"map {SOFF:.3f}..{SHI:.3f} gamma {GAM}")

    prev = np.zeros((H, W), dtype=np.uint8)
    for i in range(25):
        prev[lv == i] = PREVIEW[i]
    Image.fromarray(prev).save(PREV)
    print("preview ->", PREV)

    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        acc = bytearray(PLANE)
        t0 = time.perf_counter()
        seq = [(tp, i) for i, tp in enumerate(TP_DARK)]
        if REV:
            seq = seq[::-1]
        for tp, i in seq:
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
