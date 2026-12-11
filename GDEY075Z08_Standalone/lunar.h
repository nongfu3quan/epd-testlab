// Lunar helpers, table-driven: no cnlunar on the MCU, ~13 KB of flash instead.
#pragma once
#include "lunar_tab.h"

static const char* const MONTH_CN[12] = {"正月", "二月", "三月", "四月", "五月", "六月",
                                         "七月", "八月", "九月", "十月", "冬月", "腊月"};
static const char* const WEEK_CN[7] = {"日", "一", "二", "三", "四", "五", "六"};

// Howard Hinnant's civil-date arithmetic, valid far beyond 2035.
static int32_t daysFromCivil(int y, int m, int d)
{
  y -= m <= 2;
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (int32_t)era * 146097 + (int32_t)doe - 719468;
}

static void civilFromDays(int32_t z, int& y, int& m, int& d)
{
  z += 719468;
  int era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned doe = (unsigned)(z - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int)yoe + era * 400;
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y += (m <= 2);
}

static int weekdayOf(int y, int m, int d)   // Sunday = 0
{
  int32_t n = daysFromCivil(y, m, d);
  return (int)(((n + 4) % 7 + 7) % 7);
}

static int daysInMonth(int y, int m)
{
  static const int len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return len[m - 1];
}

static const int32_t DAY0 = -1095;   // 2024-01-01, recomputed in setup-free form below

struct LunarDay {
  int idx;
  uint8_t lm, ld, leap, term;
};

static bool lunarAt(int y, int m, int d, LunarDay& L)
{
  int32_t n = daysFromCivil(y, m, d) - daysFromCivil(LUNAR_Y0, LUNAR_M0, LUNAR_D0);
  if (n < 0 || n >= (int32_t)LUNAR_DAYS) return false;
  uint16_t v = pgm_read_word(&LUNAR_TAB[n]);
  L.idx = (int)n;
  L.leap = v & 1;
  L.ld = (v >> 1) & 0x3F;
  L.lm = (v >> 7) & 0x1F;
  L.term = pgm_read_byte(&TERM_TAB[n]);
  return true;
}

static void lunarDayCn(uint8_t d, char* out, size_t n)
{
  // UTF-8 chars, one array entry per glyph -- indexing a "一二三..." string
  // would hand snprintf a raw byte instead of a character.
  static const char* const NUM[9] = {"一", "二", "三", "四", "五", "六", "七", "八", "九"};
  if (d == 10) { snprintf(out, n, "初十"); return; }
  if (d == 20) { snprintf(out, n, "二十"); return; }
  if (d == 30) { snprintf(out, n, "三十"); return; }
  if (d < 1 || d > 30) { snprintf(out, n, "—"); return; }
  if (d < 10)       snprintf(out, n, "初%s", NUM[d - 1]);
  else if (d < 20)  snprintf(out, n, "十%s", NUM[d % 10 - 1]);
  else              snprintf(out, n, "廿%s", NUM[d % 10 - 1]);
}







