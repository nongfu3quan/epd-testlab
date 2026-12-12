// BMP 读写的公共件。
// 以前同一套东西抄了三遍：img75.h 的出图（解析 + 2%/99% 分位 + 24 档分档）、
// web75.h 的缩略图（解析 + 分位 + 分档 + 写头）、web75.h 的预览（写头）。
// 三份口径一旦不同步，网页看到的缩略图就跟屏上不一样，而且是悄悄不一样。
// 现在只留这一份：解析一次、分档一次、写头一次。
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

struct BmpInfo {
  bool     ok   = false;
  uint32_t off  = 0;      // 像素起点
  int32_t  w    = 0;
  int32_t  h    = 0;      // 正数 = 底行在前
  uint16_t bpp  = 0;
  uint32_t comp = 0;
  uint32_t rowB = 0;      // 一行像素字节数（不含 padding）
  uint32_t pad  = 0;      // 行尾 padding
};

// 只解析前 54 字节的文件头，合法性交给调用方（它才知道要 800x480 还是别的尺寸）
static BmpInfo bmpParse(const uint8_t* h)
{
  BmpInfo b;
  if (h[0] != 'B' || h[1] != 'M') return b;
  b.off  = (uint32_t)h[10] | ((uint32_t)h[11] << 8) | ((uint32_t)h[12] << 16) | ((uint32_t)h[13] << 24);
  b.w    = (int32_t)((uint32_t)h[18] | ((uint32_t)h[19] << 8) | ((uint32_t)h[20] << 16) | ((uint32_t)h[21] << 24));
  b.h    = (int32_t)((uint32_t)h[22] | ((uint32_t)h[23] << 8) | ((uint32_t)h[24] << 16) | ((uint32_t)h[25] << 24));
  b.bpp  = (uint16_t)(h[28] | (h[29] << 8));
  b.comp = (uint32_t)h[30];
  if (b.w <= 0 || b.h == 0 || b.comp != 0 || (b.bpp != 8 && b.bpp != 24)) return b;
  b.rowB = (uint32_t)b.w * (b.bpp / 8);
  b.pad  = (4 - (b.rowB & 3)) & 3;
  b.ok   = true;
  return b;
}

// 8 位调色板 / 24 位真彩 → 灰度（PC 端口径：0.11B + 0.59G + 0.30R，整数近似 11/59/30）
static inline uint8_t bmpLuma(uint8_t b, uint8_t g, uint8_t r)
{
  return (uint8_t)(((uint32_t)r * 30 + (uint32_t)g * 59 + (uint32_t)b * 11) / 100);
}

// 直方图 → (nlv+1) 级映射表：2% 分位当黑、99% 分位当白，双端拉伸后按 ref 的 nlv 个中点分档。
// 表里值是 0..nlv（nlv = 纸白，不驱动），和 PC 端 photo_gray20.py 一字不差。
// shadow > 1 时只压暗部（L<0.5 段加 gamma），中点和高光不动——PC 端同名参数同一公式。
static void bmpLevelLut(const uint32_t* hist, uint32_t total, const float* ref, int nlv,
                        float shadow, uint8_t* out256)
{
  uint8_t lo8 = 0, hi8 = 255;
  if (total) {
    uint32_t c2 = total * 2 / 100, c99 = total * 99 / 100, acc = 0;
    bool gotLo = false;
    for (int v = 0; v < 256; v++) {
      acc += hist[v];
      if (!gotLo && acc >= c2) { lo8 = (uint8_t)v; gotLo = true; }
      if (acc >= c99) { hi8 = (uint8_t)v; break; }
    }
    if (hi8 <= lo8) { lo8 = 0; hi8 = 255; }
  }
  float cuts[32];
  for (int i = 0; i < nlv; i++) cuts[i] = (ref[i] + ref[i + 1]) * 0.5f;
  for (int v = 0; v < 256; v++) {
    float L = ((float)v - (float)lo8) / (float)(hi8 - lo8);
    if (L < 0) L = 0;
    if (L > 1) L = 1;
    if (shadow > 1.0f && L < 0.5f) L = 0.5f * powf(L / 0.5f, shadow);
    int lvl = 0;
    for (int i = 0; i < nlv; i++) if (L >= cuts[i]) lvl = i + 1;
    out256[v] = (uint8_t)lvl;
  }
}

// 写 BMP 头（含 256 阶灰调色板），共 BMP_HDR 字节；像素区由调用方跟在后面填
#define BMP_HDR 1078
static void bmpHeader(uint8_t* b, uint32_t w, uint32_t h, uint32_t pixBytes)
{
  memset(b, 0, BMP_HDR);
  const uint32_t fsz = BMP_HDR + pixBytes;
  b[0] = 'B'; b[1] = 'M';
  b[2] = fsz & 0xFF; b[3] = (fsz >> 8) & 0xFF; b[4] = (fsz >> 16) & 0xFF; b[5] = (fsz >> 24) & 0xFF;
  b[10] = BMP_HDR & 0xFF; b[11] = (BMP_HDR >> 8) & 0xFF;      // 数据偏移（1078 已够小，高字节为 0）
  b[14] = 40;                                                  // BITMAPINFOHEADER
  b[18] = w & 0xFF; b[19] = (w >> 8) & 0xFF; b[20] = (w >> 16) & 0xFF; b[21] = (w >> 24) & 0xFF;
  b[22] = h & 0xFF; b[23] = (h >> 8) & 0xFF; b[24] = (h >> 16) & 0xFF; b[25] = (h >> 24) & 0xFF;
  b[26] = 1;                                                   // planes
  b[28] = 8;                                                   // 8bpp
  b[34] = pixBytes & 0xFF; b[35] = (pixBytes >> 8) & 0xFF;
  b[36] = (pixBytes >> 16) & 0xFF; b[37] = (pixBytes >> 24) & 0xFF;
  b[38] = 0x13; b[39] = 0x0B;                                  // 2835 px/m
  b[42] = 0x13; b[43] = 0x0B;
  b[46] = 0; b[47] = 1;                                        // 256 色调色板
  for (int i = 0; i < 256; i++) {
    b[54 + i * 4]     = (uint8_t)i;
    b[55 + i * 4]     = (uint8_t)i;
    b[56 + i * 4]     = (uint8_t)i;
    b[57 + i * 4]     = 0;
  }
}
