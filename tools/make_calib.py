"""生成 800x480 8 位灰度校准图，用来在屏上分辨：位移 / 镜像 / 反相 / 灰阶塌陷。
故意让 2% 分位 = 0、99% 分位 = 255，使 imgLoad 的拉伸变成恒等映射，
这样每条灰带的入图值就是目标反射率 REF[i]*255。
"""
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
REF = [0.209, 0.241, 0.271, 0.303, 0.343, 0.370, 0.404, 0.425, 0.466, 0.504, 0.541, 0.564,
       0.586, 0.609, 0.626, 0.643, 0.718, 0.740, 0.762, 0.800, 0.834, 0.873, 0.921, 0.952]

img = Image.new("L", (W, H), 255)
d = ImageDraw.Draw(img)

# 黑块：10 行 = 8000 px，占 2.08% > 2%，保证 lo8 = 0
d.rectangle([0, 0, W - 1, 9], fill=0)

# 100 px 网格（中灰 128），先画，后面灰带会盖掉交叉处
for x in range(100, W, 100):
    d.rectangle([x - 1, 0, x + 1, H - 1], fill=128)
for y in range(100, H, 100):
    d.rectangle([0, y - 1, W - 1, y + 1], fill=128)

# 四角 L 标（14 px 粗、90 px 臂），检上下左右裁切与位移
t, a = 14, 90
d.rectangle([0, 0, a - 1, t - 1], fill=0);            d.rectangle([0, 0, t - 1, a - 1], fill=0)
d.rectangle([W - a, 0, W - 1, t - 1], fill=0);        d.rectangle([W - t, 0, W - 1, a - 1], fill=0)
d.rectangle([0, H - t, a - 1, H - 1], fill=0);        d.rectangle([0, H - a, t - 1, H - 1], fill=0)
d.rectangle([W - a, H - t, W - 1, H - 1], fill=0);    d.rectangle([W - t, H - a, W - 1, H - 1], fill=0)

# 四边 3 px 细线：看边缘有没有被吃掉 / 整体偏移
d.rectangle([0, 0, 2, H - 1], fill=0)
d.rectangle([W - 3, 0, W - 1, H - 1], fill=0)
d.rectangle([0, H - 3, W - 1, H - 1], fill=0)

# 24 条灰带：x 12..779，y 150..279，每条 32 px 宽
x0, bw, by0, by1 = 12, 32, 150, 279
for i, r in enumerate(REF):
    v = int(round(r * 255))
    d.rectangle([x0 + i * bw, by0, x0 + i * bw + bw - 1, by1], fill=v)

f14 = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 14)
f40 = ImageFont.truetype("C:/Windows/Fonts/arialbd.ttf", 40)
f44 = ImageFont.truetype("C:/Windows/Fonts/arialbd.ttf", 44)

for i in range(24):
    s = str(i)
    tw = d.textlength(s, font=f14)
    d.text((x0 + i * bw + bw / 2 - tw / 2, 284), s, fill=0, font=f14)

# 4 px 梳齿：bit 序若反了，齿会整体错 4 px
for x in range(x0, 784, 8):
    d.rectangle([x, 330, x + 3, 371], fill=0)

# 方向 / 镜像字
d.text((300, 40), "TOP", fill=0, font=f44)
d.text((295, 415), "BOTTOM", fill=0, font=f40)

img.save(r"C:\gdey_build\sd_img\00_calib.bmp")
img.save(r"C:\gdey_build\calib_prev.png")

with open(r"C:\gdey_build\sd_img\00_calib.bmp", "rb") as f:
    h = f.read(64)
import struct
off, = struct.unpack("<I", h[10:14])
bpp, = struct.unpack("<H", h[28:30])
comp, = struct.unpack("<I", h[30:34])
hgt, = struct.unpack("<i", h[22:26])
import os
print("size", os.path.getsize(r"C:\gdey_build\sd_img\00_calib.bmp"),
      "off", off, "bpp", bpp, "comp", comp, "h", hgt)
