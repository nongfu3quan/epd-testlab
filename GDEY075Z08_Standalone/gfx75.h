// Raster + text for the 800x480 tri-colour panel. Two 48 KB bit planes only:
// glyphs and icons live in PROGMEM and are punched straight into the frame.
#pragma once
#include <math.h>
#include <Arduino.h>
#include <esp_heap_caps.h>


#include "icons75.h"
#include "ft75.h"

// Glyph bitmaps live on the SD card (/fonts/all.bin); everything else (codepoint
// indexes, advances, offsets) stays in flash. Defined in sd75.h.


static const int SCR_W = 800, SCR_H = 480;
static const int ROW_B = SCR_W / 8;              // 100 bytes per row

static const size_t PLANE_BYTES = (size_t)ROW_B * SCR_H;   // 48000

// 两块平面原来放静态 .bss，占掉内部 DRAM 96 KB —— 结果 mbedtls 握手只剩 56 KB，
// 直接报 "SSL - Memory allocation failed"，所有联网取数全挂。改放 PSRAM，
// 内部 RAM 空出约 96 KB，TLS/HTTP 恢复正常。PSRAM 读写速度对 1bpp 打点完全够。
static uint8_t* planeBW = nullptr;
static uint8_t* planeRD = nullptr;

static bool allocPlanes()
{
  if (planeBW && planeRD) return true;
  if (!planeBW) planeBW = (uint8_t*)heap_caps_malloc(PLANE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!planeRD) planeRD = (uint8_t*)heap_caps_malloc(PLANE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!planeBW || !planeRD) { Serial.println("plane alloc FAIL"); return false; }
  memset(planeBW, 0xFF, PLANE_BYTES);
  memset(planeRD, 0xFF, PLANE_BYTES);
  return true;
}

// 预渲染用的第二块 BW 平面。48 KB 放静态会把内部 DRAM 吃光（appTask 的 40 KB 栈就开不出来），
// 所以放 PSRAM，用完即弃也不回收。
static uint8_t* planeAlt = nullptr;
static uint8_t* gPlane = nullptr;          // 当前绘制目标（默认就是屏幕上那块）

static bool allocAltPlane()
{
  if (planeAlt) return true;
  planeAlt = (uint8_t*)heap_caps_malloc(PLANE_BYTES, MALLOC_CAP_SPIRAM);
  if (!planeAlt) return false;
  memset(planeAlt, 0xFF, PLANE_BYTES);
  return true;
}

enum { CB = 0, CW = 1, CR = 2, CG = 3 };   // black, paper, red, 50% dither grey

// Whole-canvas vertical shift. The page header draws with -gDy compensation, so
// its text stays where it was while every page body moves up to use the space.
int gDy = -16;

inline void canvasClear(int c)
{
  memset(gPlane, (c == CW) ? 0xFF : 0x00, PLANE_BYTES);
  if (gPlane == planeBW) memset(planeRD, 0xFF, PLANE_BYTES);   // inverted on write -> no red
}

static inline void setPx(int x, int y, int c)
{
  y += gDy;
  if ((unsigned)x >= (unsigned)SCR_W || (unsigned)y >= (unsigned)SCR_H) return;
  size_t i = (size_t)y * ROW_B + (x >> 3);
  uint8_t m = 0x80 >> (x & 7);
  uint8_t* pb = gPlane;
  const bool onScreen = (pb == planeBW);        // 红色平面只跟屏幕那块同步
  if (c == CB)       { pb[i] &= ~m; if (onScreen) planeRD[i] &= ~m; }
  else if (c == CW)  { pb[i] |=  m; if (onScreen) planeRD[i] &= ~m; }
  else if (c == CG)  { pb[i] &= ~m; }   // PC threshold (th=195) printed grey as solid ink
  else               { pb[i] &= ~m; if (onScreen) planeRD[i] |=  m; }
}

void fillRect(int x, int y, int w, int h, int c)
{
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) setPx(x + i, y + j, c);
}

void hLine(int x0, int x1, int y, int c, int t = 1)
{
  for (int k = 0; k < t; k++)
    for (int x = x0; x <= x1; x++) setPx(x, y + k, c);
}

void vLine(int x, int y0, int y1, int c, int t = 1)
{
  for (int k = 0; k < t; k++)
    for (int y = y0; y <= y1; y++) setPx(x + k, y, c);
}

void lineSeg(int x0, int y0, int x1, int y1, int c, int t = 1)
{
  int dx = abs(x1 - x0), dy = -abs(y1 - y0);
  int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
  for (;;) {
    if (t <= 1) setPx(x0, y0, c);
    else fillRect(x0 - t / 2, y0 - t / 2, t, t, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
    if (x0 < -50 || x0 > SCR_W + 50) break;
  }
}


// Ring (annulus): used for the big weather degree mark, whose font glyph is
// only a tiny dot at any size.
void ring(int cx, int cy, int ro, int ri, int c)
{
  int ro2 = ro * ro, ri2 = ri * ri;
  for (int y = -ro; y <= ro; y++)
    for (int x = -ro; x <= ro; x++) {
      int d = x * x + y * y;
      if (d <= ro2 && d >= ri2) setPx(cx + x, cy + y, c);
    }
}


// Icons are baked at two sizes; cx/cy is the centre like Image.paste.
void pasteIcon(const char* name, int cx, int cy, int size)
{
  const bool big = (size > 100);
  const char* const* names = big ? icons226_name : icons66_name;
  const uint16_t n = big ? icons226_n : icons66_n;
  const uint8_t* bm = big ? icons226_bm : icons66_bm;
  int px = big ? icons226_px : icons66_px;
  int stride = big ? icons226_stride : icons66_stride;
  int hit = -1;
  for (uint16_t i = 0; i < n; i++) if (!strcmp(names[i], name)) { hit = (int)i; break; }
  if (hit < 0) return;
  const uint8_t* g = bm + (size_t)hit * stride * px;
  int x0 = cx - px / 2, y0 = cy - px / 2;
  for (int r = 0; r < px; r++)
    for (int cbyte = 0; cbyte < stride; cbyte++) {
      uint8_t v = pgm_read_byte(g + r * stride + cbyte);
      if (!v) continue;
      for (int bit = 0; bit < 8; bit++)
        if (v & (0x80 >> bit)) {
          int xx = cbyte * 8 + bit;
          if (xx < px) setPx(x0 + xx, y0 + r, CB);
        }
    }
}

// --------------------------------------------------------------------------


// ---------------------------------------------------------------- text (FreeType)
// 字号只保留 8 档：14 / 16 / 20 / 22 / 30 / 48 / 122 / 232，正文用思源黑体（SD 卡上 Regular+Bold 两份）。
// 名字就是真实字号 + B(bold) / G(grey)：以前有 38 个名字却只有 15 组参数，
// 而且名不符实（F24B 其实是 22 px、F56 其实是 48 px、N160 其实是 122 px），排版时很容易选错。
struct Fnt { uint8_t px; uint8_t bold; uint8_t grey; };

static const Fnt F14   = {14, 0, 0};
static const Fnt F16   = {16, 0, 0};
static const Fnt F16G  = {16, 0, 1};
static const Fnt F20   = {20, 0, 0};
static const Fnt F20G  = {20, 0, 1};
static const Fnt F22   = {22, 0, 0};
static const Fnt F22G  = {22, 0, 1};
static const Fnt F22B  = {22, 1, 0};
static const Fnt F22BG = {22, 1, 1};
static const Fnt F30   = {30, 0, 0};
static const Fnt F30G  = {30, 0, 1};
static const Fnt F30B  = {30, 1, 0};
static const Fnt F48   = {48, 0, 0};
static const Fnt F48G  = {48, 0, 1};
static const Fnt F48B  = {48, 1, 0};
static const Fnt N122B = {122, 1, 0};
static const Fnt N232B = {232, 1, 0};

static uint32_t cpDecode(const char*& p)
{
  uint8_t c = (uint8_t)*p++;
  if (!c) return 0;
  if (c < 0x80) return c;
  // continuation bytes must exist and be 10xxxxxx; a byte-truncated string must
  // not send us walking past the NUL
  if ((c & 0xE0) == 0xC0) {
    uint8_t c1 = (uint8_t)*p;
    if ((c1 & 0xC0) != 0x80) return 0;
    p++;
    return ((uint32_t)(c & 0x1F) << 6) | (c1 & 0x3F);
  }
  if ((c & 0xF0) == 0xE0) {
    uint8_t c1 = (uint8_t)*p, c2 = (uint8_t)p[1];
    if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return 0;
    p += 2;
    return ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(c1 & 0x3F) << 6) | (c2 & 0x3F);
  }
  if ((c & 0xF8) == 0xF0) {
    uint8_t c1 = (uint8_t)*p, c2 = (uint8_t)p[1], c3 = (uint8_t)p[2];
    if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return 0;
    p += 3;
    return ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(c1 & 0x3F) << 12) |
           ((uint32_t)(c2 & 0x3F) << 6) | (c3 & 0x3F);
  }
  return 0;                                   // stray continuation byte
}

// snprintf cuts on a byte boundary, which can leave half a Chinese character at
// the end. Trim the tail back to the last complete UTF-8 sequence.
static inline void utf8FixTail(char* s)
{
  size_t n = strlen(s);
  while (n > 0 && ((uint8_t)s[n - 1] & 0xC0) == 0x80) n--;
  if (n == 0) return;
  uint8_t c = (uint8_t)s[n - 1];
  int need = 1;
  if ((c & 0xE0) == 0xC0) need = 2;
  else if ((c & 0xF0) == 0xE0) need = 3;
  else if ((c & 0xF8) == 0xF0) need = 4;
  int have = 1;
  for (const char* p = s + n; *p && have < need; p++) have++;
  if (have < need) s[n - 1] = 0;
}

static inline void copyUtf8(char* dst, size_t n, const char* src)
{
  snprintf(dst, n, "%s", src);
  utf8FixTail(dst);
}


bool textAllGlyphs(const char* s, const Fnt& f)
{
  const char* p = s;
  for (;;) {
    uint32_t cp = cpDecode(p);
    if (!cp) break;
    if (cp <= 0x20) continue;
    if (!ftHasGlyph(cp)) return false;
  }
  return true;
}

int textWidth(const char* s, const Fnt& f) { return ftTextWidth(s, f.px, f.bold != 0); }

// y 是文字框顶（与原位图字同一约定）：基线 = 框顶 + 3 + capTop
// 返回值只有 align!=0 时才是宽度（非 0 才有意义），调用方要宽度请直接 textWidth
int drawText(int x, int y, const char* s, const Fnt& f, int color, int align = 0)
{
  int w = 0;
  if (align) {                                   // 只有要居中/右对齐才需要先量一遍
    w = ftTextWidth(s, f.px, f.bold != 0);
    if (align == 1) x -= w / 2;
    else x -= w;
  }
  // 灰档一律按实心墨画：棋盘抖动在 1bpp 上就是"发虚"，细笔画直接碎掉
  ftDraw(x, y + 3 + ftCapTop(f.px, f.bold != 0), s, f.px, color, 0, f.bold != 0, false);
  return w;
}

void strInk(const char* s, const Fnt& f, int x, int y, int* bl, int* bt, int* br, int* bb)
{
  ftInkBox(s, f.px, x, y, bl, bt, br, bb, f.bold != 0);
}




