// SD card on the HW-203 breakout: dedicated SPI bus (HSPI/SPI3), 40 MHz,
// so the e-paper keeps FSPI/SPI2 to itself. Core patch: the 25 MHz clamp in
// SD's sd_diskio.cpp is raised to 50 MHz, otherwise SD.begin(..., 40000000)
// silently runs at 25 MHz.
#pragma once
#include <SD.h>
#include <SPI.h>
#include <esp_system.h>
#include <HTTPClient.h>

#define SD_CS    21
#define SD_SCK   47
#define SD_MOSI  42   // 48 让给板载 WS2812（原 MOSI 在 48，与 RGB 灯同脚）
#define SD_MISO  14
#define SD_FREQ  25000000UL   // 40 MHz 超这张卡的稳定区；10/25 MHz 实测都还有偶发读失败，先取 25
#define SD_LOG   "/boot.log"
#define SD_LOG1  "/boot.log.1"
#define SD_LOG_MAX  (64UL * 1024UL)    // rotate at 64 KB, two generations = 128 KB cap

SPIClass sdSPI(HSPI);
bool sdOk = false;

static const char* sdResetName()
{
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "poweron";
    case ESP_RST_SW:       return "sw";
    case ESP_RST_PANIC:    return "panic";
    case ESP_RST_INT_WDT:  return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT:      return "wdt";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP:return "deepsleep";
    default:               return "other";
  }
}

// Two-file ring: /boot.log grows to 256 KB, then replaces the previous
// /boot.log.1. Worst case on card is 512 KB, ~20 days at 22 KB/day.
// 日志用一条常开句柄：以前每写一行都 open/close，每次都要重走 FAT 查找。
static File gLogF;
static bool gLogFOpen = false;
static const char* gLogPath = nullptr;     // 句柄当前指向哪个文件：路径变了必须重开
static uint32_t gLogBytes = 0;             // 本地累计字节，代替每 16 行去开文件量一次长度

static void sdLogClose()
{
  if (gLogFOpen) { gLogF.close(); gLogFOpen = false; }
  gLogPath = nullptr;
}

static void sdRotate()
{
  sdLogClose();
  gLogBytes = 0;
  if (!SD.exists(SD_LOG)) return;
  File f = SD.open(SD_LOG, FILE_READ);
  if (!f) return;
  size_t sz = f.size();
  f.close();
  if (sz < SD_LOG_MAX) return;
  SD.remove(SD_LOG1);
  bool ok = SD.rename(SD_LOG, SD_LOG1);
  Serial.printf("sd: rotate %lu KB -> boot.log.1 %s\n", (unsigned long)(sz / 1024),
                ok ? "ok" : "FAIL");
}

static bool sdWriteLine(const char* path, const char* s)
{
  if (!sdOk) return false;
  if (!gLogFOpen || gLogPath != path) {     // 换路径就换句柄，不然会静默写进上一个文件
    sdLogClose();
    gLogF = SD.open(path, FILE_APPEND);
    if (!gLogF) return false;
    gLogFOpen = true;
    gLogPath = path;
    gLogBytes = (uint32_t)gLogF.size();
  }
  size_t n = strlen(s);
  size_t w = gLogF.write((const uint8_t*)s, n);
  gLogF.flush();
  if (w != n) { sdLogClose(); gLogBytes = 0; return false; }
  gLogBytes += (uint32_t)w;
  if (gLogBytes >= SD_LOG_MAX) sdRotate();
  return true;
}

bool sdBoot()
{
  // SD's diskio never configures the bus, the pins have to be bound first.
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  for (int i = 0; i < 4 && !sdOk; i++) {
    sdOk = SD.begin(SD_CS, sdSPI, SD_FREQ);
    if (!sdOk) { delay(150); sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS); }
  }
  if (!sdOk) { Serial.printf("sd: mount failed at %lu MHz\n", (unsigned long)(SD_FREQ / 1000000)); return false; }

  uint64_t mb = SD.cardSize() / (1024ULL * 1024ULL);
  Serial.printf("sd: ok %llu MB %lu MHz\n", mb, (unsigned long)(SD_FREQ / 1000000));

  return true;
}




// ---------------------------------------------------------------------------
// /sd/quotes/<slot>.txt -- one line per sentence, chosen by time of day so the
// page says something that fits the hour instead of a random verse.
// ---------------------------------------------------------------------------
static const char* QT_FILE[6] = {
  "/quotes/morning.txt", "/quotes/forenoon.txt", "/quotes/noon.txt",
  "/quotes/afternoon.txt", "/quotes/evening.txt", "/quotes/night.txt"
};

int quoteSlot(int hour)
{
  if (hour < 5) return 5;                    // 凌晨并进夜间，别被下面的 hour<12 吞掉
  if (hour < 9) return 0;
  if (hour < 12) return 1;
  if (hour < 14) return 2;
  if (hour < 17) return 3;
  if (hour < 21) return 4;
  return 5;
}

bool sdQuote(int slot, String& out)
{
  if (!sdOk || slot < 0 || slot > 5) return false;
  File f = SD.open(QT_FILE[slot], FILE_READ);
  if (!f) return false;
  String all;
  all.reserve(4096);
  while (f.available()) all += (char)f.read();
  f.close();
  if (!all.length()) return false;

  const char* p = all.c_str();
  int n = 0;
  for (const char* q = p; *q; q++) if (*q == '\n') n++;
  if (!n) return false;

  struct tm now;
  time_t tt = time(nullptr);
  localtime_r(&tt, &now);
  int seed = (now.tm_yday * 7 + slot * 3) % n;
  for (int k = 0; k < 4; k++) {
    int idx = (seed + k) % n;
    int line = 0;
    const char* s = p;
    while (line < idx) {
      s = strchr(s, '\n');
      if (!s) break;
      s++; line++;
    }
    if (!s) break;
    const char* e = strchr(s, '\n');
    if (!e) e = s + strlen(s);
    String one = String(s).substring(0, e - s);
    one.trim();
    if (!one.length()) continue;
    if (gQuoteOk && !gQuoteOk(one.c_str())) continue;
    out = one;
    return true;
  }
  return false;
}





// Written after clockSync() so the line carries a real date.
void sdBootLog()
{
  if (!sdOk) return;
  char line[128];
  time_t tt = time(nullptr);
  struct tm now;
  localtime_r(&tt, &now);
  if (now.tm_year > 100)
    snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d boot reset=%s app=%u\n",
             now.tm_year + 1900, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min,
             sdResetName(), (unsigned)ESP.getSketchSize());
  else
    snprintf(line, sizeof(line), "%lus uptime boot reset=%s app=%u\n",
             (unsigned long)(millis() / 1000), sdResetName(), (unsigned)ESP.getSketchSize());
  Serial.printf("sd: log %s\n", sdWriteLine(SD_LOG, line) ? "ok" : "FAIL");
}


void sdLogPage(const char* name, uint32_t pushMs, uint32_t ink)
{
  char line[96];
  snprintf(line, sizeof(line), "%lus page %s push=%lums ink=%lu\n",
           (unsigned long)(millis() / 1000), name, (unsigned long)pushMs, (unsigned long)ink);
  sdWriteLine(SD_LOG, line);
}

void sdDumpLog()
{
  if (!sdOk) { Serial.println("sd: not mounted"); return; }
  for (int g = 0; g < 2; g++) {
    const char* p = g == 0 ? SD_LOG1 : SD_LOG;
    File f = SD.open(p, FILE_READ);
    if (!f) { Serial.printf("sd: %s missing\n", p); continue; }
    Serial.printf("--- %s (%lu KB) ---\n", p, (unsigned long)(f.size() / 1024));
    while (f.available()) Serial.write(f.read());
    f.close();
  }
  Serial.println("--- end ---");
}

// 'K': push the log past the rotation point, then report both generations.
void sdFillLog()
{
  if (!sdOk) { Serial.println("sd: not mounted"); return; }
  uint32_t t0 = millis();
  for (int i = 0; i < 4200; i++) {
    char line[80];
    snprintf(line, sizeof(line), "filler %05d %lus aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n", i,
             (unsigned long)(millis() / 1000));
    sdWriteLine(SD_LOG, line);
  }
  Serial.printf("sd: filler done in %lu ms\n", (unsigned long)(millis() - t0));
  for (int g = 0; g < 2; g++) {
    const char* p = g == 0 ? SD_LOG1 : SD_LOG;
    File f = SD.open(p, FILE_READ);
    if (!f) { Serial.printf("sd: %s missing\n", p); continue; }
    Serial.printf("sd: %s = %lu KB\n", p, (unsigned long)(f.size() / 1024));
    f.close();
  }
}


// 网页“清空日志”：两代一起删，卡上一点不剩
void sdClearLog()
{
  if (!sdOk) return;
  sdLogClose();                 // 常开句柄不关掉，删了文件也还占着簇
  SD.remove(SD_LOG);
  SD.remove(SD_LOG1);
  Serial.println("sd: log cleared");
}


// ---------------------------------------------------------------------------
// /weather.json：上次抓成功的天气快照。断网时先拿它出图，别让天气页空着。
// 存的是“抓取当天为第 0 天”的七日报；读回来按日期差整体左移，星期标签才不会错位。
// ---------------------------------------------------------------------------
bool wxCachePut(const WxData& w)
{
  if (!sdOk || !w.ok) return false;
  struct tm now;
  time_t tt = time(nullptr);
  localtime_r(&tt, &now);
  int ymd = (now.tm_year + 1900) * 10000 + (now.tm_mon + 1) * 100 + now.tm_mday;

  String s;
  s.reserve(1200);
  char b[192];
  snprintf(b, sizeof(b),
           "{\"ymd\":%d,\"t\":%.1f,\"f\":%.1f,\"h\":%d,\"w\":%d,\"p\":%d,\"c\":%d,"
           "\"d\":%d,\"r\":%.1f,\"u\":%.1f,\"pp\":%d,\"aq\":%d,\"sr\":\"%s\",\"ss\":\"%s\",\"day\":[",
           ymd, w.temp, w.feels, w.hum, w.wind, w.pres, w.code, w.isDay, w.rain, w.uv,
           w.pp0, w.aqi, w.sunrise, w.sunset);
  s += b;
  for (int i = 0; i < 7; i++) {
    if (i) s += ',';
    snprintf(b, sizeof(b), "[%d,%.1f,%.1f,%d]", w.day[i].code, w.day[i].hi, w.day[i].lo, w.day[i].pp);
    s += b;
  }
  s += "]}";

  // 先写 .tmp 再改名：写到一半掉电（或掉卡）时，原来的快照还在，不会留下半截 JSON
  if (SD.exists("/weather.tmp")) SD.remove("/weather.tmp");
  File f = SD.open("/weather.tmp", FILE_WRITE);
  if (!f) { Serial.println("sd: weather cache write FAIL"); return false; }
  f.write((const uint8_t*)s.c_str(), s.length());
  f.close();
  if (SD.exists("/weather.json")) SD.remove("/weather.json");
  if (!SD.rename("/weather.tmp", "/weather.json")) { Serial.println("sd: weather cache rename FAIL"); return false; }
  Serial.printf("sd: weather cache %d B saved\n", (int)s.length());
  return true;
}

bool wxCacheGet(WxData& w)
{
  if (!sdOk || !SD.exists("/weather.json")) return false;
  File f = SD.open("/weather.json", FILE_READ);
  if (!f) return false;
  String s;
  s.reserve(1200);
  while (f.available()) s += (char)f.read();
  f.close();

  JsonDocument doc;
  if (deserializeJson(doc, s)) { Serial.println("sd: weather cache parse FAIL"); return false; }
  JsonArray d = doc["day"].as<JsonArray>();
  if (d.isNull() || d.size() < 7) return false;

  struct tm now;
  time_t tt = time(nullptr);
  localtime_r(&tt, &now);
  int today = (now.tm_year + 1900) * 10000 + (now.tm_mon + 1) * 100 + now.tm_mday;
  int ymd = doc["ymd"] | 0;
  struct tm a = {0}, nb = {0};
  a.tm_year  = ymd / 10000 - 1900;  a.tm_mon  = (ymd / 100 % 100) - 1;  a.tm_mday  = ymd % 100;     a.tm_hour  = 12;
  nb.tm_year = today / 10000 - 1900; nb.tm_mon = (today / 100 % 100) - 1; nb.tm_mday = today % 100; nb.tm_hour = 12;
  int delta = (int)((mktime(&nb) - mktime(&a)) / 86400);
  if (delta < 0 || delta > 6) { Serial.printf("sd: weather cache stale %d d\n", delta); return false; }

  w.temp = doc["t"].as<float>();
  w.feels = doc["f"].as<float>();
  w.hum  = doc["h"] | 0;
  w.wind = doc["w"] | 0;
  w.pres = doc["p"] | 0;
  w.code = doc["c"] | 0;
  w.isDay = doc["d"] | 0;
  w.rain = doc["r"].as<float>();
  w.uv   = doc["u"].as<float>();
  w.aqi  = doc["aq"] | -1;
  const char* sr = doc["sr"] | "--:--";
  const char* ss = doc["ss"] | "--:--";
  snprintf(w.sunrise, sizeof(w.sunrise), "%s", sr);
  snprintf(w.sunset,  sizeof(w.sunset),  "%s", ss);

  for (int i = 0; i < 7; i++) {
    int k = i + delta; if (k > 6) k = 6;          // 差几天就左移几天，末尾沿用最后一天
    JsonArray r = d[k].as<JsonArray>();
    w.day[i].code = r[0] | 0;
    w.day[i].hi = r[1].as<float>();
    w.day[i].lo = r[2].as<float>();
    w.day[i].pp = r[3] | 0;
  }
  w.pp0 = w.day[0].pp;
  w.ok = true;
  Serial.printf("sd: weather cache used (delta=%dd, %d-%.1f°C)\n", delta, w.code, w.temp);
  return true;
}


// ---------------------------------------------------------------------------
// /sd/quotes/cache.txt -- 接口取回来的句子，一行一条 "yyyymmdd|slot|msg|src"
// 同一天同一时段只取一次：翻页循环、重启、预渲染都不会再打接口。
// 只留最近 8 条，文件封顶几十字节一行。
// ---------------------------------------------------------------------------
bool quoteCacheGet(int slot, int stamp, String& msg, String& src)
{
  if (!sdOk) return false;
  File f = SD.open("/quotes/cache.txt", FILE_READ);
  if (!f) return false;
  String all;
  while (f.available()) all += (char)f.read();
  f.close();
  int start = 0;
  while (start < (int)all.length()) {
    int end = all.indexOf('\n', start);
    if (end < 0) end = all.length();
    String line = all.substring(start, end);
    int p1 = line.indexOf('|'), p2 = line.indexOf('|', p1 + 1), p3 = line.indexOf('|', p2 + 1);
    if (p1 > 0 && p2 > p1 && p3 > p2) {
      if (line.substring(0, p1).toInt() == stamp && line.substring(p1 + 1, p2).toInt() == slot) {
        msg = line.substring(p2 + 1, p3);
        src = line.substring(p3 + 1);
        return msg.length() > 0;
      }
    }
    start = end + 1;
  }
  return false;
}

void quoteCachePut(int slot, int stamp, const String& msg, const String& src)
{
  if (!sdOk || !msg.length()) return;
  String all;
  if (SD.exists("/quotes/cache.txt")) {
    File f = SD.open("/quotes/cache.txt", FILE_READ);
    if (f) { while (f.available()) all += (char)f.read(); f.close(); }
  }
  String keep;
  int start = 0, lines = 0;
  while (start < (int)all.length() && lines < 8) {
    int end = all.indexOf('\n', start);
    if (end < 0) end = all.length();
    String line = all.substring(start, end);
    int p1 = line.indexOf('|'), p2 = line.indexOf('|', p1 + 1);
    if (p1 > 0 && p2 > p1) {
      int s = line.substring(0, p1).toInt(), sl = line.substring(p1 + 1, p2).toInt();
      if (!(s == stamp && sl == slot)) { keep += line; keep += '\n'; lines++; }
    }
    start = end + 1;
  }
  char head[32];
  snprintf(head, sizeof(head), "%d|%d|", stamp, slot);
  keep += head; keep += msg; keep += '|'; keep += src; keep += '\n';
  SD.remove("/quotes/cache.txt");
  File w = SD.open("/quotes/cache.txt", FILE_WRITE);
  if (!w) { Serial.println("sd: quote cache write FAIL"); return; }
  w.write((const uint8_t*)keep.c_str(), keep.length());
  w.close();
  Serial.printf("sd: quote cache %d|%d saved\n", stamp, slot);
}


// 写卡会打断正在进行的字形读盘（HW SPI 共用），所以缓存不立刻落盘：
// 先排队，等这一页推完屏再写。
static int    gQCStamp = 0, gQCSlot = -1;
static String gQCMsg, gQCSrc;

void quoteCacheQueue(int slot, int stamp, const String& msg, const String& src)
{
  gQCStamp = stamp; gQCSlot = slot; gQCMsg = msg; gQCSrc = src;
}

void quoteCacheFlush()
{
  if (gQCSlot < 0 || !gQCMsg.length()) return;
  quoteCachePut(gQCSlot, gQCStamp, gQCMsg, gQCSrc);
  gQCSlot = -1; gQCMsg = ""; gQCSrc = "";
}
