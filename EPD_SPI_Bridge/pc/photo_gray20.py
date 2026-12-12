"""photo_gray20：二十档灰照片 —— 前 17 轮固定 2 帧、最后 3 轮各 1 帧（累计 37 帧）。

亮度模型按 16 档那版的实测反推：每轮（2 帧）实际掉 8.2 灰度，
158 -> 35 用 16 轮正好对上，所以 20 档就沿这条线继续往下推：
    2~34 帧：每轮 8.2 灰；35/36/37 帧：各 1 帧，每轮约 1.3 灰（把黑端切细，别挤成一块）
预测亮度（深 -> 浅）：22.9 24.2 25.5 26.8 35 43.2 51.4 59.6 67.8 76 84.2 92.4
                      100.6 108.8 117 125.2 133.4 141.6 149.8 158，外加纸白 169。

24 档那版整幅发暗，是因为模型假设每档 5.7 灰、实际每轮掉 8.2 灰（推过头了）；
这版按真实斜率标定，曝光应该和 16 档一致，只是黑端更黑。

用法： python photo_gray20.py <src.png> [gam=1.0] [blur=1.0] [contrast=1.0]
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"C:\gdey_build\shots\girl_src.png"
PREV = r"gray20_prev.png"

ROUNDS = [2] * 17 + [1] * 3                      # 每轮帧数；累计 2..34, 35, 36, 37
NLV = len(ROUNDS)                                # 20 档
BRIGHT = [22.9, 24.2, 25.5, 26.8, 35, 43.2, 51.4, 59.6, 67.8, 76,
          84.2, 92.4, 100.6, 108.8, 117, 125.2, 133.4, 141.6, 149.8, 158]   # 深 -> 浅
B_WHITE = 169

SLOPE, B0, R0 = 0.00589, 50.0, 0.209


def _ref(b):
    return R0 + (b - B0) * SLOPE


REF = [_ref(b) for b in BRIGHT] + [_ref(B_WHITE)]
CUTS = [(REF[i] + REF[i + 1]) / 2 for i in range(NLV)]
PREVIEW = [int(round(26 + i * 10.5)) for i in range(NLV + 1)]


def _arg(name, default):
    for a in sys.argv[2:]:
        if a.startswith(name + "="):
            return float(a.split("=", 1)[1])
    return default


GAM = _arg("gam", 1.0)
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
    if CONTRAST != 1.0:
        L = np.clip(0.5 + (L - 0.5) * CONTRAST, 0, 1)
    if SHADOW != 1.0:                        # 只压暗部
        L = np.where(L < 0.5, 0.5 * (np.clip(L, 0, 1) / 0.5) ** SHADOW, L)
    L = REF[0] + (REF[-1] - REF[0]) * L
    lv = np.digitize(L, CUTS).astype(np.int8)
    print("hist", [(i, int((lv == i).sum())) for i in range(NLV + 1)])

    prev = np.zeros((H, W), dtype=np.uint8)
    for i in range(NLV + 1):
        prev[lv == i] = PREVIEW[i]
    Image.fromarray(prev).save(PREV)

    print(f"rounds {NLV}  帧数 {ROUNDS}")
    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        acc = np.zeros((H, W), dtype=bool)
        t0 = time.perf_counter()
        cum = 0
        for r, step in enumerate(ROUNDS, start=1):
            cum += step
            m = lv <= (NLV - r)
            old = acc & ~m
            acc |= m
            ms = shot(pack(old), pack(acc), build(step))
            print(f"  r{r:2d} +{step}帧 累计{cum:2d} px={int(m.sum()):6d} {ms:5.0f} ms")
        print(f"render total {(time.perf_counter() - t0):.2f} s")
    finally:
        br.close()


if __name__ == "__main__":
    main()
