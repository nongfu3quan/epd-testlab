# EPD_TestLab —— GDEW075Z08 / UC8179 800×480 三色墨水屏测试台

所有与这块屏有关的测试工程都收在这里。**以后做波形、时序、灰度实验，一律用 `EPD_SPI_Bridge`（纯透传桥），不再新增"参数下发型"固件。**

原因很简单：桥把驱动栈整个搬到 PC，改一个 LUT 字节就是改一行 Python，不用等 95 秒编译、不用烧板子。

> **灰阶不用再摸索了，直接看 §7**：时间调制欠驱动，**二十四档等距**，由浅往深推，一次出图约 66 s。网点/抖动/模拟灰阶全部否决。

---

## 1. 目录

```
EPD_TestLab/
├─ EPD_SPI_Bridge/            ★ 主力：纯透传桥（PC 端发全部命令）
│  ├─ EPD_SPI_Bridge.ino      板子侧：CS/DC/RST/BUSY + SPI 转发，约 250 行
│  └─ pc/
│     ├─ epd_bridge.py        帧协议封装（W / DATA / BUSY / SPI / SCRIPT / HB）
│     ├─ uc8179.py            驱动栈：三色全刷 / 黑白快刷 / 局刷 / LUT / 寄存器
│     ├─ demo.py              自测：跑全屏、局刷、20 MHz、三色四组场景
│     ├─ dbg.py               逐条命令调试（带 BUSY 探针）
│     ├─ photo_gray24.py      ★ 二十四档灰出图（定版，见 §7）
│     ├─ photo_gray24d.py     二十四档 + Bayer 抖动（已否决，留证）
│     ├─ wedge24b.py          二十四档楔形条（TP2 收尾，定版档位）
│     ├─ wedge25.py           二十五档（整数 TP 上限）
│     ├─ wedge32.py           三十二档（探边界，含重样条）
│     ├─ wedge8_v2.py         八档楔形条
│     ├─ wedge_dark.py        TP 深端饱和点实测
│     └─ gray_prev.py         离线出预览 + 斑驳度评估（不接硬件）
├─ EPD_Unified_Test/         参数下发型固件（保留做对照，不再扩展）
│  ├─ EPD_Unified_Test.ino
│  └─ ut_lut_default.h        252 字节默认 LUT（6 组 × 42）
├─ EPD_W21_Speed_Test/       裸命令层测速（单次上电跑完全刷/快刷/6 种局刷）
├─ GxEPD2_FastBW_Test/       GxEPD2 库路径测速（擦旧字再画新字）
└─ archive/                  早期一次性工程：Z08*、PinScan*、sdtest、LightTest、z08host
```

---

## 2. 硬件与接线

| 项 | 值 |
|---|---|
| 主控 | ESP32-S3 N16R8（8 MB PSRAM，Flash 16 MB） |
| 屏 | GDEW075Z08 / UC8179，800×480，黑/白/红 |
| 屏 SPI | CS=10 DC=9 RST=8 BUSY=18 SCK=12 MOSI=11 |
| MISO | 13 悬空 —— **屏没有 SDO，任何读操作都不通** |
| SD | HSPI：CS=21 SCK=47 MOSI=42 MISO=14，25 MHz |
| 串口 | COM5 = CH343，最高稳定 2 Mbps；板载原生 USB（VID 303A）可到 ~1 MB/s |
| FQBN | `esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom14` |

---

## 3. 各工程怎么编译烧写

```powershell
$fqbn = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom14"

# 透传桥
arduino-cli compile --jobs 32 --fqbn $fqbn --build-path C:\gdey_build\bridge  EPD_TestLab\EPD_SPI_Bridge
arduino-cli upload  -p COM5 --fqbn $fqbn --input-dir C:\gdey_build\bridge EPD_TestLab\EPD_SPI_Bridge

# 参数下发固件
arduino-cli compile --jobs 32 --fqbn $fqbn --build-path C:\gdey_build\unified EPD_TestLab\EPD_Unified_Test
arduino-cli upload  -p COM5 --fqbn $fqbn --input-dir C:\gdey_build\unified EPD_TestLab\EPD_Unified_Test
```

`--build-path` 仍在 `C:\gdey_build\`，与源码位置无关，改目录不影响增量编译。

---

## 4. 实测数据（累计，SPI 10 MHz 除注明外）

| 场景 | 固件内 | 纯 PC 透传 @2 Mbps |
|---|---|---|
| 三色全刷 | 25,525 ms（init 150 + write 83 + refresh 25,292） | 26,124 ms（write 676 + refresh 25,295） |
| 黑白快刷 全屏 | **1,701 ms** | 2,361 ms（含串口 715） |
| 黑白快刷 全屏 @20 MHz | 1,663 ms | 2,322 ms（含串口 676） |
| 局部刷新 200×120 | **1,621 ms** | 1,691 ms（含串口 46） |
| GxEPD2 库路径 bw 全屏 | 2,188 ms（write 529 + refresh 1,478） | — |
| GxEPD2 库路径 局刷 200×120 | 1,638 ms | — |
| GxEPD2 bench ×3 | 1,981 / 1,983 / 1,983 ms | — |
| 4 灰（refresh_gray4，库表） | 5,896 ms | — |
| 位权叠堆 gray ×3 | 1,580 ms（约 527 ms/帧） | — |
| 位权叠堆 gray ×8 | 3,920 ms（约 490 ms/帧） | — |
| 运行期改 LUT（改 3 个 RP 字节） | 1,702 → 5,514 ms | — |

透传桥的传输预算：单平面 48 KB / 2 Mbps ≈ 359 ms，两个平面 715 ms；换原生 USB 后约 90 ms，全屏快刷可压到 ~1.75 s。

---

## 5. 机制要点（都是实测踩出来的）

1. **快刷只能走寄存器 LUT。** 顺序：`0x91` → `0x90` 窗口 → `0x10`（旧图，反相）+ `0x13`（新图）→ `0x00=0x3F` → `0x01` PWR → `0x82` VCOM → `0x50=0x10,0x07` → `0x20..0x25` 六组各 42 字节 → `0x04` → `0x90` 窗口 → `0x12` → BUSY → `0x92` → `0x02`。
2. **252 字节 LUT 必须拆成 6 次、每次 42 字节发**给 `0x20..0x25`。一次性发 252 会退化或直接卡死。
3. **`0x00=0x0F` 是 OTP 三色波形**，拿它当"快刷"就是 22.8 s（全屏）/ 38.5 s（局刷）。
4. **运行期改 LUT 确实生效**：改 RP 字节后 1.70 s → 5.51 s。但 `lut off` 在 w21 路径上是空操作 —— 这块屏不存在 2 秒级的 OTP 快刷路径，复原要用 `lutreset`。
5. **BUSY 空闲为高**，屏忙时为低；等待超时按 45 s 设。
6. **屏无 SDO**：`0x40` 温度寄存器读回 `0x00`，读温度这条路不走。
7. 桥固件里的 `SCRIPT` 批量短写 op 有 bug（会卡住 `0x04` 之后的 busy），PC 侧已全部改成逐条 `W`，每条往返 2–3 ms，不必修它。
8. CH343 在 3 Mbps 建链失败，2 Mbps 是上限。
9. 桥固件有 10 s 看门狗：PC 掉线就自动 `0x02` 断电 + 拉 RST，避免屏卡在半刷新。

---

## 6. 快速开始

```powershell
cd EPD_TestLab\EPD_SPI_Bridge\pc
python demo.py COM5 2000000
```

出图直接跑定版脚本：

```powershell
python photo_gray24.py ..\..\..\img\girl.png
```

改波形的标准姿势：

```python
from epd_bridge import Bridge
from uc8179 import Panel, pat_bars, pat_red_on

br = Bridge("COM5", 2_000_000, timeout=120)
p  = Panel(br)
p.set_spi(10)              # 10 / 20 MHz
p.vcom = 0x28              # 0x82
p.pwr[2] = 0x3F            # 0x01 第 3 字节
p.lut[5] = 8               # 直接改第 6 个字节，比如 RP

print(p.bw_fast(pat_bars()))          # 全屏
print(p.bw_fast(pat_bars(), 100, 100, 200, 120))   # 局刷
print(p.full_3c(pat_bars(), pat_red_on()))         # 三色
```

`bw_fast()` 返回分段时间：`win / write / setup / refresh / poweroff / total`，改一次参数就能立刻看到代价。

---

## 7. 灰阶方案：时间调制欠驱动（定版 · 二十四档）

**这是目前唯一在用的灰阶方案，不要再用网点抖动 / 模拟灰阶 / 位权叠堆。**

### 7.1 原理

单相位 LUT，只驱动 (old,new)=(0,1) 这一组，用 `TP`（帧数）控制这一级被推多久。推得越久越黑，所以**每一级 = 下发给同一批像素的驱动帧数不同**。逐级整帧叠加：一级一级往上推（已下墨的像素不会回退），一次性刷完。

### 7.2 LUT 定式

```python
G = [bytes(42) for _ in range(6)]
G[3] = bytes([0x40, TP, 0, 0, 0, 1] + [0] * 36)   # 0x23 = WK 组
```

四个必须遵守的点：

1. **只有第 3 组（`0x23`，WK）真正驱动 (0,1)**，写在别组等于没写。
2. **电压档必须给 `0x40`（VSH1）**；`0x20` 是 VSL（反向，不显示），`0x80` 是 VSH2（这块屏没给它供电压，也不显示）——给错档会误判成"清场不干净"。
3. **其余五组必须全零**，尤其第 0 组；留着旧值会在多遍叠加里把白底推花。
4. 每组仍然 **42 字节**，六组分别写 `0x20..0x25`。

### 7.3 TP → 反射率（实测，相对纸白）

| TP | 150 | 45 | 39 | 30 | 28 | 25 | 22 | 21 | 19 | 17 | 16 | 14 | 12 | 11 | 9 | 8 | 7 | 6 | 5 | 4 | 2 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| R | .209 | .250 | .258 | .316 | .43 | .384 | .49 | .425 | .466 | .541 | .542 | .609 | .643 | .718 | .762 | .800 | .834 | .873 | .921 | .94 | .952 |

几个反直觉的点：

- **深色远未饱和**：TP 28→150 反射率从 0.43 一路掉到 0.17（绝对标度），**TP150 比 TP28 深 2.5 倍**，动态范围 5.9:1。以前只测到 TP40 就以为饱和，是错判。
- **但 TP > 45 基本白花帧数**：150/85/45/40 四条实测只差 1~3%，肉眼分不开。深端最多留两档。
- **帧率提速无效**：`0x30` 从 50 Hz 抬到 200 Hz，耗时严格等比下降（1440→374 ms），但 100 Hz 以上像素完全推不动。时间×电压的乘积是物理下限。黑白快刷固定 50 Hz。

### 7.4 二十四档定版（`photo_gray24.py`）

```
TP : 150  67  37  32  28  26  23  21  19  18  17  16
TP :  15  14  13  12  11  10   9   8   7   6   5   2
R  :.209 .241 .271 .303 .343 .370 .404 .425 .466 .504 .541 .564
R  :.586 .609 .626 .643 .718 .740 .762 .800 .834 .873 .921 .952
```

- 第 25 级 = 纸白，不驱动。
- 边界取相邻档反射率中点，`CUTS = [(R[i]+R[i+1])/2 ...]`。
- 台阶约 0.034；唯一偏大的是 `12→11`（0.075），因为曲线在那有一段平台。
- 单张出图：全刷清场 26.2 s + 二十四遍 40.0 s ≈ **66 s**；只刷灰阶条 35.1 s。

**驱动顺序：由浅往深（`rev=1`，默认）**

先推 TP2（102 ms），逐级加深，最后推 TP150（3102 ms），总耗时完全不变。实拍对比，由浅往深观感更实一点：最深一级最后才压，不用在后续二十几遍扫描里反复受邻近像素侧向场影响。反方向用 `rev=0`。

**出图侧可调参数**（都在 `photo_gray24.py` 里，命令行追加即可）

| 参数 | 默认 | 作用 |
|---|---|---|
| `rev=` | 1 | 1=由浅往深；0=由深往浅 |
| `blur=` | 1.0 | 平滑半径。1.0 保细节；3~4 可把细碎等高线压掉三分之一，代价是睫毛发丝糊 |
| `gam=` | 1.0 | gamma，>1 提亮中间调 |
| `off=` / `hi=` | 0.209 / 1.0 | 反射率映射区间，`off=` 调大可整体压深 |

**档数是怎么顶到 24 的**：

| 尝试 | 结果 |
|---|---|
| 32 档 | 反查后只有 25 个不同 TP，7 组条重样，做不到 |
| 25 档 | 25 个整数 TP 全用上，但 `17/16` 实测几乎同值（0.541/0.542），实际分不清 |
| 24 档 | 合并 17/16，浅端收到 TP2，台阶均分到 0.034 —— **已定版** |

**缓变图必然出现等高线**（实测量化）：24 级平分整段灰度，每级约 8 个灰阶码。平涂图（卡通、贴纸）大片区域落在同一级，边界很少，观感干净；厚涂人像、虚化背景这类全画面缓变的图，相邻像素差 <1%、每 4~5 px 就跨一级，边界像素占比可达 **21.7%**（实测一张 AI 人像，15.1 万条边界），于是满屏细线，像地形图。这是量化本身，不是刷新缺陷——用一张黑→白线性渐变条刷一遍即可验证：屏上 24 条带规整、边界锐利、无白边无双线，只有 `12→11` 那道出现双倍宽度。

能压的不多：`blur=4` 把边界占比降到 13.0%（细节糊），`blur=3` + 12 级降到 7.5%（台阶变硬），相邻两级 4×4 Bayer 抖动（`photo_gray24d.py`，`dith=4`）能彻底消掉台阶但会露出颗粒和底噪。**最终选定：纯 24 档 + `blur=1.0` + 由浅往深，不抖动。**

**浅端的三个硬事实**（都是实拍量出来的）：

- 纯白（不驱动）与 **TP1 肉眼无差异**，TP2 只有一点点灰 → TP1 是废档，最浅一级定 **TP2**。
- `5→4` 那一步本来跳 0.079，改用 `5→2`（0.044）更顺。
- 想再往浅压没有档位：一帧就是 20 ms，减不下去了。

### 7.5 清场

| 方式 | 耗时 | 适用 |
|---|---|---|
| 三色全刷 `full_3c`（黑图 + 黑红图） | 26.2 s | ★ 默认，最干净，满屏深墨也能清透 |
| 直驱"硬白"（TP 拉满推白） | 3.1 s | 浅墨屏够用 |
| 四相位快刷清场 | 2.4 s | 浅墨够用；满屏深墨会留重影，需连刷三遍（7 s） |

### 7.6 做不通（勿重复踩）

模拟灰阶 8/16 级；VSH1/VSH2 回推电压；多帧时间调制里加清场相位；快刷清场对深墨屏；CH343 3 Mbps；KW 模式 / N2OCP（PSR `0xFF` 恒 102 ms 空刷）；"只刷变化像素"（WW/KK 清零后仍 1440 ms）；61/43 字节 LUT 写法（必须 42）；`0x2B` KWOPT；抬帧率；**网点/抖动**（相邻两级 4×4 Bayer 实测能消台阶，但会露出源图底噪与 4 px 颗粒，已否决；全局抖动更差，必然"犬牙纹 + 平块"）。

**另外两条电压路也堵死了**（想给 24 档再加档时会先想到，别浪费时间）：

- **`0x20` 不显示**：VS 字节 bit7-6 = `10` 是 **VSL（反向电压）**，白底上等于不驱动，整条扫下去全白。
- **`0x80` 也不显示**：`11` 对应 VSH2，但这块屏的 VSH2 通道没给电压，TP1~14 全白。
- **VCOM（`0x82`）只能微调**：TP6 固定扫 `0x1C~0x38`，灰度只从 163 挪到 145（约 11%），且 `0x28` 以上全部饱和。够切半个台阶，不够做第二轴。

### 7.7 脚本清单（`EPD_SPI_Bridge/pc/`）

| 脚本 | 用途 |
|---|---|
| `photo_gray24.py` | ★ 二十四档出图（**定版**），支持 `rev=` / `blur=` / `gam=` / `off=` / `hi=` 覆盖 |
| `photo_gray24d.py` | 二十四档 + 相邻两级 4×4 Bayer 抖动（`dith=4/8`），能消台阶但有颗粒，**已否决，留证** |
| `wedge24b.py` | 二十四档楔形条（TP2 收尾，就是定版那套档位） |
| `wedge25.py` | 二十五档条（25 个整数 TP 全用） |
| `wedge32.py` | 三十二档条（探边界，重样条用来确认分辨率上限） |
| `wedge16_v3.py` | 十六档等距条（旧定版） |
| `wedge8_v2.py` | 八档条（TP 150/45/31/22/16/12/8/5） |
| `wedge_dark.py` | 深端饱和点实测 |
| `wedge_white.py` | 最浅端：纸白 vs TP1/2/3/4/5 |
| `wedge_grid.py` | 浅端 TP×VCOM 二维网格 |
| `wedge_vcom.py` / `wedge_w02.py` / `wedge_v80.py` | VCOM 微调、VSL、VSH2 三条电压路探底 |
| `photo_gray16_v2.py` / `photo_gray16.py` | 十六档出图，已被 24 档取代 |
| `photo_gray8.py` / `photo_gray8_v2.py` | 九色调版，旧 |
| `gray_prev.py` | 离线出预览 + 量斑驳度，不接硬件 |
| `photo_bwr.py` | 三色版，极性与判红已修正，**路线已弃用** |

**已知局限**：照片必然"海报化"。每档 3~4% 反射率差，而照片相邻像素差 <1%，大片平滑渐变（天空、皮肤、头发）会碎成等高线；边界越密越显眼，密到每 4~5 px 一条就成了"地形图"感。`blur` 能减少边界条数，但换的是细节；要完全平滑只能抖动——已否决。这是量化上限，不是屏的问题。

---

## 8. 路径变更对照（老脚本若写死路径需改）

| 原路径 | 现路径 |
|---|---|
| `...\EPD_SPI_Bridge\` | `...\EPD_TestLab\EPD_SPI_Bridge\` |
| `...\EPD_Unified_Test\` | `...\EPD_TestLab\EPD_Unified_Test\` |
| `...\EPD_W21_Speed_Test\` | `...\EPD_TestLab\EPD_W21_Speed_Test\` |
| `...\GxEPD2_FastBW_Test\` | `...\EPD_TestLab\GxEPD2_FastBW_Test\` |
| `...\Z08*\  PinScan*\` 等 | `...\EPD_TestLab\archive\` |

产品固件（`GDEY075Z08_Standalone`、`EPD_Remote`、`GDEY042*`）不在本目录，仍在原处，未移动。

---

## 9. 图片页：SD 卡轮播（`GDEY075Z08_Standalone`）

板子脱机跑 7 页轮播，第 7 页 `PAGE_IMG` 从 SD 卡 `/img` 随机或固定出一张转换好的 8 位 BMP，用 §7 那套二十四档灰推上去。源码见 `GDEY075Z08_Standalone/`。

### 9.1 数据流

```
网页上传 → 客户端裁切/灰度 → 8 位 800×480 BMP → /api/put
板子 imgLoad: 读 BMP → 2%/99% 分位拉伸 → REF 中点切成 24 档 → 24 遍单相位 LUT
板子 imgPageShow: 清场(三色全刷 26.2 s) + 24 遍驱动(26.4 s) ≈ 53 s
```

- **拉伸口径**：`lo = 2% 分位`、`hi = 99% 分位`，和 PC 端 `photo_gray24.py` / `match_shot.py` 一字不差。网页预览也用同一套分位算，缩略图 = 上屏效果。
- **切档**：`cuts[i] = (REF[i] + REF[i+1]) / 2`，共 **24 个切点**（第 24 档 = 纸白不驱动）。少算最后一个切点会让 208~213 这批最亮像素少一档，预览与固件就会差 10% 以上——`match_shot.py` 里这个坑已经修过。
- **清场**：`full_3c` 三色 OTP 全刷 26.2 s（不是快刷，快刷清不干净深墨）。
- **只往 (0,1) 驱动**：LUT 第 3 组 `0x23`，电压 `0x40` = VSH1，其余五组全零。

### 9.2 网页（`web75.h` 内置）

- **上传页**：选图后缩略图即按钮，点开全屏裁切器
  - 拖动 = 平移；滚轮 = 以光标为中心缩放；另有 `＋放大 / －缩小 / 铺满 / 整图 / 复位`
  - 画布就是 800×480 取景框，框内即上屏内容；右上角显示相对缩放倍数
  - 确定后重算灰度 + 24 档预览，再「转换并上传全部」
- **`/img` 列表**：每行 `固定` / `删除`，顶部显示「当前：固定 xxx / 随机」
- **状态页**：图片页时 `/api/shot` 返回 **400×240 8 位灰度预览**（1078 B 头 + 96 KB，`row[x] = REF[lv]*255`，2×2 取样），不是空白纸

### 9.3 接口

| 接口 | 说明 |
|---|---|
| `GET /api/img` | `{"n":N,"used":bytes,"fix":"xxx.bmp","items":[{"n","s"}…]}`；**忙时返回 `{"items":null}`**（客户端必须判 items 再取 n） |
| `GET /api/fix?name=xxx.bmp` | 固定某张；`name=0` 或空 = 回随机。固定状态在 RAM，重启恢复随机 |
| `GET /api/del?name=xxx.bmp` | 删除；走 appTask 邮箱里 `SD.remove`，等 6 s，返回「已删除/删除失败/板子忙」 |
| `POST /api/put` | raw body + `X-Name` 头；先整包落 400 KB PSRAM → 校验 → 写 `.part` → `SD.remove` → `SD.rename` |
| `GET /api/page?n=7&img=xxx.bmp` | 调试用强制出指定那张；`img=0` 清掉 |
| `GET /api/shot` | 图片页返回 400×240 灰度预览，其他页是 800×480 1bpp |

### 9.4 实测

| 项 | 数字 |
|---|---|
| 单张上传 | 0.83~0.95 s（顺利）/ 8.09 s（读卡争用） |
| 24 张批量上传 | 20.9 s |
| 图片页出图 | 清场 26.15~26.2 s + 驱动 26.3~26.4 s ≈ **52.9 s**（PC 桥同配方 66 s） |
| 固件预览 | 97,078 B / 400×240 / 8bpp / 25 个灰度级 |
| 与 PC 渲染核对 | 同源 BMP 逐像素**档位差异 0%**、灰度最大差 0 |
| `/img` 容量 | 30 张 ≈ 11 MB（每张 385,078 B） |

### 9.5 做不通 / 别重踩

- **multipart 上传**：WebServer 逐字节解析，50 KB 就断 → 只能 raw body 整包收。
- **收包期间写 SD**：appTask 正在读卡画字形，214 KB 断流 → 必须先落 PSRAM 再一次性落盘。
- **中文构建路径**：链接阶段乱码 → 构建目录必须纯 ASCII（`C:\gdey_build\fw_ascii_build`）。
- **`/api/img` 忙时 202**：推一页占 26~53 s，这期间扫描不出结果，返回 `{"items":null}`。网页已做 8 s × 6 次自动重试；脚本必须判 `items` 是否存在。
- **打开 COM5**：DTR 会复位板子，串口抓日志前先想清楚。
- **纯黑压不下去**：第 0 档（TP150）反射率 0.209，背景最黑只能到 8 位灰度 53；想更黑只能整幅提亮换对比，或干脆上三色全刷——单张成本 26 s，轮播里用不起。

### 9.6 复现

```powershell
$fqbn = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom14"

# 源码目录含中文，先同步到纯 ASCII 副本再编
Copy-Item -Force GDEY075Z08_Standalone\*.ino,GDEY075Z08_Standalone\img75.h,GDEY075Z08_Standalone\web75.h C:\gdey_build\fw_ascii\GDEY075Z08_Standalone\
arduino-cli compile --fqbn $fqbn --build-path C:\gdey_build\fw_ascii_build C:\gdey_build\fw_ascii\GDEY075Z08_Standalone

# 烧 merged.bin（含分区表，16 MB）
esptool.exe --port COM5 --baud 460800 write_flash 0x0 C:\gdey_build\fw_ascii_build\GDEY075Z08_Standalone.ino.merged.bin
```

校验脚本（`tools/`）：

- `make_calib.py` — 生成 800×480 校准卡（四角 L 标 + 24 条灰带 + 梳齿），用来验证几何/档位/位序
- `measure_calib.py` / `measure_calib2.py` — 从实拍里量各档反射率，跟 REF 表对差
- `match_shot.py` — 实拍与卡上 BMP 的 24 档渲染做同相/反相相关，判断是哪张、方向对不对（**注意 24 个切点**）
- `diag_img.py` — 抓 COM5 串口 + 触发图片页，看 `stretch lo..hi` / `load/clear/drive` 分段耗时

