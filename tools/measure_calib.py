"""从实拍照片里量 24 条灰带的实际亮度，换算成反射率，和标定表对比。"""
import numpy as np
from PIL import Image

REF = [0.209, 0.241, 0.271, 0.303, 0.343, 0.370, 0.404, 0.425, 0.466, 0.504, 0.541, 0.564,
       0.586, 0.609, 0.626, 0.643, 0.718, 0.740, 0.762, 0.800, 0.834, 0.873, 0.921, 0.952]

a = np.asarray(Image.open(r"C:\gdey_build\shot_calib.jpg").convert("L")).astype(np.float32)
H, W = a.shape
print("photo", W, H)

# 灰带区域：取中部若干行求平均，避免标签行与梳齿行
rows = a[560:640, :]
p = rows.mean(axis=0)

# 纸白基准：取灰带右侧的空白区
paper = np.median(p[1360:1420])
print("paper(px)", round(float(paper), 1))

# 找灰带左右边界（灰带 0 最暗，右侧第 23 条后回到纸白）
th_dark = paper * 0.80
xl = None
for x in range(120, 1300):
    if p[x] < th_dark:
        xl = x
        break
xr = None
for x in range(1400, xl, -1):
    if p[x] < paper * 0.94:
        xr = x
        break
print("band span x", xl, xr, "width", xr - xl + 1)

n = 24
seg = (xr - xl + 1) / n
vals = []
for i in range(n):
    x0 = int(xl + i * seg) + 2
    x1 = int(xl + (i + 1) * seg) - 2
    vals.append(float(np.median(p[x0:x1])))

print("\ni  px   refl(估)  REF表   差")
for i, v in enumerate(vals):
    r = (v / paper) ** 2.2
    print("%2d %5.0f  %.3f   %.3f  %+.3f" % (i, v, r, REF[i], r - REF[i]))

# 相邻档是否能分开（对比度差）
d = np.diff(vals)
print("\n相邻差 px:", " ".join("%+.1f" % x for x in d))
print("最小相邻差", round(float(np.min(np.abs(d))), 1), " 最大", round(float(np.max(np.abs(d))), 1))
print("单调性: 全递增 =", bool(np.all(d > 0)))
