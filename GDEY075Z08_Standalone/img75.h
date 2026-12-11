// img75.h — SD 图片页：从 /img 里随机取一张 800x480 BMP，用定版 24 档（定 TP 标定）
// 单相位 LUT 把它推上屏。刷新顺序和 PC 端 photo_gray24.py 完全一致：
//   三色 OTP 全刷清场 ~26 s（同时清残影）→ 由浅往深 24 遍（TP 2 … 150）
// 每一轮轮播只出一张，且不会和上一轮重复。
//
// SD 卡目录约定：/img/xxx.bmp，800x480，8 位灰度或 24 位真彩（PC 端 make_sdimg.py 负责转换）
#pragma once
#include <SD.h>
#include "gfx75.h"
#include "panel75.h"
#include "imgcodec.h"

#define IMG_DIR "/img"
#define IMG_W SCR_W
#define IMG_H SCR_H

// 定版 24 档：第 i 级（i=0 最深 … i=23 最浅）对应的 TP，与 PC 表一字不差
static const uint8_t IMG_TP[24] = {150, 67, 37, 32, 28, 26, 23, 21, 19, 18, 17, 16,
                                   15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 2};
// 各级实测反射率；第 24 级 = 纸白（不驱动）
static const float IMG_REF[25] = {0.209f, 0.241f, 0.271f, 0.303f, 0.343f, 0.370f, 0.404f, 0.425f,
                                  0.466f, 0.504f, 0.541f, 0.564f, 0.586f, 0.609f, 0.626f, 0.643f,
                                  0.718f, 0.740f, 0.762f, 0.800f, 0.834f, 0.873f, 0.921f, 0.952f,
                                  1.000f};

static uint8_t* gImgLv  = nullptr;   // 384000 字节：每像素的级号 0..24
static uint8_t* gImgAcc = nullptr;   // 48000 字节：已下墨位图（new 平面用）
static uint8_t* gImgNew = nullptr;   // 48000 字节：本遍 new 平面
static String   gImgLast;            // 上一轮出过哪张，避免连着重复
// 固定哪张是配置项（cfg.imgFix，落盘），这里不再存一份内存副本：
// 原来 gImgForce 和它说的是同一件事，重启后内存那份就丢，网页还显示“已固定”。

// ---------------------------------------------------------------- 内存
static bool imgAlloc()
{
  if (gImgLv) return true;
  gImgLv  = (uint8_t*)heap_caps_malloc((size_t)IMG_W * IMG_H, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  gImgAcc = (uint8_t*)heap_caps_malloc(PLANE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  gImgNew = (uint8_t*)heap_caps_malloc(PLANE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!gImgLv || !gImgAcc || !gImgNew) {
    Serial.printf("img: psram alloc FAIL (lv=%p acc=%p new=%p)\n", gImgLv, gImgAcc, gImgNew);
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- 挑图
// 读卡偶发失败（读字形时被打断、目录没枚举出来）时重挂一次 SD，别直接出提示页
static void imgRemount()
{
  Serial.println("img: SD remount");
  SD.end();
  delay(120);
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  sdOk = SD.begin(SD_CS, sdSPI, SD_FREQ);
  Serial.printf("img: remount %s\n", sdOk ? "ok" : "FAIL");
}

static bool imgIsBmp(const String& n)
{
  if (n.length() < 4) return false;
  String t = n.substring(n.length() - 4);
  t.toLowerCase();
  return t == ".bmp";
}

static String imgBaseName(const String& p)
{
  int s = p.lastIndexOf('/');
  return (s < 0) ? p : p.substring(s + 1);
}

// dir 里可用的 bmp 数量
static int imgCount()
{
  File d = SD.open(IMG_DIR);
  if (!d) return 0;
  int n = 0;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (!f.isDirectory() && imgIsBmp(imgBaseName(f.name()))) n++;
    f.close();
  }
  d.close();
  return n;
}

// 第 idx 个 bmp 的文件名（不含目录）
static String imgNth(int idx)
{
  File d = SD.open(IMG_DIR);
  if (!d) return String();
  String out;
  int i = 0;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String nm = imgBaseName(f.name());
    bool ok = !f.isDirectory() && imgIsBmp(nm);
    f.close();
    if (!ok) continue;
    if (i == idx) { out = nm; break; }
    i++;
  }
  d.close();
  return out;
}

// 每轮随机抽一张；抽到和上轮同名就换下一个
static String imgPick()
{
  int n = imgCount();
  if (n <= 0) return String();
  int idx = (int)(esp_random() % (uint32_t)n);
  String nm = imgNth(idx);
  if (nm.length() && nm == gImgLast && n > 1) {
    nm = imgNth((idx + 1) % n);
  }
  gImgLast = nm;
  return nm;
}

// ---------------------------------------------------------------- 读图 + 量化
// 只认 800x480 未压缩 BMP（8 位灰度调色板 / 24 位真彩），行序上下都认
static bool imgLoad(const String& path)
{
  File f = SD.open(path, FILE_READ);
  if (!f) { Serial.printf("img: open fail %s\n", path.c_str()); return false; }

  uint8_t hdr[54];
  if (f.read(hdr, 54) != 54) { f.close(); return false; }
  BmpInfo bi = bmpParse(hdr);
  if (!bi.ok || bi.w != IMG_W || (bi.h != IMG_H && bi.h != -IMG_H)) {
    Serial.printf("img: unsupported %ldx%ld bpp=%u comp=%lu (need 800x480 8/24bit)\n",
                  (long)bi.w, (long)bi.h, (unsigned)bi.bpp, (unsigned long)bi.comp);
    f.close();
    return false;
  }
  const int32_t h = bi.h;
  const uint16_t bpp = bi.bpp;
  const uint32_t rowB = bi.rowB, pad = bi.pad;
  f.seek(bi.off);

  uint32_t hist[256] = {0};
  for (int i = 0; i < IMG_H; i++) {
    int dy = (h > 0) ? (IMG_H - 1 - i) : i;   // 正高度 = 底行在前
    uint8_t* out = gImgLv + (size_t)dy * IMG_W;
    if (bpp == 8) {
      if (f.read(out, rowB) != (int)rowB) { f.close(); return false; }
    } else {
      static uint8_t tri[IMG_W * 3];
      if (f.read(tri, rowB) != (int)rowB) { f.close(); return false; }
      for (int x = 0; x < IMG_W; x++)
        out[x] = bmpLuma(tri[x * 3], tri[x * 3 + 1], tri[x * 3 + 2]);
    }
    if (pad) f.seek(f.position() + pad);
    for (int x = 0; x < IMG_W; x++) hist[out[x]]++;
  }
  f.close();

  // 和 PC 端（match_shot.py / 老推图脚本）一字不差：2% 分位当黑点、99% 分位当白点，双端拉伸
  uint8_t map[256];
  bmpLevelLut(hist, (uint32_t)IMG_W * IMG_H, IMG_REF, map);

  uint32_t nz[25] = {0};
  for (size_t i = 0; i < (size_t)IMG_W * IMG_H; i++) gImgLv[i] = map[gImgLv[i]];
  for (size_t i = 0; i < (size_t)IMG_W * IMG_H; i++) nz[gImgLv[i]]++;
  Serial.printf("img: lv hist");
  for (int i = 0; i < 25; i++) Serial.printf(" %lu", (unsigned long)nz[i]);
  Serial.println();
  return true;
}

// ---------------------------------------------------------------- 推一遍
// 单相位 LUT：只有 0x23(WK) 组的 (0,1) 真正驱动，电压 0x40 = VSH1，TP = 本遍帧数
static void imgPass(uint8_t tp, const uint8_t* oldP, const uint8_t* newP)
{
  static uint8_t lut[252];
  memset(lut, 0, sizeof(lut));
  size_t o = (size_t)3 * 42;            // 第 3 组 = 0x23 WK
  lut[o + 0] = 0x40;
  lut[o + 1] = tp;
  lut[o + 5] = 1;
  epd.setBwFrames(1);
  epd.setBwFramesWhite(1);
  epd.setCustomBwLut(lut, 0x07, 0x07, 0x3F, 0x3F, 0x28);
  epd.refresh_kw(0x3F, 0x10, -1, 0, -1, false, oldP, newP);
  epd.clearCustomLut();
}

// ---------------------------------------------------------------- 整页
// 返回 true 表示已经出了一张图；false 表示卡上没图（调用方自己画提示页）
bool imgPageShow()
{
  if (!imgAlloc()) return false;
  String nm;
  bool forced = false;
  if (cfg.imgFix[0]) {
    String f = String(cfg.imgFix);
    if (SD.exists(String(IMG_DIR) + "/" + f)) { nm = f; forced = true; }
    else { Serial.printf("img: fix %s 不存在，回退随机\n", cfg.imgFix); cfg.imgFix[0] = 0; }
  }
  if (!nm.length()) nm = imgPick();
  if (!nm.length()) {
    Serial.println("img: /img 里没有 bmp");
    for (int t = 0; t < 2 && !nm.length(); t++) {    // 目录枚举失败最常见，重挂一次再数
      imgRemount();
      delay(250);
      nm = imgPick();
    }
    if (!nm.length()) { Serial.println("img: 重挂后仍然没有 bmp"); return false; }
  }

  String path = String(IMG_DIR) + "/" + nm;
  uint32_t t0 = millis();
  if (!imgLoad(path)) {
    // 偶发失败（读卡被打断 / 目录没枚举出来）时重试，别一失败就出"没有图片"的提示页。
    // 网页点了“就要这一张”时必须死磕这张：以前第 2 次重试会改随机，
    // 于是人点了 A，屏上出来 B，还以为是点播没生效。
    bool ok = false;
    for (int t = 0; t < 3 && !ok; t++) {
      Serial.printf("img: load fail %s (try %d)\n", path.c_str(), t + 1);
      if (t == 0) { delay(250); }
      else { imgRemount(); delay(250); }
      String n2 = (forced || t == 0) ? nm : imgPick();
      if (!n2.length()) continue;
      nm = n2;
      path = String(IMG_DIR) + "/" + nm;
      ok = imgLoad(path);
    }
    if (!ok) { Serial.println("img: 三次都没读成，出提示页"); return false; }
  }
  gImgLast = nm;                          // 屏上就是这张：网页的 cur / 随机去重都靠它
  uint32_t tLoad = millis() - t0;
  beat();

  // 全刷清场：三色 OTP 波形 ~26 s，把上一张的深墨彻底擦掉
  canvasClear(CW);
  panelShowColor();
  beat();
  uint32_t tClear = millis() - t0 - tLoad;

  // 由浅往深：第 23 级（TP2）先推，最后第 0 级（TP150）
  memset(gImgAcc, 0, PLANE_BYTES);
  uint32_t tDrive0 = millis();
  for (int k = 23; k >= 0; k--) {
    uint8_t tp = IMG_TP[k];
    for (int y = 0; y < IMG_H; y++) {
      const uint8_t* lrow = gImgLv + (size_t)y * IMG_W;
      const uint8_t* arow = gImgAcc + (size_t)y * ROW_B;
      uint8_t* nrow = gImgNew + (size_t)y * ROW_B;
      for (int xb = 0; xb < ROW_B; xb++) {
        const uint8_t* p = lrow + xb * 8;
        uint8_t m = 0;
        if (p[0] == k) m |= 0x80;
        if (p[1] == k) m |= 0x40;
        if (p[2] == k) m |= 0x20;
        if (p[3] == k) m |= 0x10;
        if (p[4] == k) m |= 0x08;
        if (p[5] == k) m |= 0x04;
        if (p[6] == k) m |= 0x02;
        if (p[7] == k) m |= 0x01;
        nrow[xb] = (uint8_t)(arow[xb] | m);
      }
    }
    imgPass(tp, gImgAcc, gImgNew);
    memcpy(gImgAcc, gImgNew, PLANE_BYTES);
    beat();
  }
  uint32_t tDrive = millis() - tDrive0;

  Serial.printf("img: %s load=%lums clear=%lums drive=%lums total=%lums\n",
                nm.c_str(), (unsigned long)tLoad, (unsigned long)tClear,
                (unsigned long)tDrive, (unsigned long)(millis() - t0));
  return true;
}

// 卡上没图时的兜底页（普通黑白页，走原来的 bw 刷新）
void imgFallbackPage()
{
  canvasClear(CW);
  drawText(400, 190, "SD /img  no BMP", F30, CB, 1);
  drawText(400, 250, "800x480  8/24bit", F22, CB, 1);
  panelShowBW();
}
