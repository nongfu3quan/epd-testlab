"""photo_gray16：十六档灰照片 —— 每轮固定 2 帧，共 16 轮（累计 2~32 帧）。

和 24 档那版的关键区别：不再按"帧数表"拼 1/2/3/5 帧的混合轮次（那是 7→10 帧
一口气掉 31 灰度、20~28 帧挤成一片的根源），改成**轮内帧数恒定**。轮内帧数一致，
每轮下推的深度就近似恒定，档距自然均匀。

档位（深 -> 浅，累计帧数）：32 30 28 26 24 22 20 18 16 14 12 10 8 6 4 2，外加纸白。
预测亮度按实测曲线均分：35 43 51 60 68 76 84 92 101 109 117 125 133 142 150 158。

用法： python photo_gray16.py <src.png> [blur=1.0] [gam=1.0] [off=0.121] [hi=0.910] [contrast=1.0]
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"girl_src.png"
PREV = r"gray16_prev.png"

STEPS = 16                 # 轮数 = 档数
STEP = 2                   # 每轮帧数（恒定，这是关键）
BRIGHT = [35, 43, 51, 60, 68, 76, 84, 92,
          101, 109, 117, 125, 133, 142, 150, 158]   # 深 -> 浅
B_WHITE = 169

SLOPE = 0.00589            # 实测 50 -> 0.209、176 -> 0.952
B0, R0 = 50.0, 0.209


def _ref(b):
    return R0 + (b - B0) * SLOPE


REF = [_ref(b) for b in BRIGHT] + [_ref(B_WHITE)]     # 深 -> 浅，严格递增
CUTS = [(REF[i] + REF[i + 1]) / 2 for i in range(STEPS)]
NLV = STEPS + 1                                       # 0 最深 … 15 最浅，16 纸白
PREVIEW = [int(round(30 + i * 13.5)) for i in range(NLV)]


def _arg(name, default):
    for a in sys.argv[2:]:
        if a.startswith(name + "="):
            return float(a.split("=", 1)[1])
    return default


GAM = _arg("gam", 1.0)
SOFF = _arg("off", REF[0])
SHI = _arg("hi", REF[-1])
BLUR = _arg("blur", 1.0)
CONTRAST = _arg("contrast", 1.0)
SHADOW = _arg("shadow", 1.0)   # >1 只压暗部，中点与高光不动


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

    im = ImageOps.fit(Image.open(SRC).convert("L"), (W, H), method=Image.LANCZOS)
    im = im.filter(ImageFilter.GaussianBlur(BLUR))
    L = np.asarray(im).astype(np.float32) / 255.0
    lo, hi = np.percentile(L, 2), np.percentile(L, 99)
    L = np.clip((L - lo) / max(1e-6, hi - lo), 0, 1) ** GAM
    if CONTRAST != 1.0:                      # 围绕 0.5 拉对比
        L = np.clip(0.5 + (L - 0.5) * CONTRAST, 0, 1)
    if SHADOW != 1.0:                        # 只压暗部：L<0.5 段加 gamma，0.5 以上不动
        L = np.where(L < 0.5, 0.5 * (np.clip(L, 0, 1) / 0.5) ** SHADOW, L)
    L = SOFF + (SHI - SOFF) * L
    lv = np.digitize(L, CUTS).astype(np.int8)
    print("hist", [(i, int((lv == i).sum())) for i in range(NLV)])
    print("REF deep->light", [round(r, 3) for r in REF])

    prev = np.zeros((H, W), dtype=np.uint8)
    for i in range(NLV):
        prev[lv == i] = PREVIEW[i]
    Image.fromarray(prev).save(PREV)

    print(f"rounds {STEPS} x {STEP}帧")
    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        acc = np.zeros((H, W), dtype=bool)
        t0 = time.perf_counter()
        for j in range(STEPS):
            m = lv <= (STEPS - 1 - j)
            old = acc & ~m
            acc |= m
            ms = shot(pack(old), pack(acc), build(STEP))
            print(f"  r{j + 1:2d} 累计{(j + 1) * STEP:2d}帧 px={int(m.sum()):6d} {ms:5.0f} ms")
        print(f"render total {(time.perf_counter() - t0):.2f} s")
    finally:
        br.close()


if __name__ == "__main__":
    main()
