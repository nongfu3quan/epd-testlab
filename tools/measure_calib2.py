"""按真实几何重新量灰带：面板左缘 ~x173，右缘 ~x1761，灰带 x 197..1671，带高 y 560..700。"""
import numpy as np
from PIL import Image

REF = [0.209, 0.241, 0.271, 0.303, 0.343, 0.370, 0.404, 0.425, 0.466, 0.504, 0.541, 0.564,
       0.586, 0.609, 0.626, 0.643, 0.718, 0.740, 0.762, 0.800, 0.834, 0.873, 0.921, 0.952]

a = np.asarray(Image.open(r"C:\gdey_build\shot_calib.jpg").convert("L")).astype(np.float32)

# 纸白基准：灰带上方那条白区（y 355..405），避开网格线与字
white = a[355:405, 250:1600].ravel()
paper = float(np.percentile(white, 90))
print("paper(px, p90) =", round(paper, 1), " 中位", round(float(np.median(white)), 1))

# 用纸白阈值自动找灰带左右边界
rows = a[560:700, :]
p = rows.mean(axis=0)
mask = p < paper * 0.93
xs = np.where(mask)[0]
xs = xs[(xs > 150) & (xs < 1800)]
xl, xr = int(xs.min()), int(xs.max())
print("band span x", xl, xr, "width", xr - xl + 1)

vals = []
step = (xr - xl + 1) / 24.0
for i in range(24):
    x0 = xl + int(i * step) + 8
    x1 = xl + int((i + 1) * step) - 8
    vals.append(float(np.median(p[x0:x1])))

print("\ni   px    refl    REF表   差")
for i, v in enumerate(vals):
    r = (v / paper) ** 2.2
    print("%2d %5.1f  %.3f   %.3f  %+.3f" % (i, v, r, REF[i], r - REF[i]))

d = np.diff(vals)
print("\n相邻差(px):", " ".join("%+.1f" % x for x in d))
print("单调递增 =", bool(np.all(d > 0)), " 最小差", round(float(np.min(np.abs(d))), 1))

print("\n粗采样 profile（每 20 px）:")
for x in range(180, 1700, 20):
    print(x, round(float(p[x]), 0), end="   ")
print()
