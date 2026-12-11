// Six pages laid out with the exact geometry of the PC carousel scripts, so the
// standalone board looks like the serial build it replaces.
#pragma once
#include "gfx75.h"
#include "lunar.h"
#include "net75.h"

struct Env {
  struct tm now;
  WxData* wx;
  MktTile* tiles; int tileN;
  NewsRow* news; int newsN;
  const char* newsSrc;
  String quote;
  String quoteSrc;         // 关键词版接口给的出处，空则不画
};


static const char* WEEK_CN7[7] = {"日", "一", "二", "三", "四", "五", "六"};

static void lunarMonthDay(int y, int m, int d, char* out, size_t n)
{
  LunarDay L;
  if (!lunarAt(y, m, d, L)) { out[0] = 0; return; }
  char day[12];
  lunarDayCn(L.ld, day, sizeof(day));
  snprintf(out, n, "%s%s%s", L.leap ? "闰" : "", MONTH_CN[L.lm - 1], day);
}

// City + date/weekday/lunar + clock, the single header every page shares.
// Drawn with -gDy compensation so the compact header text stays put while all
// page bodies (@gDy) rise; every page ends up with the same 50 px top band.
static void drawHeader(const struct tm& t, bool withClock = true, int ruleY = 50)
{
  char buf[180];
  snprintf(buf, sizeof(buf), "%s", cfg.city);
  drawText(16, 4 - gDy, buf, F30B, CB);

  char lunar[40] = "";
  lunarMonthDay(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, lunar, sizeof(lunar));
  snprintf(buf, sizeof(buf), "%d/%02d/%02d  星期%s  农历%s", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, WEEK_CN7[t.tm_wday], lunar);
  int dx = 16 + textWidth(cfg.city, F30B) + 28;
  drawText(dx, 4 - gDy, buf, F30B, CB);

  if (withClock) {
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    drawText(784, 2 - gDy, buf, F48B, CB, 2);
  }
  hLine(16, 784, ruleY - gDy, CB, 1);
}

// ---------------------------------------------------------------- weather
static const char* WMO_CN(int c)
{
  switch (c) {
    case 0: return "晴";
    case 1: return "晴间多云";
    case 2: return "多云";
    case 3: return "阴";
    case 45: case 48: return "雾";
    case 51: case 53: return "毛毛雨";
    case 55: return "细雨";
    case 61: return "小雨";
    case 63: return "中雨";
    case 65: return "大雨";
    case 71: return "小雪";
    case 73: return "中雪";
    case 75: return "大雪";
    case 77: return "米雪";
    case 80: return "阵雨";
    case 81: return "强阵雨";
    case 82: return "暴雨";
    case 85: return "阵雪";
    case 86: return "强阵雪";
    case 95: return "雷阵雨";
    case 96: return "雷阵雨伴冰雹";
    case 99: return "雷暴";
    default: return "—";
  }
}

static const char* WMO_ICON(int c, bool day)
{
  switch (c) {
    case 0: return day ? "sun--v1" : "bright-moon--v1";
    case 1: case 2: return day ? "partly-cloudy-day--v1" : "partly-cloudy-night--v1";
    case 3: return "cloud--v1";
    case 45: return day ? "fog-day--v1" : "fog-night--v1";
    case 48: return day ? "fog-day--v1" : "fog-night--v1";
    case 51: case 53: case 55: case 61: return "light-rain--v1";
    case 56: case 57: case 66: case 67: return "sleet";
    case 63: return "moderate-rain";
    case 65: return "heavy-rain";
    case 71: case 77: return "light-snow--v1";
    case 73: case 85: return "snow";
    case 75: case 86: return "snow-storm--v1";
    case 80: case 81: return "partly-cloudy-rain--v1";
    case 82: return "torrential-rain--v1";
    case 95: case 99: return "cloud-lighting--v1";
    case 96: return "hail";
    default: return "clouds";
  }
}

void pageWeather(const Env& e)
{
  WxData& w = *e.wx;
  canvasClear(CW);
  drawHeader(e.now);

  char buf[64];
  int temp = (int)lroundf(w.temp);
  snprintf(buf, sizeof(buf), "%d", temp);
  int tw = textWidth(buf, N122B);
  drawText(16, 76, buf, N122B, CB);
  ring(16 + tw + 16, 104, 18, 10, CB);      // degree mark, drawn as a ring so it can be any size

  snprintf(buf, sizeof(buf), "体感 %d°", (int)lroundf(w.feels));
  drawText(18, 244, buf, F22G, CG);
  // 室温那行已撤：芯片结温随负载漂，读数不可信

  int L = 16 + tw + 24, R = 430;
  int isize = (R - L) - 8;
  if (isize > 226) isize = 226;
  int icx = (L + R) / 2;
  int iconLeft = icx - isize / 2;
  pasteIcon(WMO_ICON(w.code, w.isDay != 0), icx, 182, isize);

  const char* ctext = WMO_CN(w.code);
  if (18 + textWidth(ctext, F30B) <= iconLeft - 8)
    drawText(18, 200, ctext, F30B, CB);
  else if (18 + textWidth(ctext, F22) <= iconLeft - 8)
    drawText(18, 204, ctext, F22, CB);
  else
    drawText(18, 208, ctext, F16, CB);

  // right column: two blocks of four metrics, labels grey, values 27 px
  const int sy = 74, ch = 54;
  const int cols[2] = {440, 640};
  struct Cell { const char* lab; char val[24]; };
  Cell cells[8];
  cells[0] = {"日出/日落", ""};
  snprintf(cells[0].val, 24, "%s / %s", w.sunrise, w.sunset);
  cells[1] = {"湿度", ""};
  snprintf(cells[1].val, 24, "%d%%", w.hum);
  cells[2] = {"风速", ""};
  snprintf(cells[2].val, 24, "%d km/h", w.wind);
  cells[3] = {"气压", ""};
  snprintf(cells[3].val, 24, "%d hPa", w.pres);
  cells[4] = {"降水量", ""};
  snprintf(cells[4].val, 24, "%.1f mm", w.rain);
  cells[5] = {"紫外线", ""};
  snprintf(cells[5].val, 24, "%d", (int)(w.uv < 0 ? 0 : w.uv));
  cells[6] = {"降水概率", ""};
  snprintf(cells[6].val, 24, "%d%%", w.pp0);
  cells[7] = {"空气质量", ""};
  if (w.aqi < 0) snprintf(cells[7].val, 24, "—");
  else {
    const char* lvl = "优";
    if (w.aqi >= 25) lvl = "良";
    if (w.aqi >= 50) lvl = "轻度";
    if (w.aqi >= 75) lvl = "中度";
    if (w.aqi >= 100) lvl = "重度";
    snprintf(cells[7].val, 24, "%d %s", w.aqi, lvl);
  }
  for (int i = 0; i < 8; i++) {
    int lx = cols[i & 1];
    int y = sy + (i / 2) * ch;
    drawText(lx, y, cells[i].lab, F16G, CG);
    drawText(lx, y + 24, cells[i].val, F22B, CB);
  }

  // seven-day row
  hLine(16, 784, 298, CB, 1);
  const float cellw = (784 - 16) / 7.0f;
  // 温度行：七天统一用同一档字号。以前逐格自动缩，谁的字串长谁就掉到更小更细的一档，
  // 「11°/-1°」这类就明显和邻居不是一个字体；现在先算七格都能放下的最大档，再一律用它。
  static const Fnt* const tf[6] = {&F30B, &F30B, &F30, &F22B, &F22, &F16};
  // 温度墨迹垂直居中于「图标底 374」和「天气行顶 432」之间：中心 ~403
  static const int ty[6] = {395, 399, 403, 407, 411, 417};
  char dayBuf[7][16];
  for (int i = 0; i < 7; i++)
    snprintf(dayBuf[i], sizeof(dayBuf[i]), "%d°/%d°", (int)lroundf(w.day[i].hi), (int)lroundf(w.day[i].lo));
  int pick = 5;
  for (int k = 0; k < 6; k++) {
    bool fits = true;
    for (int i = 0; i < 7; i++)
      if (textWidth(dayBuf[i], *tf[k]) > (int)cellw - 8) { fits = false; break; }
    if (fits) { pick = k; break; }
  }

  time_t tt = time(nullptr);
  struct tm base;
  localtime_r(&tt, &base);
  for (int i = 0; i < 7; i++) {
    int x = 16 + (int)(i * cellw);
    time_t d = tt + (time_t)i * 86400;
    struct tm dd;
    localtime_r(&d, &dd);
    const char* wd = (i == 0) ? "今天" : NULL;
    char wdbuf[8];
    if (!wd) { snprintf(wdbuf, sizeof(wdbuf), "周%s", WEEK_CN7[dd.tm_wday]); wd = wdbuf; }
    drawText(x + 10, 304, wd, i == 0 ? F20 : F20G, i == 0 ? CB : CG);
    pasteIcon(WMO_ICON(w.day[i].code, true), x + (int)cellw / 2 + 4, 366, 66);

    int tw = textWidth(dayBuf[i], *tf[pick]);
    drawText(x + ((int)cellw - tw) / 2, ty[pick], dayBuf[i], *tf[pick], CB);

    const char* wt = WMO_CN(w.day[i].code);          // 图标下面一行改成天气，不再显示降水概率
    int ww = textWidth(wt, F16G);
    drawText(x + ((int)cellw - ww) / 2, 446, wt, F16G, CG);
  }
}

// ---------------------------------------------------------------- calendar
// cnlunar's solar holidays ("孙中山诞辰"), baked offline so the standalone build
// prints exactly the five characters the PC calendar prints.
static const char* solarFestName(int y, int m, int d)
{
  int32_t off = daysFromCivil(y, m, d) - daysFromCivil(FEST_SOLAR_BASE_Y, FEST_SOLAR_BASE_M, FEST_SOLAR_BASE_D);
  if (off < 0) return nullptr;
  uint16_t lo = 0, hi = FEST_SOLAR_N;
  while (lo < hi) {
    uint16_t mid = lo + (hi - lo) / 2;
    uint16_t v = pgm_read_word(&FEST_SOLAR_OFF[mid]);
    if (v == (uint16_t)off) return FEST_SOLAR_NAMES[pgm_read_byte(&FEST_SOLAR_IDX[mid])];
    if (v < (uint16_t)off) lo = mid + 1; else hi = mid;
  }
  return nullptr;
}
// 纪念日一律不印（西安事变/南京大屠杀/毛泽东诞辰…），只留公众节日。
static bool festKeep(const char* s)
{
  static const char* keep[] = {"元旦节", "春节", "情人节", "国际母", "国际儿", "清明节",
                               "母亲节", "父亲节", "端午节", "中秋节", "国庆节", "国际劳",
                               "中国教", "国际愚", "平安夜", "圣诞节"};
  for (unsigned i = 0; i < sizeof(keep) / sizeof(keep[0]); i++)
    if (!strcmp(s, keep[i])) return true;
  return false;
}

void pageCalendar(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  int y = e.now.tm_year + 1900, m = e.now.tm_mon + 1;
  const float X0 = 16, X1 = 784, cw = (X1 - X0) / 7.0f;
  static const char* wkd[7] = {"一", "二", "三", "四", "五", "六", "日"};
  for (int i = 0; i < 7; i++)
    drawText((int)(X0 + cw * (i + 0.5f)), 69, wkd[i], F20, CB, 1);   // 墨迹 56..73，50 / 78 之间上 6 下 5
  hLine(X0, X1, 94, CB, 1);

  int firstW = weekdayOf(y, m, 1);           // Sunday = 0 -> shift to Monday-first
  firstW = (firstW + 6) % 7;                  // Monday = 0
  int dim = daysInMonth(y, m);
  // 行高按当月周数自适应：日期区 98..436，六周的月份自动压扁
  int rows = (firstW + dim + 6) / 7;
  const int TOP = 98, BOT = 448;
  int ROWH = (BOT - TOP) / rows;
  for (int day = 1; day <= dim; day++) {
    int idx = firstW + day - 1;
    int r = idx / 7, c = idx % 7;
    int cx = (int)(X0 + cw * (c + 0.5f));
    int y0 = TOP + r * ROWH;
    int oy = y0 + (ROWH - 55) / 2;
    bool today = (day == e.now.tm_mday);
    char nb[12];
    snprintf(nb, sizeof(nb), "%d", day);
    int tw = textWidth(nb, F30B);
    int nx = cx - tw / 2;
    if (today) fillRect(nx - 14, oy - 4, tw + 28, 64, CB);   // 左右各多留 2 px，"廿三" 不贴块边
    drawText(nx, oy, nb, F30B, today ? CW : CB);

    LunarDay L;
    char lab[48] = "";
    bool hi = false;                             // 节日 / 节气 / 初一 print black
    const char* sf = solarFestName(y, m, day);
    if (sf && festKeep(sf)) {
      snprintf(lab, sizeof(lab), "%s", sf);
      hi = true;
    } else if (lunarAt(y, m, day, L)) {
      uint8_t fi = pgm_read_byte(&FEST_TAB[L.idx]);
      if (fi && festKeep(FEST_NAMES[fi - 1])) {
        snprintf(lab, sizeof(lab), "%s", FEST_NAMES[fi - 1]);
        hi = true;
      } else if (L.term) { snprintf(lab, sizeof(lab), "%s", TERM_NAMES[L.term]); hi = true; }
      else if (L.ld == 1) { snprintf(lab, sizeof(lab), "%s%s", L.leap ? "闰" : "", MONTH_CN[L.lm - 1]); hi = true; }
      else lunarDayCn(L.ld, lab, sizeof(lab));
    }
    if (lab[0]) {
      const Fnt& lf = today ? F22B : (hi ? F22B : F16G);
      int lw = textWidth(lab, lf);
      drawText(cx - lw / 2, oy + 40, lab, lf, today ? CW : (hi ? CB : CG));
    }
  }

  // 黄历（宜/忌）已撤掉，回到做黄历之前的版式：日期区到 448，下方留白
}

// ---------------------------------------------------------------- market (six tiles)
// 3x2 表格，每格：名称 + 现价 / 分时线或 30 日 K / 最低 · 涨跌幅 · 最高。
// 上涨整条表头反白，涨跌幅前带矢量三角（不依赖字库里有没有 ▲▼）。
static int tileY(float v, float lo, float hi, int cy0, int cy1)
{
  if (hi <= lo) return (cy0 + cy1) / 2;
  int y = cy1 - (int)((v - lo) / (hi - lo) * (float)(cy1 - cy0));
  if (y < cy0) y = cy0;
  if (y > cy1) y = cy1;
  return y;
}

static void tileCandles(int cx0, int cy0, int cx1, int cy1, const MktTile& t)
{
  float hi = t.kh[0], lo = t.kl[0];
  for (int i = 1; i < t.kn; i++) {
    if (t.kh[i] > hi) hi = t.kh[i];
    if (t.kl[i] < lo) lo = t.kl[i];
  }
  float pad = (hi - lo) * 0.06f;
  if (pad <= 0) pad = 1;
  hi += pad; lo -= pad;

  float cw = (float)(cx1 - cx0) / (float)t.kn;
  int bw = (int)(cw * 0.72f);
  if (bw < 4) bw = 4;
  for (int i = 0; i < t.kn; i++) {
    int px = cx0 + (int)(cw * (i + 0.5f));
    int yh = tileY(t.kh[i], lo, hi, cy0, cy1);
    int yl = tileY(t.kl[i], lo, hi, cy0, cy1);
    int yo = tileY(t.ko[i], lo, hi, cy0, cy1);
    int yc = tileY(t.kc[i], lo, hi, cy0, cy1);
    vLine(px, yh, yl, CB, 1);
    int ytop = yo < yc ? yo : yc, ybot = yo < yc ? yc : yo;
    if (ybot - ytop <= 2) {                     // 十字星：实心短横
      fillRect(px - bw / 2, ytop - 1, bw, 3, CB);
      continue;
    }
    if (t.kc[i] >= t.ko[i]) {                   // 涨：空心
      hLine(px - bw / 2, px + bw / 2, ytop, CB, 1);
      hLine(px - bw / 2, px + bw / 2, ybot, CB, 1);
      vLine(px - bw / 2, ytop, ybot, CB, 1);
      vLine(px + bw / 2, ytop, ybot, CB, 1);
    } else {                                    // 跌：实心
      fillRect(px - bw / 2, ytop, bw, ybot - ytop + 1, CB);
    }
  }
}

static void tileLine(int cx0, int cy0, int cx1, int cy1, const MktTile& t)
{
  float span = fabs(t.hi - t.prev);
  if (fabs(t.lo - t.prev) > span) span = fabs(t.lo - t.prev);
  if (span < t.prev * 0.002f) span = t.prev * 0.002f;
  if (span <= 0) span = 1;
  float art = t.prev + span * 1.06f, arb = t.prev - span * 1.06f;

  hLine(cx0, cx1, tileY(t.prev, arb, art, cy0, cy1), CB, 1);      // 昨收基准
  int n = t.n;
  if (n < 2) return;
  int px = cx0, py = 0;
  for (int i = 0; i < n; i++) {
    int x = cx0 + (int)((long)(cx1 - cx0) * i / (n - 1));
    int y = tileY(t.pts[i], arb, art, cy0, cy1);
    if (i) lineSeg(px, py, x, y, CB, 1);
    px = x; py = y;
  }
  fillRect(px - 1, py - 1, 3, 3, CB);                             // 最新价小方点
}

static void triArrow(int cx, int y0, bool up, int w, int h, int c)
{
  for (int k = 0; k < h; k++) {
    int ww = up ? (int)((k + 1) * w / h) : (int)((h - k) * w / h);
    if (ww < 1) ww = 1;
    hLine(cx - ww / 2, cx - ww / 2 + ww - 1, y0 + k, c, 1);
  }
}

void pageMarket(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  const int GX = 8, GY = 74, CWd = 261, CHt = 208;   // 显示位置 58..474（含 gDy）
  const int gx1 = GX + CWd * 3, gy1 = GY + CHt * 2;

  int tn = e.tileN > 6 ? 6 : e.tileN;
  for (int i = 0; i < tn; i++) {
    const MktTile& t = e.tiles[i];
    int x0 = GX + (i % 3) * CWd;
    int y0 = GY + (i / 3) * CHt;
    bool up = t.pct > 0;

    if (up) fillRect(x0, y0, CWd, 22, CB);           // 通栏黑条，不留白缝
    int fg = up ? CW : CB;
    drawText(x0 + 8, y0 + 2, t.name, F22B, fg);       // 墨迹 y0+5..y0+19，条内上下各留 3–5 px

    char b[24];
    if (t.price > 0) snprintf(b, sizeof(b), "%.*f", t.dec, t.price);
    else snprintf(b, sizeof(b), "—");
    drawText(x0 + CWd - 8, y0 + 1, b, F20, fg, 2);      // 与左侧名称同基线，离上边框 4–6 px

    int cx0 = x0 + 8, cx1 = x0 + CWd - 8, cy0 = y0 + 30, cy1 = y0 + CHt - 32;
    if (t.isK && t.kn > 2) tileCandles(cx0, cy0, cx1, cy1, t);
    else tileLine(cx0, cy0, cx1, cy1, t);

    int fy = y0 + CHt - 24;
    snprintf(b, sizeof(b), "%.*f", t.dec, t.lo);
    drawText(cx0, fy, b, F14, CB);

    snprintf(b, sizeof(b), "%+.2f%%", t.pct);
    int tw = textWidth(b, F16);
    int gx = (cx0 + cx1) / 2 - (9 + 5 + tw) / 2;
    if (t.pct != 0) triArrow(gx + 4, fy + 3, up, 9, 9, CB);
    drawText(gx + 14, fy, b, F16, CB);

    snprintf(b, sizeof(b), "%.*f", t.dec, t.hi);
    drawText(cx1, fy, b, F14, CB, 2);
  }

  // 表格线最后画，压在通栏黑条上面，格与格之间才分得清
  hLine(GX - 1, gx1, GY - 1, CB, 1);
  hLine(GX - 1, gx1, gy1, CB, 1);
  vLine(GX - 1, GY - 1, gy1, CB, 1);
  vLine(gx1, GY - 1, gy1, CB, 1);
  vLine(GX + CWd, GY, gy1, CB, 1);
  vLine(GX + CWd * 2, GY, gy1, CB, 1);
  hLine(GX, gx1, GY + CHt, CB, 1);
}

// ---------------------------------------------------------------- countdown
struct CDEvent { char label[16]; int days; int y, m, d; };

static int daysUntil(const struct tm& now, int y, int m, int d)
{
  int32_t a = daysFromCivil(now.tm_year + 1900, now.tm_mon + 1, now.tm_mday);
  int32_t b = daysFromCivil(y, m, d);
  return (int)(b - a);
}

static int paydayOf(int y, int m)
{
  int d = (cfg.payday >= 1 && cfg.payday <= 28) ? (int)cfg.payday : 15;
  int wd = weekdayOf(y, m, d);
  // pull back to Friday, but never below the 1st (payday 1 on a weekend has no
  // room to move; leaving it put beats producing day 0 / -1)
  if (wd == 6 && d > 1) d -= 1;          // Saturday -> Friday
  else if (wd == 0 && d > 2) d -= 2;     // Sunday -> Friday
  return d;
}

static int nextSpringFestival(const struct tm& now, int& y, int& m, int& d)
{
  int ly = now.tm_year + 1900, lm = now.tm_mon + 1, ld = now.tm_mday;
  for (int32_t n = daysFromCivil(ly, lm, ld) + 1; n < daysFromCivil(ly, lm, ld) + 800; n++) {
    int yy, mm, dd;
    civilFromDays(n, yy, mm, dd);
    LunarDay L;
    if (lunarAt(yy, mm, dd, L) && L.lm == 1 && L.ld == 1 && !L.leap) { y = yy; m = mm; d = dd; return 1; }
  }
  return 0;
}

void pageCountdown(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  int y = e.now.tm_year + 1900, m = e.now.tm_mon + 1;
  int dim = daysInMonth(y, m);
  int lastY = y, lastM = m, lastD = dim;
  int payY = y, payM = m, payD = paydayOf(y, m);
  if (e.now.tm_mday > payD) {
    payM++; if (payM > 12) { payM = 1; payY++; }
    payD = paydayOf(payY, payM);
  }
  // next Saturday
  int wd = (e.now.tm_wday + 6) % 7;          // Monday=0
  int delta = (5 - wd + 7) % 7;
  if (delta == 0) delta = 7;
  time_t ns = time(nullptr) + (time_t)delta * 86400;
  struct tm st; localtime_r(&ns, &st);

  int sfY = 0, sfM = 0, sfD = 0;
  nextSpringFestival(e.now, sfY, sfM, sfD);

  // 自定义倒计时：配了 cd_date 就用它（已过期则忽略），否则沿用「元旦」
  char cdLabel[16];
  snprintf(cdLabel, sizeof(cdLabel), "%s", cfg.cdName[0] ? cfg.cdName : "元旦");
  int cdY = y + 1, cdM = 1, cdD = 1;
  if (cfg.cdDate[0]) {
    int py = 0, pm = 0, pdd = 0;
    if (sscanf(cfg.cdDate, "%d-%d-%d", &py, &pm, &pdd) == 3 && pm >= 1 && pm <= 12 && pdd >= 1 && pdd <= 31 &&
        daysUntil(e.now, py, pm, pdd) >= 0) { cdY = py; cdM = pm; cdD = pdd; }
  }

  CDEvent ev[5] = {
    {"周末", daysUntil(e.now, st.tm_year + 1900, st.tm_mon + 1, st.tm_mday), st.tm_year + 1900, st.tm_mon + 1, st.tm_mday},
    {"月底", daysUntil(e.now, lastY, lastM, lastD), lastY, lastM, lastD},
    {"发薪日", daysUntil(e.now, payY, payM, payD), payY, payM, payD},
    {"", daysUntil(e.now, cdY, cdM, cdD), cdY, cdM, cdD},
    {"春节", sfY ? daysUntil(e.now, sfY, sfM, sfD) : 0, sfY, sfM, sfD},
  };
  snprintf(ev[3].label, sizeof(ev[3].label), "%s", cdLabel);   // 数组不能用变量初始化，单独拷
  // 春节那格只在真的扫到了才参与排序，否则会带着 days=0 / 00-00 顶到第一位
  int cnt = sfY ? 5 : 4;
  // same order as the PC: soonest first, then the remaining four stacked on the right
  for (int i = 0; i < cnt - 1; i++)
    for (int k = 0; k + 1 < cnt - i; k++)
      if (ev[k].days > ev[k + 1].days) { CDEvent t = ev[k]; ev[k] = ev[k + 1]; ev[k + 1] = t; }

  CDEvent main = ev[0];
  char buf[64], chgbuf[32];
  snprintf(buf, sizeof(buf), "%d", main.days);

  // left block: the PC composes label / number / unit / date on a scratch canvas
  // (number baseline 250, unit +14 right, label baseline 45, date baseline 302),
  // crops to the ink box and centres it at (206, 274). Do the same maths here.
  const Fnt* numF = &N232B;
  int nw = textWidth(buf, *numF);
  int unitW = textWidth("天", F48);
  if (nw + 14 + unitW > 372) { numF = &N122B; }
  const int ascN2 = (numF == &N232B) ? 188 : 130;
  nw = textWidth(buf, *numF);
  unitW = textWidth("天", F48);
  snprintf(chgbuf, sizeof(chgbuf), "%02d/%02d 周%s", main.m, main.d,
           WEEK_CN7[weekdayOf(main.y, main.m, main.d)]);

  int bl = 32000, bt = 32000, br = -32000, bb = -32000, l2, t2, r2, b2;
  strInk(buf, *numF, 0, 250 - ascN2, &l2, &t2, &r2, &b2);
  if (l2 < bl) bl = l2; if (r2 > br) br = r2; if (t2 < bt) bt = t2; if (b2 > bb) bb = b2;
  strInk("天", F48, nw + 14, 250 - 51, &l2, &t2, &r2, &b2);
  if (l2 < bl) bl = l2; if (r2 > br) br = r2; if (t2 < bt) bt = t2; if (b2 > bb) bb = b2;
  strInk(main.label, F30, 0, 45 - 32, &l2, &t2, &r2, &b2);
  if (l2 < bl) bl = l2; if (r2 > br) br = r2; if (t2 < bt) bt = t2; if (b2 > bb) bb = b2;
  strInk(chgbuf, F20, 2, 302 - 22, &l2, &t2, &r2, &b2);
  if (l2 < bl) bl = l2; if (r2 > br) br = r2; if (t2 < bt) bt = t2; if (b2 > bb) bb = b2;

  const int ox = 206 - (br - bl + 1) / 2 - bl;
  const int oy = 274 - (bb - bt + 1) / 2 - bt;

  drawText(ox + 0, oy + 250 - ascN2, buf, *numF, CB);
  drawText(ox + nw + 14, oy + 250 - 51, "天", F48G, CG);
  drawText(ox + 0, oy + 45 - 32, main.label, F30G, CG);
  drawText(ox + 2, oy + 302 - 22, chgbuf, F20G, CG);

  vLine(400, 74, 474, CG, 1);

  // right: the remaining four, one row each, 99 px apart
  for (int i = 1; i < cnt && i <= 4; i++) {
    int ry = 76 + (i - 1) * 99;
    drawText(426, ry, ev[i].label, F22G, CG);
    snprintf(buf, sizeof(buf), "%d", ev[i].days);
    drawText(426, ry + 28, buf, F48B, CB);
    int w = textWidth(buf, F48B);
    drawText(426 + w + 6, ry + 50, "天", F22G, CG);
    snprintf(buf, sizeof(buf), "%02d/%02d", ev[i].m, ev[i].d);
    drawText(784, ry + 40, buf, F22B, CB, 2);
  }
}

// ---------------------------------------------------------------- daily quote
static bool isBreak(char c)
{
  static const char* P = "，。！？、；：,.!?;:~～…“”‘’（）()【】";
  return c && strchr(P, c) != nullptr;
}


// split at punctuation like the PC: the punctuation itself is dropped, segments
// are what gets one line each
static int splitSegs(const char* s, char segs[][64], int maxSegs)
{
  int n = 0, len = 0;
  const char* p = s;
  while (*p) {
    if (isBreak(*p)) {
      if (len) { segs[n][len] = 0; n++; len = 0; }
      p++;
      continue;
    }
    unsigned char c = (unsigned char)*p;
    int bytes = (c < 0x80) ? 1 : (c < 0xE0 ? 2 : (c < 0xF0 ? 3 : 4));
    if (c == ' ') { p++; continue; }
    if (n < maxSegs && len + bytes < 63) { memcpy(segs[n] + len, p, bytes); len += bytes; }
    p += bytes;
  }
  if (len && n < maxSegs) { segs[n][len] = 0; n++; }
  return n;
}

// 墨迹宽度：按字形包围盒量（strInk），不靠 advance 累加，长句才不会量偏
static int inkW(const char* s, const Fnt& f)
{
  int bl, bt, br, bb;
  strInk(s, f, 0, 0, &bl, &bt, &br, &bb);
  return (br < bl) ? 0 : (br - bl + 1);
}

static int wrapInk(const char* seg, char out[][64], int maxLines, int maxW, const Fnt& f)
{
  int n = 0, len = 0;
  const char* p = seg;
  out[0][0] = 0;
  while (*p && n < maxLines) {
    unsigned char c = (unsigned char)*p;
    int bytes = (c < 0x80) ? 1 : (c < 0xE0 ? 2 : (c < 0xF0 ? 3 : 4));
    char tmp[64];
    memcpy(tmp, out[n], len + 1);
    memcpy(tmp + len, p, bytes);
    tmp[len + bytes] = 0;
    if (inkW(tmp, f) > maxW && len) { n++; len = 0; if (n < maxLines) out[n][0] = 0; continue; }
    memcpy(out[n], p, bytes);
    len += bytes;
    out[n][len] = 0;
    p += bytes;
  }
  if (len) n++;
  return n;
}

// 卡上只有 48 / 30 / 22 三档实字。行高必须跟着真实字号走，不能再沿用 PC 的
// 64/56/52 行高，否则 48 px 的字会按 89 px 行距排，块整体下沉、上下空一大截。
struct QTier { const Fnt* f; int lh; };
static const QTier QTIER[3] = {{&F48B, 66}, {&F30B, 42}, {&F22B, 31}};

bool quoteDrawable(const char* s)
{
  static char segs[8][64];
  int ns = splitSegs(s, segs, 8);
  if (ns == 0 || ns > 8) return false;
  for (int t = 0; t < 2; t++) {                   // 只收 48 / 30 两档，22 px 太碎
    const Fnt& f = *QTIER[t].f;
    int n = 0; bool ok = true;
    for (int i = 0; i < ns && ok; i++) {
      if (!textAllGlyphs(segs[i], f)) { ok = false; break; }
      if (inkW(segs[i], f) <= 700) { if (n >= 6) { ok = false; break; } n++; continue; }
      char tmp[6][64];
      int k = wrapInk(segs[i], tmp, 6 - n, 700, f);
      if (k <= 0) { ok = false; break; }
      n += k;
    }
    if (ok && n > 0 && (n - 1) * QTIER[t].lh + (int)f.px <= 456 - 84) return true;
  }
  return false;
}

// 版式：先量每句的墨迹宽度，48 装不下就换 30，再换 22；每行按真实墨迹盒水平居中并夹在 24..776，
// 再长的句子也不会被画布右边裁掉。
void pageDaily(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  static char segs[8][64];
  int ns = splitSegs(e.quote.c_str(), segs, 8);
  if (ns == 0) return;

  const int maxW = 720;                          // 40..760 的墨迹安全区
  bool hasSrc = false;                           // 有字、而且是这版字库能画出来的字，才占出处那一行
  for (size_t i = 0; i < e.quoteSrc.length() && !hasSrc; i++) {
    unsigned char c = (unsigned char)e.quoteSrc[i];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
    hasSrc = true;
  }
  if (hasSrc && !textAllGlyphs(e.quoteSrc.c_str(), F16)) hasSrc = false;
  const int areaTop = 84;
  const int areaBot = hasSrc ? 428 : 456;

  static char lines[6][64];
  int nl = 0; const Fnt* pf = nullptr; int lh = 0;
  for (int t = 0; t < 3 && !pf; t++) {
    const Fnt& f = *QTIER[t].f;
    int n = 0; bool ok = true;
    for (int i = 0; i < ns && ok; i++) {
      if (!textAllGlyphs(segs[i], f)) { ok = false; break; }
      if (inkW(segs[i], f) <= maxW) {
        if (n >= 6) { ok = false; break; }
        copyUtf8(lines[n++], 64, segs[i]);
      } else {
        char tmp[6][64];
        int k = wrapInk(segs[i], tmp, 6 - n, maxW, f);
        for (int j = 0; j < k; j++) {
          if (n >= 6) { ok = false; break; }
          copyUtf8(lines[n++], 64, tmp[j]);
        }
      }
    }
    if (ok && n > 0 && (n - 1) * QTIER[t].lh + (int)f.px <= areaBot - areaTop) {
      pf = &f; lh = QTIER[t].lh; nl = n;
    }
  }
  if (!pf) {                                     // 极端长句：22 px 硬切，兜底不空屏
    const Fnt& f = *QTIER[2].f;
    nl = 0;
    for (int i = 0; i < ns && nl < 6; i++) {
      char tmp[6][64];
      int k = wrapInk(segs[i], tmp, 6 - nl, maxW, f);
      for (int j = 0; j < k && nl < 6; j++) copyUtf8(lines[nl++], 64, tmp[j]);
    }
    pf = &f; lh = QTIER[2].lh;
  }

  const Fnt& f = *pf;
  Serial.printf("daily: ns=%d nl=%d fs=%d q=[%s] src=[%s]\n", ns, nl, (int)f.px,
                e.quote.c_str(), e.quoteSrc.c_str());

  int total = (nl - 1) * lh + (int)f.px;
  int y = areaTop + ((areaBot - areaTop) - total) / 2;
  {                                              // 用首末行的真实墨迹再垂直校一次
    int bl, bt, br, bb, bl2, bt2, br2, bb2;
    strInk(lines[0], f, 0, y, &bl, &bt, &br, &bb);
    strInk(lines[nl - 1], f, 0, y + (nl - 1) * lh, &bl2, &bt2, &br2, &bb2);
    // strInk 给的是画布坐标，落屏时 setPx 还要再加 gDy；这里一起算进去，否则整块会高 16 px
    int d = ((areaTop + areaBot) / 2) - ((bt + bb2) / 2 + gDy);
    y += d;
    Serial.printf("daily: area=%d..%d y0=%d dy=%d inkTop=%d inkBot=%d\n",
                  areaTop, areaBot, y - d, d, bt + gDy, bb2 + gDy);
  }
  for (int i = 0; i < nl; i++) {
    int bl, bt, br, bb;
    strInk(lines[i], f, 0, 0, &bl, &bt, &br, &bb);
    int x = 400 - (bl + br) / 2;                 // 按墨迹居中
    if (x + bl < 24) x = 24 - bl;                // 再夹一次，保证不出画布
    if (x + br > 776) x = 776 - br;
    drawText(x, y, lines[i], f, CB, 0);
    y += lh;
  }
  if (hasSrc) {                                  // 出处紧跟在正文下面，不甩到屏幕底
    int sy = y + 4;
    if (sy > 448) sy = 448;
    if (sy < 96) sy = 96;
    drawText(400, sy, e.quoteSrc.c_str(), F16, CB, 1);
  }
}

// ---------------------------------------------------------------- global news
static void fitEllipsis(const char* in, char* out, size_t n, int maxW, const Fnt& f)
{
  copyUtf8(out, n, in);
  if (textWidth(out, f) <= maxW) return;
  int len = (int)strlen(out);
  while (len > 3) {
    len--;
    while (len > 0 && ((uint8_t)out[len] & 0xC0) == 0x80) len--;   // 退到完整字符边界
    out[len] = 0;
    char tmp[100];
    copyUtf8(tmp, sizeof(tmp), out);            // 先拷再补省略号，别把半截字带进去
    size_t tl = strlen(tmp);
    if (tl + 3 < sizeof(tmp)) { tmp[tl] = (char)0xE2; tmp[tl + 1] = (char)0x80; tmp[tl + 2] = (char)0xA6; tmp[tl + 3] = 0; }
    if (textWidth(tmp, f) <= maxW) { copyUtf8(out, n, tmp); return; }
  }
}

void pageGlobal(const Env& e)
{
  canvasClear(CW);
  drawHeader(e.now);

  char buf[160];
  snprintf(buf, sizeof(buf), "全球热点 · %s", e.newsSrc);
  drawText(16, 68, buf, F16G, CG);

  if (e.newsN <= 0) {                        // 一条都没抓到：别拿上一次的残留标题配"暂无来源"画出去
    drawText(400, 250, "暂无数据", F30, CB, 1);
    hLine(16, 784, 310, CG, 1);
    return;
  }
  int n = e.newsN > 9 ? 9 : e.newsN;
  const int top = 96;
  const float rh = (474 - top) / (float)n;
  for (int i = 0; i < n; i++) {
    int y = top + (int)(i * rh);
    snprintf(buf, sizeof(buf), "%02d", i + 1);
    drawText(16, y + 2, buf, F22B, CB);
    char t[96];
    fitEllipsis(e.news[i].title, t, sizeof(t), 645, F20);
    drawText(70, y + 6, t, F20, CB);
    if (e.news[i].hm[0]) drawText(784, y + 10, e.news[i].hm, F16G, CG, 2);
    if (i) hLine(16, 784, y - 1, CG, 1);
  }
}





// incremental-build timing probe 193318
// probe2 194044
// probe3 194846
// incr probe 211531


