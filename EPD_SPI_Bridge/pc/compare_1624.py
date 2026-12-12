"""compare_1624：一张照片左右对比 —— 左半 16 档、右半 24 档，同一次渲染。

两套方案都按"每轮固定 2 帧"：
    16 档 = 最多 16 轮（累计 2~32 帧）
    24 档 = 最多 24 轮（累计 2~48 帧）
所以可以共用一条 24 轮的渲染时间轴：左半像素推到第 16 轮就退出，右半推到第 24 轮。

亮度目标：16 档在 158->35 之间均分，24 档在 158->28 之间均分，纸白单独一档。
顶部标 "16" / "24"，固定推黑；中缝留 6 px 白。

用法： python compare_1624.py <src.png> [gam=1.0] [blur=1.0] [contrast=1.0]
"""
import sys
import time
import numpy as np
from PIL import Image, ImageFilter, ImageOps
from epd_bridge import Bridge
from uc8179 import Panel, PLANE, ROW_B, W, H, BUSY_LEVEL

SRC = sys.argv[1] if len(sys.argv) > 1 and "=" not in sys.argv[1] else r"C:\gdey_build\shots\girl_src.png"
PREV = r"compare_1624_prev.png"

STEP = 2
N16, N24 = 16, 24
HW = W // 2                      # 400
DIV = 3                          # 中缝半宽
B_WHITE = 169
SLOPE, B0, R0 = 0.00589, 50.0, 0.209

B16 = [35 + (158 - 35) * i / (N16 - 1) for i in range(N16)]    # 深 -> 浅（递增）
B24 = [28 + (158 - 28) * i / (N24 - 1) for i in range(N24)]


def _ref(b):
    return R0 + (b - B0) * SLOPE


def _cuts(B):
    ref = [_ref(b) for b in B] + [_ref(B_WHITE)]
    return [(ref[i] + ref[i + 1]) / 2 for i in range(len(B) - 1)]


CUT16, CUT24 = _cuts(B16), _cuts(B24)
PREV16 = [int(round(28 + i * 9)) for i in range(N16 + 1)]
PREV24 = [int(round(28 + i * 6)) for i in range(N24 + 1)]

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
SC = 5
LY = 8


def draw_text(mask, txt, x0, y0, sc=SC, gap=5):
    x = x0
    for ch in txt:
        g = FONT[ch]
        for r, row in enumerate(g):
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
CONTRAST = _arg("contrast", 1.0)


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


def tone(img, off, hi):
    im = ImageOps.fit(img.convert("L"), (HW, H), method=Image.LANCZOS)
    im = im.filter(ImageFilter.GaussianBlur(BLUR))
    L = np.asarray(im).astype(np.float32) / 255.0
    lo, hh = np.percentile(L, 2), np.percentile(L, 99)
    L = np.clip((L - lo) / max(1e-6, hh - lo), 0, 1) ** GAM
    if CONTRAST != 1.0:
        L = np.clip(0.5 + (L - 0.5) * CONTRAST, 0, 1)
    return off + (hi - off) * L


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
    off16, hi16 = _ref(B16[0]), _ref(B_WHITE)
    off24, hi24 = _ref(B24[0]), _ref(B_WHITE)
    lv16 = np.digitize(tone(img, off16, hi16), CUT16).astype(np.int8)     # 0..16
    lv24 = np.digitize(tone(img, off24, hi24), CUT24).astype(np.int8)     # 0..24
    print("hist16", [(i, int((lv16 == i).sum())) for i in range(N16 + 1)])
    print("hist24", [(i, int((lv24 == i).sum())) for i in range(N24 + 1)])

    r16 = np.where(lv16 < N16, N16 - lv16, 0).astype(np.int8)            # 需要推几轮
    r24 = np.where(lv24 < N24, N24 - lv24, 0).astype(np.int8)

    need = np.zeros((H, W), dtype=np.int8)
    need[:, :HW - DIV] = r16[:, :HW - DIV]
    need[:, HW + DIV:] = r24[:, DIV:]
    need[:, HW - DIV:HW + DIV] = 0                                       # 中缝留白

    lm = np.zeros((H, W), dtype=bool)
    draw_text(lm, "16", 12, LY)
    draw_text(lm, "24", HW + 12, LY)

    prev = np.zeros((H, W), dtype=np.uint8)
    for i in range(N24 + 1):
        prev[:, HW + DIV:][need[:, HW + DIV:] == N24 - i] = PREV24[min(i, N24)]
    for i in range(N16 + 1):
        prev[:, :HW - DIV][need[:, :HW - DIV] == N16 - i] = PREV16[min(i, N16)]
    prev[lm] = 0
    prev[:, HW - DIV:HW + DIV] = 255
    Image.fromarray(prev).save(PREV)

    print(f"rounds 24 x {STEP}帧（左 16 档在第 16 轮退出）")
    try:
        t = p.full_3c(bytes(PLANE), bytes(PLANE))
        print(f"full clear {t['total'] * 1000:.0f} ms")
        acc = np.zeros((H, W), dtype=bool)
        t0 = time.perf_counter()
        for r in range(1, N24 + 1):
            m = (need >= r) | lm
            old = acc & ~m
            acc |= m
            ms = shot(pack(old), pack(acc), build(STEP))
            print(f"  r{r:2d} 累计{r * STEP:2d}帧 px={int(m.sum()):6d} {ms:5.0f} ms")
        print(f"render total {(time.perf_counter() - t0):.2f} s")
    finally:
        br.close()


if __name__ == "__main__":
    main()
