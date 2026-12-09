"""拿屏上那张实拍去和 /img 里 24 张 BMP 的 24 档渲染做匹配，判断是哪张、方向对不对、有没有反相。"""
import glob, os
import numpy as np
from PIL import Image

REF = np.array([0.209, 0.241, 0.271, 0.303, 0.343, 0.370, 0.404, 0.425, 0.466, 0.504, 0.541, 0.564,
                0.586, 0.609, 0.626, 0.643, 0.718, 0.740, 0.762, 0.800, 0.834, 0.873, 0.921, 0.952, 1.0])
CUTS = np.array([(REF[i] + REF[i + 1]) / 2 for i in range(24)])  # 24 个切点，第 24 档=纸白


def stretch24(a):
    """和固件完全一致：2%/99% 分位拉伸 -> 按 REF 中点归 24 级 -> 用 REF 还原成灰度"""
    a = a.astype(np.float32)
    h = np.bincount(a.astype(np.int32).ravel(), minlength=256)
    tot = a.size
    c2, c99 = tot * 2 // 100, tot * 99 // 100
    c = 0; lo = 0; hi = 255; got = False
    for v in range(256):
        c += h[v]
        if not got and c >= c2:
            lo = v; got = True
        if c >= c99:
            hi = v; break
    if hi <= lo:
        lo, hi = 0, 255
    L = np.clip((a - lo) / max(1, (hi - lo)), 0, 1)
    lv = np.zeros(L.shape, np.int32)
    for i, ct in enumerate(CUTS):
        lv = np.where(L >= ct, i + 1, lv)
    return (REF[lv] * 255).astype(np.uint8), lo, hi


# ---- 照片里找出屏的有效区（最暗的那块大字矩形） ----
ph = Image.open(r"C:\gdey_build\shot_img.jpg").convert("L")
A = np.asarray(ph).astype(np.float32)
dark = A < 120
rows = np.where(dark.sum(1) > 400)[0]
cols = np.where(dark.sum(0) > 300)[0]
y0, y1 = rows.min(), rows.max()
x0, x1 = cols.min(), cols.max()
print("photo", ph.size, "dark box", x0, y0, x1, y1, "ratio", round((x1 - x0) / (y1 - y0), 3))
crop = ph.crop((x0, y0, x1 + 1, y1 + 1)).resize((200, 120))

P = np.asarray(crop).astype(np.float32)


def corr(a, b):
    a = a - a.mean(); b = b - b.mean()
    d = (np.sqrt((a * a).sum()) * np.sqrt((b * b).sum()))
    return float((a * b).sum() / d) if d else 0.0


res = []
for f in sorted(glob.glob(r"C:\gdey_build\sd_img\*.bmp")):
    g = np.asarray(Image.open(f).convert("L"))
    r, lo, hi = stretch24(g)
    R = np.asarray(Image.fromarray(r).resize((200, 120)).convert("L")).astype(np.float32)
    c1 = corr(P, R)
    c2_ = corr(P, 255 - R)
    res.append((max(c1, c2_), "inv" if c2_ > c1 else "same", os.path.basename(f), c1, c2_, lo, hi))

res.sort(reverse=True)
print("\n最像的 6 张（same=同相，inv=反相）")
for sc, pol, nm, c1, c2_, lo, hi in res[:6]:
    print("  %-22s %s  corr=%+.3f (同相%+.3f/反相%+.3f)  stretch %d..%d" % (nm, pol, sc, c1, c2_, lo, hi))
