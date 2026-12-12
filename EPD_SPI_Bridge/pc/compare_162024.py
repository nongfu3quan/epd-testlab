"""compare_162024：同一张照片三栏对比 —— 左 16 档、中 20 档、右 24 档，一次渲染。

三套方案各自保持上一轮单独出图时的标定（这样比出来才是真实的 16 vs 20 vs 24）：
    16 档：16 轮 x 2 帧，亮度 35 -> 158 线性
    20 档：17 轮 x 2 帧 + 3 轮 x 1 帧，亮度 22.9 -> 158（8.2 灰/轮实测斜率）
    24 档：24 轮 x 2 帧，亮度 28 -> 158 线性

渲染时间轴（27 拍）：
    拍 1~16   2 帧  三栏都按各自轮数参与
    拍 17     2 帧  中栏(第17轮) + 右栏(第17轮)
    拍 18~20  1 帧  只有中栏（黑端 1 帧细切）
    拍 21~27  2 帧  只有右栏剩余第 18~24 轮

三栏各 266 px 宽（照片横向压到 1/3），中缝 1 px 留白，顶部标 16 / 20 / 24。

用法： python compare_162024.py <src.png> [gam=1.0] [blur=1.0]
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"C:\gdey_build\shots\girl_src.png"
PREV = r"compare_162024_prev.png"

SLOPE, B0, R0 = 0.00589, 50.0, 0.209
B_WHITE = 169
CW = 266
X = [(0, 266), (267, 533), (534, 800)]


def _ref(b):
    return R0 + (b - B0) * SLOPE


def _cuts(B):
    ref = [_ref(b) for b in B] + [_ref(B_WHITE)]
    return [(ref[i] + ref[i + 1]) / 2 for i in range(len(B) - 1)]


B16 = [35 + (158 - 35) * i / 15 for i in range(16)]
B20 = [22.9, 24.2, 25.5, 26.8, 35, 43.2, 51.4, 59.6, 67.8, 76,
       84.2, 92.4, 100.6, 108.8, 117, 125.2, 133.4, 141.6, 149.8, 158]
B24 = [28 + (158 - 28) * i / 23 for i in range(24)]

CUT16, CUT20, CUT24 = _cuts(B16), _cuts(B20), _cuts(B24)

FONT = {"0": ("111", "101", "101", "101", "111"),
        "1": ("010", "110", "010", "010", "111"),
        "2": ("111", "001", "111", "100", "111"),
        "3": ("111", "001", "111", "001", "111"),
        "4": ("101", "101", "111", "001", "001"),
        "5": ("111", "100", "111", "001", "111"),
        "6": ("111", "100", "111", "101", "111"),
        "7": ("111", "001", "001", "001", "001"),
        "8": ("111", "101", "111", "101", "111"),
        "9": ("111", "101", "111", "001", "111")}
SC = 4


def draw_text(mask, txt, x0, y0, sc=SC, gap=4):
    x = x0
    for ch in txt:
        for r, row in enumerate(FONT[ch]):
            for c, bit in enumerate(row):
                if bit == "1":
                    mask[y0 + r * sc:y0 + (r + 1) * sc,
                         x + c * sc:x + (c + 1) * sc] = True
        x += 3 * sc + gap


def _arg(name, default):
    for a in sys.argv[2:]:
        if a.startswith(name + "="):
            return float(a.split("=", 1)[1])
    return default


GAM = _arg("gam", 1.0)
BLUR = _arg("blur", 1.0)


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


def col_lv(img, cuts, nlv, b_dark):
    im = ImageOps.fit(img.convert("L"), (CW, H), method=Image.LANCZOS)
    im = im.filter(ImageFilter.GaussianBlur(BLUR))
    L = np.asarray(im).astype(np.float32) / 255.0
    lo, hi = np.percentile(L, 2), np.percentile(L, 99)
    L = np.clip((L - lo) / max(1e-6, hi - lo), 0, 1) ** GAM
    off, top = _ref(b_dark), _ref(158)
    L = off + (top - off) * L
    return np.digitize(L, cuts).astype(np.int8)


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

    img = Image.open(SRC)
    lv16 = col_lv(img, CUT16, 16, 35)
    lv20 = col_lv(img, CUT20, 20, 22.9)
    lv24 = col_lv(img, CUT24, 24, 28)
    n16 = np.where(lv16 < 16, 16 - lv16, 0).astype(np.int8)
    n20 = np.where(lv20 < 20, 20 - lv20, 0).astype(np.int8)
    n24 = np.where(lv24 < 24, 24 - lv24, 0).astype(np.int8)
    print("hist16", [(i, int((lv16 == i).sum())) for i in range(17)])
    print("hist20", [(i, int((lv20 == i).sum())) for i in range(21)])
    print("hist24", [(i, int((lv24 == i).sum())) for i in range(25)])

    lm = np.zeros((H, W), dtype=bool)
    draw_text(lm, "16", X[0][0] + 8, 8)
    draw_text(lm, "20", X[1][0] + 8, 8)
    draw_text(lm, "24", X[2][0] + 8, 8)

    # 每拍: (帧数, 参与的栏, 门槛轮次)
    phases = [(2, ("16", "20", "24"), r) for r in range(1, 17)]
    phases.append((2, ("20", "24"), 17))
    phases += [(1, ("20",), r) for r in (18, 19, 20)]
    phases += [(2, ("24",), r) for r in range(18, 25)]

    prev = np.zeros((H, W), dtype=np.uint8)
    for i, (nv, n) in enumerate(((n16, 16), (n20, 20), (n24, 24))):
        sub = prev[:, X[i][0]:X[i][1]]
        sub[:] = (250 - (250 - 26) * (nv / n)).astype(np.uint8)
    prev[lm] = 0
    prev[:, 266] = 255
    prev[:, 533] = 255
    Image.fromarray(prev).save(PREV)

    NE = {"16": (n16, X[0]), "20": (n20, X[1]), "24": (n24, X[2])}
    print(f"phases {len(phases)}")
    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        acc = np.zeros((H, W), dtype=bool)
        t0 = time.perf_counter()
        for i, (fr, who, th) in enumerate(phases, start=1):
            m = lm.copy()
            for w in who:
                arr, (xa, xb) = NE[w]
                sub = np.zeros((H, W), dtype=bool)
                sub[:, xa:xb] = arr >= th
                m |= sub
            old = acc & ~m
            acc |= m
            ms = shot(pack(old), pack(acc), build(fr))
            print(f"  p{i:2d} {fr}帧 {''.join(w for w in who):>6} 门槛{th:2d} px={int(m.sum()):6d} {ms:5.0f} ms")
        print(f"render total {(time.perf_counter() - t0):.1f} s")
    finally:
        br.close()


if __name__ == "__main__":
    main()
