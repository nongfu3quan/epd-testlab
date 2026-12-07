"""离线调映射：出预览 PNG 并按天空区块量"斑驳度"，不接硬件。

用法： python gray_prev.py <src.png> [blur] [gamma]
输出： C:\gdey_build\gray8_prev.png（九色调版，仅供对比参考）
"""
import sys
import numpy as np
from PIL import Image, ImageFilter, ImageOps

SRC = sys.argv[1]
BLUR = float(sys.argv[2]) if len(sys.argv) > 2 else 1.0
GAM = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
CUTS = [0.436, 0.509, 0.582, 0.654, 0.727, 0.799, 0.872, 0.954]
PREVIEW = [60, 80, 100, 120, 140, 160, 185, 215, 245]
W, H = 800, 480

im = ImageOps.fit(Image.open(SRC).convert("L"), (W, H), method=Image.LANCZOS)
if BLUR > 0:
    im = im.filter(ImageFilter.GaussianBlur(BLUR))
L = np.asarray(im).astype(np.float32) / 255.0
lo, hi = np.percentile(L, 2), np.percentile(L, 99)
L = np.clip((L - lo) / max(1e-6, hi - lo), 0, 1) ** GAM
L = 0.38 + 0.62 * L
lv = np.digitize(L, CUTS).astype(np.int8)

prev = np.zeros((H, W), dtype=np.uint8)
for i in range(9):
    prev[lv == i] = PREVIEW[i]

# 天空区：取上半部分两侧，避开人物
sky = lv[10:150, 10:200]
edge = ((sky[1:, :] != sky[:-1, :]).mean() + (sky[:, 1:] != sky[:, :-1]).mean()) / 2
print(f"blur={BLUR} gam={GAM}  sky levels={np.bincount(sky.ravel(), minlength=9)}  "
      f"边界像素占比={edge * 100:.1f}%")
Image.fromarray(prev).save("gray8_prev.png")
