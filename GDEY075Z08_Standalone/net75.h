// Network + data layer: WiFi join, NTP, and the same free endpoints the PC
// carousel used (open-meteo, Tencent quotes, Binance, Sina metals, chinanews
// RSS, aa1 time-tx).  No API keys anywhere.
#pragma once
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include "config75.h"

struct WxDay { int code; float hi, lo; int pp; };

struct WxData {
  bool ok = false;
  float temp, feels, rain;
  int hum, wind, pres, code, isDay, aqi;
  char sunrise[6] = "--:--", sunset[6] = "--:--";
  float uv;
  int pp0;
  WxDay day[7];
};



// ---------------------------------------------------------------- liveness
// Every loop / network step bumps this; the watchdog task in the .ino reboots
// the board when it stops moving (blocked socket, stuck BUSY, dead task).
volatile uint32_t gBeat = 0;
static inline void beat() { gBeat = gBeat + 1; }   // ++ on a volatile is deprecated in C++20

// One total time budget per page: no matter how many endpoints a page calls,
// the whole round can never block longer than this.
static uint32_t gNetDeadline = 0;
static inline void netBudget(uint32_t ms) { gNetDeadline = millis() + ms; }
static inline int32_t netLeft()
{
  if (gNetDeadline == 0) return 0x7fffffff;
  return (int32_t)(gNetDeadline - millis());
}
static inline void netBudgetClear() { gNetDeadline = 0; }

// ---------------------------------------------------------------- http
static bool httpGet(const char* url, String& body, const char* referer = nullptr,
                    int timeout = 15000)
{
  int32_t left = netLeft();
  if (left < 1500) {                       // no budget left: give up instead of stalling
    Serial.println("net budget exhausted");
    return false;
  }
  if (left < timeout) timeout = (int)left;
  beat();

  WiFiClientSecure cli;
  cli.setInsecure();
  cli.setTimeout(timeout / 1000 > 0 ? timeout / 1000 : 1);
  HTTPClient http;
  http.setTimeout(timeout);
  http.setConnectTimeout(timeout);
  if (!http.begin(cli, url)) return false;
  http.addHeader("User-Agent", "Mozilla/5.0 (ESP32 ePaper)");
  if (referer) http.addHeader("Referer", referer);
  int code = http.GET();
  bool ok = (code == 200);
  if (ok) body = http.getString();
  else {
    char e[96] = "";
    cli.lastError(e, sizeof(e));            // 实测最有用的一条：SSL - Memory allocation failed 之类
    Serial.printf("http %d heap=%u tls=[%s] %.44s\n", code, (unsigned)ESP.getFreeHeap(), e, url);
  }
  http.end();
  beat();
  return ok;
}

// 取一次 JSON：body + 建树。四个行情拉取器以前各抄一遍这三行。
static bool httpJson(const char* url, JsonDocument& doc, int timeout = 12000)
{
  String body;
  if (!httpGet(url, body, nullptr, timeout)) return false;
  return deserializeJson(doc, body) == DeserializationError::Ok;
}

// 同上，但带字段过滤（yahoo 一次给几十 KB，不滤会吃光堆）
static bool httpJsonF(const char* url, JsonDocument& doc, JsonDocument& filter, int timeout = 15000)
{
  String body;
  if (!httpGet(url, body, nullptr, timeout)) return false;
  return deserializeJson(doc, body, DeserializationOption::Filter(filter)) == DeserializationError::Ok;
}

// ---------------------------------------------------------------- geocode
// 网页里填城市名 -> open-meteo 的 geocoding API，返回首个匹配点的经纬度
static String urlEnc(const char* s)
{
  String out;
  for (const char* p = s; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
    else { char b[5]; snprintf(b, sizeof(b), "%%%02X", c); out += b; }
  }
  return out;
}

// open-meteo 的 feature_code：PPLC 首都 / ADM1 省级 / PPLA 省会 / PPLA2 地级市 / PPLA3 县
// / PPL 普通村镇。同名时按这个排，别让「唐山」落到四川某个村。
static int geoRank(const char* fc)
{
  if (!fc) return 5;
  if (!strncmp(fc, "PPLC", 4)) return 90;
  if (!strncmp(fc, "ADM1", 4)) return 88;
  if (!strncmp(fc, "PPLA2", 5)) return 80;
  if (!strncmp(fc, "PPLA3", 5)) return 75;
  if (!strncmp(fc, "PPLA4", 5)) return 70;
  if (!strncmp(fc, "PPLA", 4)) return 85;
  if (!strncmp(fc, "ADM2", 4)) return 72;
  if (!strncmp(fc, "ADM3", 4)) return 65;
  if (!strncmp(fc, "PPL", 3)) return 10;
  return 5;
}

// 查一次：返回级别分，同时带回官方名 / 省份 / 人口
static int geoOnce(const char* name, float& lat, float& lon, char* nm, size_t nmSize,
                   char* adm, size_t admSize, long& pop)
{
  String url = "https://geocoding-api.open-meteo.com/v1/search?name=" + urlEnc(name) +
               "&count=10&language=zh&format=json";
  String body;
  if (!httpGet(url.c_str(), body, nullptr, 12000)) { Serial.println("geo: http FAIL"); return -1; }
  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) { Serial.println("geo: json FAIL"); return -1; }
  JsonArray arr = doc["results"].as<JsonArray>();
  if (arr.isNull() || arr.size() == 0) return -1;
  JsonObject best = arr[0];
  int bestRank = -1;
  long bestPop = -1;
  for (JsonObject o : arr) {
    int r = geoRank(o["feature_code"].is<const char*>() ? o["feature_code"].as<const char*>() : "");
    long p = o["population"].isNull() ? 0 : o["population"].as<long>();
    if (r > bestRank || (r == bestRank && p > bestPop)) { bestRank = r; bestPop = p; best = o; }
  }
  if (best["latitude"].isNull() || best["longitude"].isNull()) return -1;
  lat = best["latitude"].as<float>();
  lon = best["longitude"].as<float>();
  pop = bestPop;
  snprintf(nm, nmSize, "%s", best["name"].is<const char*>() ? best["name"].as<const char*>() : name);
  snprintf(adm, admSize, "%s", best["admin1"].is<const char*>() ? best["admin1"].as<const char*>() : "?");
  return bestRank;
}

static bool geocodeCity(const char* name, float& lat, float& lon)
{
  char nm[48] = "", adm[40] = "";
  long pop = 0;
  float la = 0, lo = 0;
  int rank = geoOnce(name, la, lo, nm, sizeof(nm), adm, sizeof(adm), pop);
  if (rank < 0) { Serial.println("geo: no match"); return false; }

  // 只匹配到普通村镇（唐山→四川、承德→吉林 这种）：补个「市」再问一次，
  // 拿到地级市就用它，否则保留第一次的结果。
  if (rank <= 10 && strstr(name, "市") == nullptr) {
    char alt[56];
    snprintf(alt, sizeof(alt), "%s市", name);
    char nm2[48] = "", adm2[40] = "";
    long pop2 = 0;
    float la2 = 0, lo2 = 0;
    int rank2 = geoOnce(alt, la2, lo2, nm2, sizeof(nm2), adm2, sizeof(adm2), pop2);
    if (rank2 > rank) {
      Serial.printf("geo: %s -> %s/%s (retry, rank %d>%d)\n", name, nm2, adm2, rank2, rank);
      la = la2; lo = lo2; rank = rank2; pop = pop2;
      snprintf(nm, sizeof(nm), "%s", nm2);
      snprintf(adm, sizeof(adm), "%s", adm2);
    }
  }

  lat = la; lon = lo;
  Serial.printf("geo: %s -> %s/%s %.2f %.2f pop=%ld rank=%d\n", name, nm, adm, lat, lon, pop, rank);
  return true;
}

// ---------------------------------------------------------------- wifi
bool wifiJoin(int secs)
{
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.begin(cfg.ssid, cfg.pass);
  uint32_t t0 = millis();
  while (millis() - t0 < (uint32_t)secs * 1000) {
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("WiFi ok %s\n", WiFi.localIP().toString().c_str());
      beat();
      return true;
    }
    beat();
    vTaskDelay(pdMS_TO_TICKS(250));
  }
  Serial.println("WiFi failed");
  return false;
}

bool clockSync()
{
  configTzTime("CST-8", "ntp.aliyun.com", "cn.pool.ntp.org");
  uint32_t t0 = millis();
  while (millis() - t0 < 20000) {
    time_t now = time(nullptr);
    if (now >= 1700000000) return true;
    beat();
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  return false;
}

// ---------------------------------------------------------------- weather
bool fetchWeather(WxData& w)
{
  char url[560];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f"
           "&current=temperature_2m,apparent_temperature,relative_humidity_2m,precipitation,"
           "weather_code,surface_pressure,wind_speed_10m,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
           "precipitation_probability_max,sunrise,sunset,uv_index_max"
           "&timezone=auto&forecast_days=7", cfg.lat, cfg.lon);
  String body;
  if (!httpGet(url, body, nullptr, 6000)) { Serial.println("wx http fail"); return false; }

  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) {
    Serial.println("wx json fail");
    return false;
  }
  if (doc["current"].isNull()) { Serial.println("wx current missing"); return false; }

  JsonObject c = doc["current"];
  w.temp  = c["temperature_2m"].as<float>();
  w.feels = c["apparent_temperature"].as<float>();
  w.hum   = c["relative_humidity_2m"].as<int>();
  w.wind  = (int)lroundf(c["wind_speed_10m"].as<float>());
  w.pres  = (int)lroundf(c["surface_pressure"].as<float>());
  w.code  = c["weather_code"].as<int>();
  w.isDay = c["is_day"].as<int>();
  w.rain  = c["precipitation"].as<float>();

  JsonObject d = doc["daily"];
  for (int i = 0; i < 7; i++) {
    w.day[i].code = d["weather_code"][i].as<int>();
    w.day[i].hi = d["temperature_2m_max"][i].as<float>();
    w.day[i].lo = d["temperature_2m_min"][i].as<float>();
    w.day[i].pp = d["precipitation_probability_max"][i].as<int>();
  }
  const char* sr = d["sunrise"][0].as<const char*>();
  const char* ss = d["sunset"][0].as<const char*>();
  if (sr && strlen(sr) >= 16) snprintf(w.sunrise, sizeof(w.sunrise), "%s", sr + 11);
  if (ss && strlen(ss) >= 16) snprintf(w.sunset, sizeof(w.sunset), "%s", ss + 11);
  w.uv = d["uv_index_max"][0].as<float>();
  w.pp0 = w.day[0].pp;

  // air quality (optional, never fatal)
  snprintf(url, sizeof(url),
           "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.2f&longitude=%.2f"
           "&current=european_aqi&timezone=auto", cfg.lat, cfg.lon);
  w.aqi = -1;
  String ab;
  if (httpGet(url, ab, nullptr, 3000)) {
    JsonDocument a;
    if (!deserializeJson(a, ab)) w.aqi = a["current"]["european_aqi"].as<int>();
  }
  w.ok = true;
  return true;
}



// ---------------------------------------------------------------- news
struct NewsRow { char title[96]; char hm[6]; };

static int parseRss(const String& xml, NewsRow* out, int maxN, bool dropChannel)
{
  int n = 0, from = 0;
  bool first = true;
  while (n < maxN) {
    int a = xml.indexOf("<item>", from);
    if (a < 0) break;
    int b = xml.indexOf("</item>", a);
    if (b < 0) break;
    String it = xml.substring(a, b);
    int t0 = it.indexOf("<title>");
    int t1 = it.indexOf("</title>", t0);
    String title = (t0 >= 0 && t1 > t0) ? it.substring(t0 + 7, t1) : "";
    title.replace("<![CDATA[", "");
    title.replace("]]>", "");
    title.trim();
    int p0 = it.indexOf("<pubDate>");
    int p1 = it.indexOf("</pubDate>", p0);
    String pd = (p0 >= 0 && p1 > p0) ? it.substring(p0 + 9, p1) : "";
    if (title.length()) {
      int hh = pd.indexOf(':');
      if (hh > 0 && pd.length() > hh + 6 && dropChannel) {
        // "Wed, 26 Nov 2026 17:42:00 +0800" -> 17:42
        snprintf(out[n].hm, sizeof(out[n].hm), "%.5s", pd.substring(hh - 2, hh + 3).c_str());
      } else out[n].hm[0] = 0;
      snprintf(out[n].title, sizeof(out[n].title), "%s", title.c_str());
      n++;
    }
    (void)first;
    from = b + 7;
  }
  return n;
}

bool fetchNews(NewsRow* rows, int& n, const char*& src)
{
  String body;
  if (httpGet("https://www.chinanews.com.cn/rss/world.xml", body, nullptr, 15000)) {
    n = parseRss(body, rows, 9, true);
    src = "中新网国际";
    if (n > 0) return true;
  }
  if (httpGet("https://feeds.bbci.co.uk/zhongwen/simp/rss.xml", body, nullptr, 15000)) {
    n = parseRss(body, rows, 9, true);
    src = "BBC 中文";
    return n > 0;
  }
  n = 0;
  src = "暂无来源";
  return false;
}

// ---------------------------------------------------------------- daily quote
// 上午(slot 1) / 下午(slot 3) 走 apihz 随机一言，不带关键词；
// 清晨 / 正午 / 傍晚 / 夜间走关键词版，关键词按当时时段。
// 顺序：卡上缓存(同日同时段) -> apihz -> 卡上时段 txt -> 今日诗词 -> aa1 -> 内置五句。
static const char* LOCAL_QUOTES[] = {
  "慢慢来，比较快。",
  "把每一天过成自己想要的样子。",
  "不慌不忙，是成年人最好的状态。",
  "与其抱怨，不如把手里的活干好。",
  "心静了，路就宽了。",
};

// 关键词按“天”轮换：同一时段换着用近义词，免得天天搜同一个词、出来的句子越来越像。
// 上午 / 下午 仍是随机版（不带词）。
static const char* KW_DAWN[]  = {"清晨", "早晨", "黎明", "日出", "晨光", "微光", "天亮"};
static const char* KW_NOON[]  = {"中午", "正午", "午后", "晌午", "日光", "阳光"};
static const char* KW_DUSK[]  = {"黄昏", "傍晚", "夕阳", "落日", "暮色", "晚霞"};
static const char* KW_NIGHT[] = {"深夜", "夜晚", "午夜", "夜色", "月光", "星空", "失眠"};

static const char* kwForSlot(int slot, int yday)
{
  switch (slot) {
    case 0: return KW_DAWN[yday % (int)(sizeof(KW_DAWN) / sizeof(KW_DAWN[0]))];
    case 2: return KW_NOON[yday % (int)(sizeof(KW_NOON) / sizeof(KW_NOON[0]))];
    case 4: return KW_DUSK[yday % (int)(sizeof(KW_DUSK) / sizeof(KW_DUSK[0]))];
    case 5: return KW_NIGHT[yday % (int)(sizeof(KW_NIGHT) / sizeof(KW_NIGHT[0]))];
    default: return nullptr;                    // 1 上午 / 3 下午：随机版
  }
}

static int utf8Len(const char* s)
{
  int n = 0;
  for (const char* p = s; p && *p; n++) {
    uint8_t c = (uint8_t)*p;
    p += (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2 : ((c & 0xF0) == 0xE0) ? 3 : 4;
  }
  return n;
}

// Set by the .ino to quoteDrawable(): fetched verse is only accepted when the
// baked fonts can draw every one of its characters.
// 链接和 emoji 一律不收：屏上是 1bpp 黑白，emoji 只会缺字，链接更是垃圾
static bool badQuoteText(const String& s)
{
  const char* q = s.c_str();
  size_t n = s.length();
  for (size_t i = 0; i + 3 < n; i++)
    if (!strncmp(q + i, "http", 4) || !strncmp(q + i, "www.", 4)) return true;

  const char* p = q;
  for (;;) {
    uint32_t cp = cpDecode(p);
    if (!cp) break;
    if (cp >= 0x1F000 && cp <= 0x1FAFF) return true;   // emoji 主体
    if (cp >= 0x2600 && cp <= 0x27BF) return true;     // 杂项符号 / 装饰符
    if (cp >= 0x2B00 && cp <= 0x2BFF) return true;     // 箭头、星星
    if (cp == 0xFE0F || cp == 0x200D) return true;     // 变体选择符 / ZWJ
  }
  return false;
}

bool (*gQuoteOk)(const char*) = nullptr;

// Defined in sd75.h: /sd/quotes/<slot>.txt + /sd/quotes/cache.txt
int quoteSlot(int hour);
bool sdQuote(int slot, String& out);
bool quoteCacheGet(int slot, int stamp, String& msg, String& src);
void quoteCachePut(int slot, int stamp, const String& msg, const String& src);
void quoteCacheQueue(int slot, int stamp, const String& msg, const String& src);
void quoteCacheFlush();

// 语录库里的多行长诗、大段散文先压平：换行直接丢掉，长过 44 字就不要
static void flatCopy(String& dst, const char* s)
{
  dst = "";
  for (const char* p = s; *p; p++) {
    if (*p == '\r' || *p == '\n') continue;
    dst += *p;
  }
}

static bool fetchYiyanOnce(int slot, String& out, String& src)
{
  if (!cfg.apihz_id[0] || !cfg.apihz_key[0]) return false;
  struct tm tmv;
  time_t nowSec = time(nullptr);
  localtime_r(&nowSec, &tmv);
  const char* words = kwForSlot(slot, tmv.tm_yday);
  String url = String("https://cn.apihz.cn/api/yiyan/") + (words ? "ssapi.php" : "api.php");
  url += "?id=";  url += cfg.apihz_id;
  url += "&key="; url += cfg.apihz_key;
  if (words) { url += "&words="; url += urlEnc(words); }
  Serial.printf("quote[kw] slot=%d word=%s\n", slot, words ? words : "(random)");
  String body;
  if (!httpGet(url.c_str(), body, nullptr, 10000)) { Serial.println("quote[api] http fail"); return false; }
  JsonDocument doc;
  if (deserializeJson(doc, body)) { Serial.println("quote[api] json fail"); return false; }
  int code = doc["code"] | -1;
  if (code != 200) { Serial.printf("quote[api] code=%d %s\n", code, (const char*)(doc["msg"] | "?")); return false; }
  const char* m  = doc["msg"] | "";
  const char* ly = doc["ly"]  | "";
  if (!m || !*m) return false;
  String clean;
  flatCopy(clean, m);
  if (!clean.length()) return false;
  int nchar = utf8Len(clean.c_str());
  if (nchar > 44) { Serial.printf("quote[api] too long(%.16s)\n", clean.c_str()); return false; }
  if (badQuoteText(clean)) { Serial.printf("quote[api] link/emoji(%.16s)\n", clean.c_str()); return false; }
  if ((!ly || !*ly) && nchar < 10) { Serial.printf("quote[api] no src, too short(%.16s)\n", clean.c_str()); return false; }
  if (gQuoteOk && !gQuoteOk(clean.c_str())) { Serial.printf("quote[api] reject glyph %.16s\n", clean.c_str()); return false; }
  out = clean;
  flatCopy(src, ly);
  return true;
}

// 合格即收：正文已过长度 / emoji / 链接 / 字形四关，出处有就算加分，没有也不再重试
static bool fetchYiyan(int slot, String& out, String& src)
{
  for (int i = 0; i < 3; i++) {
    String m, l;
    if (!fetchYiyanOnce(slot, m, l)) continue;     // HTTP / JSON / 不合格 -> 再抽一次
    out = m;
    src = l;
    return true;
  }
  return false;
}

static int gQuoteSlot = -1;
void quoteForget() { gQuoteSlot = -1; }

bool fetchQuote(String& out, String* srcOut = nullptr)
{
  struct tm tmv;
  time_t nowSec = time(nullptr);
  localtime_r(&nowSec, &tmv);
  int slot = quoteSlot(tmv.tm_hour);
  if (gQuoteSlot == slot && out.length()) return true;

  int stamp = (tmv.tm_year + 1900) * 10000 + (tmv.tm_mon + 1) * 100 + tmv.tm_mday;
  String src;

  if (quoteCacheGet(slot, stamp, out, src)) {          // 同一天同一时段只取一次
    gQuoteSlot = slot;
    if (srcOut) *srcOut = src;
    Serial.printf("quote[cache] %s\n", out.c_str());
    return true;
  }

  bool got = fetchYiyan(slot, out, src);
  if (got) {
    quoteCacheQueue(slot, stamp, out, src);
    gQuoteSlot = slot;
    if (srcOut) *srcOut = src;
    Serial.printf("quote[api%s] %s\n", src.length() ? "+ly" : "", out.c_str());
    return true;
  }

  if (sdQuote(slot, out)) {
    gQuoteSlot = slot;
    if (srcOut) *srcOut = "";
    Serial.printf("quote[sd] %s\n", out.c_str());
    return true;
  }

  String body;
  for (int attempt = 0; attempt < 3 && !got; attempt++) {
    if (!httpGet("https://v2.jinrishici.com/one.json", body, nullptr, 9000)) break;
    JsonDocument doc;
    if (deserializeJson(doc, body)) continue;
    const char* c = doc["data"]["content"] | (const char*)"";
    if (!c || !*c || strlen(c) >= 160) continue;
    if (gQuoteOk && !gQuoteOk(c)) continue;
    out = c; got = true;
  }
  if (!got && httpGet("https://v.api.aa1.cn/api/time-tx/index.php", body, nullptr, 8000)) {
    JsonDocument doc;
    if (!deserializeJson(doc, body)) {
      const char* q = doc["nxyj"] | (const char*)"";
      if (q && *q && strlen(q) < 200) { out = q; got = true; }
    }
  }
  if (!got) out = LOCAL_QUOTES[random(0, 5)];
  gQuoteSlot = slot;
  if (srcOut) *srcOut = "";
  Serial.printf("quote[%s] %s\n", got ? "net" : "local", out.c_str());
  return got;
}






// ---------------------------------------------------------------- market tiles
// Six-cell market board: 上证 / 深证 / 沪深300 / 黄金(COMEX) / 白银(COMEX) / 比特币(OKX).
// A-share indexes are live only inside the two sessions; COMEX works on weekdays;
// BTC never closes.  When an instrument is closed the cell shows its 30-day K
// instead of the intraday line.
enum { TS_IDX = 0, TS_OKX = 1, TS_YF = 2 };
enum { TF_ASHARE = 0, TF_FUT = 1, TF_24X7 = 2 };

struct MktTile {
  char name[20];                        // 4 个汉字 = 12 B，留足余量
  float prev, price, hi, lo, pct;
  float pts[288];                       // 分时
  float ko[30], kh[30], kl[30], kc[30]; // 30 日 K
  int n, kn;
  uint8_t dec, family;
  bool isK;
  uint32_t gotMs;
};

struct TileSpec { uint8_t src, family, dec; const char* code; };

// Yahoo 的 GC=F / SI=F 是 COMEX 主力连续；URL 里 = 必须转义
static const TileSpec TILE_SPEC[6] = {
  {TS_IDX, TF_ASHARE, 2, "sh000001"},
  {TS_IDX, TF_ASHARE, 2, "sz399001"},
  {TS_IDX, TF_ASHARE, 2, "sh000300"},
  {TS_YF,  TF_FUT,    2, "GC%3DF"},
  {TS_YF,  TF_FUT,    2, "SI%3DF"},
  {TS_OKX, TF_24X7,   0, "BTC-USDT"},
};
static const char* TILE_NAMES[6] = {"上证指数", "深证成指", "沪深300", "黄金", "白银", "比特币"};

static bool gForceLive = false;      // 串口 'm' 打开：忽略交易时段，全部走实时数据（自测用）

static bool tileOpen(uint8_t family, const struct tm& now)
{
  if (gForceLive) return true;
  if (family == TF_24X7) return true;
  if (now.tm_wday == 0 || now.tm_wday == 6) return false;
  if (family == TF_FUT) return true;                 // COMEX 工作日近似全天
  int hm = now.tm_hour * 60 + now.tm_min;
  return (hm >= 570 && hm <= 690) || (hm >= 780 && hm <= 900);   // 9:30-11:30 / 13:00-15:00
}

static void tileFinishK(MktTile& t)
{
  t.isK = true;
  t.n = 0;
  t.prev = t.kc[t.kn - 2];
  t.price = t.kc[t.kn - 1];
  t.hi = t.kh[t.kn - 1];
  t.lo = t.kl[t.kn - 1];
  t.pct = t.prev > 0 ? (t.price - t.prev) / t.prev * 100.0f : 0;
}

// ---------------------------------------------------------------- tencent index
static bool tileIdxMinute(MktTile& t, const char* code)
{
  JsonDocument doc;
  if (!httpJson((String("https://web.ifzq.gtimg.cn/appstock/app/minute/query?code=") + code).c_str(), doc)) return false;
  JsonVariant d = doc["data"][code];
  if (d.isNull()) return false;

  t.n = 0;
  JsonArray pts = d["data"]["data"].as<JsonArray>();     // bind first: iterating a temporary trips -Wdangling-reference
  for (JsonVariant v : pts) {
    const char* s = v.as<const char*>();
    if (!s) continue;
    const char* sp = strchr(s, ' ');
    if (!sp) continue;
    if (t.n < 288) t.pts[t.n++] = atof(sp + 1);
  }
  JsonArray q = d["qt"][code].as<JsonArray>();
  if (t.n < 2 || q.size() < 35) return false;
  t.prev = q[4].as<float>();
  t.price = q[3].as<float>();
  t.hi = q[33].as<float>();
  t.lo = q[34].as<float>();
  t.pct = q[32].as<float>();
  t.isK = false; t.kn = 0;
  return t.prev > 0;
}

static bool tileIdxDaily(MktTile& t, const char* code)
{
  JsonDocument doc;
  if (!httpJson((String("https://web.ifzq.gtimg.cn/appstock/app/fqkline/get?param=") + code +
                 ",day,,,30,qfq").c_str(), doc)) return false;
  JsonArray arr = doc["data"][code]["day"].as<JsonArray>();
  if (arr.isNull()) arr = doc["data"][code]["qfqday"].as<JsonArray>();
  if (arr.isNull()) return false;

  t.kn = 0;
  for (JsonVariant v : arr) {
    JsonArray r = v.as<JsonArray>();
    if (r.size() < 5 || t.kn >= 30) continue;
    t.ko[t.kn] = r[1].as<float>();
    t.kc[t.kn] = r[2].as<float>();
    t.kh[t.kn] = r[3].as<float>();
    t.kl[t.kn] = r[4].as<float>();
    t.kn++;
  }
  if (t.kn < 3) return false;
  tileFinishK(t);
  return true;
}

// ---------------------------------------------------------------- okx
// 手工扫描 [[...],[...]]：OKX 一次给 240 根 5m 线约 34 KB，建 JSON 树太占内存
static bool tileOkx(MktTile& t, const char* inst, bool daily)
{
  String url = String("https://www.okx.com/api/v5/market/candles?instId=") + inst +
               (daily ? "&bar=1D&limit=30" : "&bar=5m&limit=240");
  String body;
  if (!httpGet(url.c_str(), body, nullptr, 15000)) return false;

  int p = body.indexOf("\"data\":[");
  if (p < 0) return false;
  p += 8;
  int cnt = 0, lim = daily ? 30 : 240;
  static float co[288], ch[288], cl[288], cc[288];      // 静态，避免 1.6 KB 栈数组
  while (cnt < lim) {
    int a = body.indexOf('[', (cnt == 0) ? p + 1 : p);
    if (a < 0) break;
    int b = body.indexOf(']', a);
    if (b < 0) break;
    String seg = body.substring(a + 1, b);
    float v[5];
    int k = 0, from = 0;
    while (k < 5) {
      int q1 = seg.indexOf('"', from);
      if (q1 < 0) break;
      int q2 = seg.indexOf('"', q1 + 1);
      if (q2 < 0) break;
      if (k >= 1) v[k] = seg.substring(q1 + 1, q2).toFloat();
      k++; from = q2 + 1;
    }
    if (k >= 5) { co[cnt] = v[1]; ch[cnt] = v[2]; cl[cnt] = v[3]; cc[cnt] = v[4]; cnt++; }
    p = b + 1;
  }
  if (cnt < 3) return false;

  t.n = 0; t.kn = 0;
  if (daily) {
    for (int i = cnt - 1; i >= 0 && t.kn < 30; i--) {
      t.ko[t.kn] = co[i]; t.kh[t.kn] = ch[i]; t.kl[t.kn] = cl[i]; t.kc[t.kn] = cc[i];
      t.kn++;
    }
    tileFinishK(t);
  } else {
    for (int i = cnt - 1; i >= 0; i--) t.pts[t.n++] = cc[i];   // 最新在前 -> 正序
    t.prev = co[cnt - 1];                                      // 24 小时前那根开盘
    t.price = cc[0];
    t.hi = ch[0]; t.lo = cl[0];
    for (int i = 0; i < cnt; i++) {
      if (ch[i] > t.hi) t.hi = ch[i];
      if (cl[i] < t.lo) t.lo = cl[i];
    }
    t.pct = t.prev > 0 ? (t.price - t.prev) / t.prev * 100.0f : 0;
    t.isK = false;
  }
  return true;
}

// ---------------------------------------------------------------- yahoo (COMEX)
static bool tileYfMinute(MktTile& t, const char* sym)
{
  String url = String("https://query1.finance.yahoo.com/v8/finance/chart/") + sym + "?range=1d&interval=5m";
  JsonDocument doc, f;
  JsonObject fr = f.to<JsonObject>();
  fr["chart"]["result"][0]["meta"]["regularMarketPrice"] = true;
  fr["chart"]["result"][0]["meta"]["chartPreviousClose"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["high"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["low"] = true;
  if (!httpJsonF(url.c_str(), doc, f)) return false;

  JsonObject r = doc["chart"]["result"][0];
  JsonObject q = r["indicators"]["quote"][0];
  if (q.isNull()) return false;

  t.n = 0;
  JsonArray cl = q["close"].as<JsonArray>();
  for (JsonVariant v : cl)
    if (!v.isNull() && t.n < 288) t.pts[t.n++] = v.as<float>();
  if (t.n < 2) return false;

  t.prev = r["meta"]["chartPreviousClose"].as<float>();
  t.price = r["meta"]["regularMarketPrice"].as<float>();
  if (t.price <= 0) t.price = t.pts[t.n - 1];
  t.hi = t.pts[0]; t.lo = t.pts[0];
  JsonArray hi = q["high"].as<JsonArray>();
  JsonArray lo = q["low"].as<JsonArray>();
  for (JsonVariant v : hi) {
    if (v.isNull()) continue;
    float x = v.as<float>();
    if (x > t.hi) t.hi = x;
  }
  for (JsonVariant v : lo) {
    if (v.isNull()) continue;
    float x = v.as<float>();
    if (x < t.lo) t.lo = x;
  }
  if (t.prev <= 0) t.prev = t.pts[0];
  if (t.prev <= 0) return false;                 // 首根也是空值：算 pct 会除零，直接当这次失败
  t.pct = (t.price - t.prev) / t.prev * 100.0f;
  t.isK = false; t.kn = 0;
  return true;
}

static bool tileYfDaily(MktTile& t, const char* sym)
{
  String url = String("https://query1.finance.yahoo.com/v8/finance/chart/") + sym + "?range=3mo&interval=1d";
  JsonDocument doc, f;
  JsonObject fr = f.to<JsonObject>();
  fr["chart"]["result"][0]["indicators"]["quote"][0]["open"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["high"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["low"] = true;
  fr["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;
  if (!httpJsonF(url.c_str(), doc, f)) return false;

  JsonObject q = doc["chart"]["result"][0]["indicators"]["quote"][0];
  if (q.isNull()) return false;
  JsonArray ao = q["open"].as<JsonArray>(), ah = q["high"].as<JsonArray>();
  JsonArray al = q["low"].as<JsonArray>(),  ac = q["close"].as<JsonArray>();

  int total = min(min(ao.size(), ah.size()), min(al.size(), ac.size()));
  float o[70], h[70], l[70], c[70];
  int got = 0;
  for (int i = 0; i < total && got < 70; i++) {
    if (ao[i].isNull() || ah[i].isNull() || al[i].isNull() || ac[i].isNull()) continue;
    o[got] = ao[i].as<float>(); h[got] = ah[i].as<float>();
    l[got] = al[i].as<float>(); c[got] = ac[i].as<float>();
    got++;
  }
  if (got < 3) return false;

  int from = got > 30 ? got - 30 : 0;
  t.kn = 0;
  for (int i = from; i < got; i++) {
    t.ko[t.kn] = o[i]; t.kh[t.kn] = h[i]; t.kl[t.kn] = l[i]; t.kc[t.kn] = c[i];
    t.kn++;
  }
  if (t.kn < 3) return false;
  tileFinishK(t);
  return true;
}

// ---------------------------------------------------------------- refresh
static int marketTilesRefresh(MktTile* tiles, int n, const struct tm& now)
{
  int done = 0;
  for (int i = 0; i < n; i++) {
    const TileSpec& sp = TILE_SPEC[i];
    MktTile& t = tiles[i];
    snprintf(t.name, sizeof(t.name), "%s", TILE_NAMES[i]);
    t.dec = sp.dec;
    t.family = sp.family;

    bool live = tileOpen(sp.family, now);
    if (!live && t.isK && t.kn > 2 && millis() - t.gotMs < 1800000UL) { done++; continue; }

    bool got = false;
    if (sp.src == TS_IDX) got = live ? tileIdxMinute(t, sp.code) : tileIdxDaily(t, sp.code);
    else if (sp.src == TS_OKX) got = tileOkx(t, sp.code, !live);
    else got = live ? tileYfMinute(t, sp.code) : tileYfDaily(t, sp.code);

    Serial.printf("tile %s %s %s n=%d\n", t.name, live ? "line" : "K",
                  got ? "ok" : "fail", live ? t.n : t.kn);
    if (got) { t.gotMs = millis(); done++; }
    beat();
  }
  return done;
}

