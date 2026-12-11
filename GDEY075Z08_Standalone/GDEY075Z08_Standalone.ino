// GDEY075Z08 7.5" tri-colour panel, standalone: the six-page PC carousel now
// runs entirely on the ESP32-S3 (WiFi + NTP + free data sources + local rendering),
// with the same page order, the same layout and the same refresh recipe:
// white b/w flush -> page draw, 60 s partial refresh of the clock window only,
// and one tri-colour white flush at the start of every round.
#include <WiFi.h>
#include <time.h>
#include <esp_partition.h>

#include "config75.h"
#include "gfx75.h"
#include "panel75.h"
#include "net75.h"
#include "lunar.h"
#include "fest_solar.h"
#include "pages75.h"
#include "sd75.h"
#include "img75.h"
#include "bootmsg.h"
#include "led75.h"

static const int PAGE_COUNT = 7;
static const int PAGE_IMG = 6;          // 最后一页 = SD 图片页（24 档灰）
static const uint32_t WEATHER_TTL = 600000;
static const char* PAGE_NAMES[PAGE_COUNT] = {"weather", "calendar", "market", "countdown", "daily", "global", "image"};

static WxData wx;
static MktTile mktTiles[6];
static int tileN = 6;
static NewsRow news[9];
static int newsN = 0;
static const char* newsSrc = "暂无来源";
static String quote, quoteSrc;
static uint32_t lastWx = 0;
static bool wxFresh = false;        // 本次开机是否联网抓到过（false = 屏上是卡上快照）
static uint32_t wxFailAt = 0;
static int page = 0;
// 屏上此刻真正是哪一页。page 在预渲染时会被临时改成下一页（整页画进 planeAlt 用），
// 网页读 page 会看到几秒钟的假页号，所以对外只报这个。
static volatile int gPageVis = 0;
// ---------------------------------------------------------------- 请求通道
// 网页/串口 → appTask 的请求全部走这一个入口。以前散成三个裸标志：
//   skipWait   —— 同时表示“跳页”“重画这一页”“模式切换让位”“参数改了重画”四件事；
//   gImgNow    —— 相框“立刻出一张”；
//   gModeFlush —— 切模式后整屏全刷。
// 谁清了谁没清全靠注释记，点播那次“点了没反应”就是这一团的直接后果。
struct CmdQ {
  volatile int  jump   = 0;        // 0 = 无；1..PAGE_COUNT = 跳到第 n 页
  volatile bool redraw = false;    // 重画当前页（不换页）
  volatile bool imgNow = false;    // 相框：立刻出一张
  volatile bool modeFlush = false; // 切模式后整屏全刷一次
  volatile bool flushing  = false; // 全刷进行中（网页显示“整屏全刷中”）
  inline void askJump(int n) { jump = n; }
  inline void askRedraw()    { redraw = true; }
  inline bool pending() const { return jump || redraw; }   // 停在某处时“该走了”
};
CmdQ gCmd;
static void dropPrefetch();          // 定义在后面（预渲染那一节），串口/网页都要能作废旧帧

// Clock window the PC refreshed every minute: x 656..784, y 0..58.
static const int CLK_X = 656, CLK_Y = 0, CLK_W = 128, CLK_H = 58;

// ---------------------------------------------------------------- watchdog
// A blocked TLS socket or a never-deasserting BUSY can freeze the loop forever;
// gBeat stops moving then, and this task restarts the board instead of leaving
// a dead screen. 90 s covers the worst normal case (25 s tri-colour flush +
// 28 s network budget).
static const uint32_t WD_STALL_SECS = 90;
static void wdTask(void*)
{
  uint32_t last = 0, stall = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(2000));
    if (gBeat != last) { last = gBeat; stall = 0; }
    else {
      stall += 2;
      if (stall >= WD_STALL_SECS) {
        Serial.printf("WATCHDOG: loop stalled %lus, restarting\n", (unsigned long)stall);
        Serial.flush();
        delay(20);
        esp_restart();
      }
    }
  }
}

static uint32_t blackPixels()
{
  uint32_t n = 0;
  for (size_t i = 0; i < PLANE_BYTES; i++) n += 8 - __builtin_popcount((unsigned)planeBW[i]);
  return n;
}

// 首屏文字是烤进固件的一张小位图（bootmsg.h，微软雅黑 30 px），
// 不经过 SD 也不经过 FreeType：卡没插、字库没开，这句“正在连接网络”照样出。
static void bootMsg(int cx, int topY)
{
  int x0 = cx - BOOT_MSG_W / 2;
  for (int r = 0; r < BOOT_MSG_H; r++)
    for (int cb = 0; cb < BOOT_MSG_RB; cb++) {
      uint8_t v = pgm_read_byte(&BOOT_MSG_BM[r * BOOT_MSG_RB + cb]);
      if (!v) continue;
      for (int b = 0; b < 8; b++)
        if (v & (0x80 >> b)) {
          int xx = cb * 8 + b;
          if (xx < BOOT_MSG_W) setPx(x0 + xx, topY + r, CB);
        }
    }
}

static void splash()
{
  canvasClear(CW);
  bootMsg(400, 200);
  Serial.printf("splash ink=%lu %dx%d\n", (unsigned long)blackPixels(), BOOT_MSG_W, BOOT_MSG_H);
  panelShowBW();
}

static void pollSerial()
{
  while (Serial.available()) {
    int c = Serial.read();
    if (c == 'n' || c == 'N') gCmd.askRedraw();
    else if (c == 'p') {                      // p<n>: jump to page n for a frame dump
      int v = Serial.parseInt();
      if (v >= 1 && v <= PAGE_COUNT) gCmd.askJump(v);
    }
    else if (c == 'R' || c == 'r') {          // 恢复出厂：配置只在卡上，删了它重启
      bool ok = cfgFactoryReset();
      Serial.printf("factory reset: %s, restarting\n", ok ? "ok" : "fail");
      delay(200);
      ESP.restart();
    }
    else if (c == 'B' || c == 'b') sdDumpLog();        // print /boot.log and .1
    else if (c == 'M' || c == 'm') {                    // toggle "always live" for the market tiles
      gForceLive = !gForceLive;
      Serial.printf("forceLive=%d\n", (int)gForceLive);
    }
    else if (c == 'K' || c == 'k') sdFillLog();        // force a log rotation
    else if (c == 'Q' || c == 'q') {                   // 清金句缓存；下次进金句页重新取（不在串口线程里拉网）
      if (SD.exists("/quotes/cache.txt")) SD.remove("/quotes/cache.txt");
      quoteForget();
      dropPrefetch();
      Serial.println("quote: cache cleared");
    }
    else if (c == 'L') {                              // L<r>,<g>,<b>: 手动定色，例如 L255,0,0
      int r = Serial.parseInt(), g = Serial.parseInt(), b = Serial.parseInt();
      ledManualColor((uint8_t)constrain(r, 0, 255), (uint8_t)constrain(g, 0, 255), (uint8_t)constrain(b, 0, 255));
      Serial.printf("led=%d,%d,%d (manual)\n", r, g, b);
    }
    else if (c == 'l') {                              // l: 交回状态灯（在线色轮/断网红）
      ledAutoReq();
      Serial.println("led=status");
    }
    else if (c == 'G') {                              // G<n>: 彩虹渐变 n 秒（默认 6），20 fps
      int s = Serial.parseInt();
      if (s <= 0 || s > 60) s = 6;
      Serial.printf("led: rainbow %ds\n", s);
      ledRainbow((uint16_t)(s * 1000));
      Serial.println("led: rainbow done");
    }
    else if (c == 'V') {                              // V<n>: 临时改灯的总亮度 0..255（默认 55）
      int v = Serial.parseInt();
      if (v >= 0 && v <= 255) { gLedBright = (uint8_t)v; gLedRefreshReq = true; Serial.printf("led bright=%d\n", v); }
    }
    else if (c == 'T') {                              // T<n>: 临时改翻页间隔（秒），不落盘
      int v = Serial.parseInt();
      if (v > 0) { cfg.turn = v; gCmd.askRedraw(); Serial.printf("turn=%u\n", (unsigned)cfg.turn); }
    }
  }
}

// 两次联网尝试（各 6 s 上限）；都失败就退到卡上上次成功的快照，别把首屏拖成 30 s。
// 返回 true 表示拿到的是联网新数据，false 表示只有旧快照（下一次进天气页还要再试）。
static bool fetchWeatherRetry()
{
  for (int i = 0; i < 2; i++) {
    if (fetchWeather(wx)) {
      wxCachePut(wx);
      return true;
    }
    Serial.printf("weather retry %d\n", i + 1);
  }
  if (!wx.ok) wxCacheGet(wx);
  Serial.println("wx: fallback to cached snapshot");
  return false;
}

// Only the clock box is re-rendered, then pushed as a partial refresh (1.5-2 s).
// The wipe must stop above the header rule (now at y = HDR_RULE), otherwise every
// minute tick erases a 128 px gap in the line; the rule is re-struck as a guard.
static const int HDR_RULE = 50;
static int gClockMin = -1;                  // 屏上时钟现在是哪一分钟（-1 = 未知）

static void clockTick(const struct tm& t)
{
  gLedPaused = true;                          // 局部刷新也走 SPI，灯停一下
  int wipeH = HDR_RULE - CLK_Y;               // 0..49, rule row untouched
  fillRect(CLK_X, CLK_Y - gDy, CLK_W, wipeH, CW);
  char buf[12];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  drawText(784, 2 - gDy, buf, F48B, CB, 2);
  hLine(CLK_X, 784, HDR_RULE - gDy, CB, 1);   // re-strike the missing piece

  panelShowClock(CLK_X, CLK_Y, CLK_W, CLK_H);
  gLedPaused = false;
  gClockMin = t.tm_hour * 60 + t.tm_min;      // 记下屏上现在是哪一分钟，别再按 60 s 盲刷
}

static void drawPage(Env& e)
{
  switch (page) {
    case 0: pageWeather(e); break;
    case 1: pageCalendar(e); break;
    case 2: pageMarket(e); break;
    case 3: pageCountdown(e); break;
    case 4: pageDaily(e); break;
    case 5: pageGlobal(e); break;
    case PAGE_IMG: break;          // 图片页自己推屏（清场+24 遍），不走这块平面
  }
}

// 首屏推完之后，趁空把常用汉字按三档字号先烤进字形缓存。
// 冷字第一次要读 SD + 光栅化，新闻页九条标题全是冷字时要 1.8 s；预热后切页几乎不用再等。
static void prewarmGlyphs()
{
  static const char* CJK =
    "的一是在不了有和人这中大为上个国我以要他时来用们生到作地于出就分对成会可主发年动同工也能下过子"
    "说产种面而方后多定行学法所民得经十三之进着等部度家电力里如水化高自二理起小物现实加量都两体制机"
    "当使点从业本去把性好应开它合还因由其些然前外天政四日那社义事平形相全表间样与关各重新线内数正心"
    "反你明看原又么利比或但质气第向道命此变条只没结解问意建月公无系军很情者最立代想已通并提直题党程"
    "展五果料象员革位入常文总次品式活设及管特件长求老头基资边流路级少图山统接知较将组见计别她手角期"
    "根论运农指几九区强放决西被干做必战先回则任取据处队南给色光门即保治北造百规热领七海口东导器压志"
    "世金增争济阶油思术极交受联什认六共权收证改清美再采转更单风切打白教速花带安场身车例真务具万每目"
    "至达走积示议声报斗完类八离华名确才科张信马节话米整空元况今集温传土许步群广石记需段研界拉林律叫"
    "且究观越织装影算低持音众书布复容儿须际商非验连断深难近矿千周委素技备半办青省列习响约支般史感劳"
    "便团往酸历市克何除消构府称太准精值号率族维划选标写存候毛亲快效斯院查江型眼王按格养易置派层片始"
    "却专状育厂京识适属圆包火住调满县局照参红细引听该铁价严";
  uint32_t t0 = millis();
  gLedPaused = true;
  textWidth(CJK, F48B);
  textWidth(CJK, F30B);
  textWidth(CJK, F22G);      // 页面里出现最多的一档（体感/湿度/风速这些标签、新闻标题）
  textWidth(CJK, F20G);      // 星期、日期行
  textWidth("0123456789:.-/~%°ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", F16);
  gLedPaused = false;
  Serial.printf("prewarm glyphs %lums psram free %lu KB\n", (unsigned long)(millis() - t0),
                (unsigned long)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

// 真正的预渲染：屏幕还停在页 N 的时候，就把页 N+1 的数据拉好、整页画进 planeAlt。
// 翻页那一刻只剩“白闪 + 拷平面 + 推屏”，不再联网、不再排版、不再取字。
// -1 = 没有可用帧。任何“数据变了”的地方都必须把它打回 -1，否则会拿旧帧顶上。
static volatile int gReadyPage = -1;   // planeAlt 里现成是哪一页
static uint32_t gReadyAt = 0;
static const uint32_t PRE_TTL = 900000; // 预渲染帧最多用 15 分钟
static const int PRE_LEAD = 60;         // 翻页前多少秒开始烤下一页

static inline void dropPrefetch() { gReadyPage = -1; }

// 信息轮播只走 0..5 六页；图片页不在这条序列里（它是另一个模式）。
// 哪几页参与由 cfg.pageMask 决定：网页上取消勾选的页直接跳过。
static inline bool pageOn(int i)
{
  return (i >= 0 && i < PAGE_IMG) && ((cfg.pageMask >> i) & 1);
}

static int firstPage()
{
  for (int i = 0; i < PAGE_IMG; i++) if (pageOn(i)) return i;
  return 0;                              // pageMask 已被兜底成非 0，走不到这里
}

// p 之后的下一个启用页；走完一圈回到最前面时 *wrap = true（调用方做一次三色全刷）
// 只有一个页启用时原地不动、也不触发全刷，免得一个人在那闪屏 26 秒
static int pageNext(int p, bool* wrap)
{
  for (int k = 1; k <= PAGE_IMG; k++) {
    int q = (p + k) % PAGE_IMG;
    if (!pageOn(q)) continue;
    if (wrap) *wrap = (q != p) && (q <= p);
    return q;
  }
  if (wrap) *wrap = false;
  return (p >= 0 && p < PAGE_IMG) ? p : 0;
}

static int pageAfter(int p) { bool w; return pageNext(p, &w); }

// ---------------------------------------------------------------- 图片页（独立模式）
// 相框模式按 cfg.imgEvery 换图；信息轮播只在你点播一张时才出图。
static uint32_t gImgAt = 0;              // 上一次出图（或开机）的时刻
static const uint32_t IMG_HOLD = 15000;  // 信息模式点播一张图后停多久再回轮播

static bool imgDue()
{
  if (!modeFrame() || cfg.imgEvery < 1) return false;
  return (int32_t)(millis() - gImgAt) >= (int32_t)((uint32_t)cfg.imgEvery * 1000UL);
}

// 出一张图（清场 26 s + 24 遍 26 s）；失败就出提示页。返回耗时
static uint32_t showImageOnce()
{
  gLedPaused = true;                     // 推图期间灯不动
  uint32_t t0 = millis();
  bool ok = imgPageShow();
  if (!ok) imgFallbackPage();
  uint32_t dt = millis() - t0;
  gLedPaused = false;
  gPageVis = PAGE_IMG;                   // 屏上就是这张图了
  Serial.printf("page=image ok=%d total=%lums ink=%lu\n",
                (int)ok, (unsigned long)dt, (unsigned long)blackPixels());
  sdLogPage("image", dt, blackPixels());
  gImgAt = millis();                     // 下一次插图的计时从这里起
  beat();
  return dt;
}

#include "web75.h"   // 网页控制台（放在 page / gReadyPage 之后，才能看到它们）

// ---------------------------------------------------------------- 等待骨架
// “停在某处等”的地方有三个（点播后停 15 s、相框定格、信息页停 turn 秒），
// 每个循环都要 beat/pollSerial/webApplyPending/webShotTake 这几口服务。
// 以前三个循环各抄一遍，后来漏过一两处，网页就会在等的时候不响应。现在只有这一份。
static inline void svcTick()
{
  beat();                // 喂看门狗
  pollSerial();
  webApplyPending();
  webShotTake();
}

// 停在某处等：每 stepMs 做一口服务；limitMs=0 表示不限时；want 是这次等的是哪种模式，
// 模式被切走立刻返回（否则会按旧模式的节奏把屏推错）。
// 以前三个等待循环各抄一遍 beat/pollSerial/webApplyPending/webShotTake，漏过一两处网页就会卡死。
static void serviceWait(uint32_t stepMs, uint32_t limitMs, uint8_t want)
{
  uint32_t t0 = millis();
  while (!gCmd.pending() && cfg.mode == want && (!limitMs || millis() - t0 < limitMs)) {
    delay(stepMs);
    svcTick();
  }
}

// 三色整屏全刷（~26 s）：所有“要把上一模式的残影擦干净”的地方都走这一条，
// 别再各抄一遍 canvasClear + panelShowColor + 灯暂停 + 计时。
static void fullFlush(const char* why)
{
  gLedPaused = true;
  canvasClear(CW);
  uint32_t t0 = millis();
  gCmd.flushing = true;
  panelShowColor();
  gCmd.flushing = false;
  gLedPaused = false;
  Serial.printf("flush: %s %lums\n", why, (unsigned long)(millis() - t0));
  beat();
}

// 出图后停一会儿让人看（IMG_HOLD），期间网页请求立刻响应。
// 返回 true 表示“该回 appLoop 重新分派了”（跳页 / 重画 / 切模式）。
static bool holdImage()
{
  serviceWait(100, IMG_HOLD, MODE_INFO);
  return gCmd.pending() || modeFrame();
}

// 电子相框：屏上就停这张图（墨水屏不掉电），等到下次该换图 / 网页要求换 / 切模式才走
static void frameHold()
{
  for (;;) {
    serviceWait(100, 0, MODE_FRAME);        // 期间跳页/重画请求也让 appLoop 去分派
    if (gCmd.pending() || !modeFrame() || imgDue() || gCmd.imgNow) return;
  }
}

static uint32_t inkOf(const uint8_t* p)
{
  uint32_t n = 0;
  for (size_t i = 0; i < PLANE_BYTES; i++) n += 8 - __builtin_popcount((unsigned)p[i]);
  return n;
}

static bool usePrefetched()
{
  if (gReadyPage != page) return false;
  if (millis() - gReadyAt > PRE_TTL) return false;
  wipeWhite();                                  // 玻璃先回纸白，鬼影照旧清
  memcpy(planeBW, planeAlt, PLANE_BYTES);    // 预渲染好的那张直接搬上来
  Serial.printf("page=%s from prefetch age=%lus ink=%lu\n", PAGE_NAMES[page],
                (unsigned long)((millis() - gReadyAt) / 1000), (unsigned long)blackPixels());
  return true;
}

static void prefetchPage(Env& src)
{
  if (!allocAltPlane()) { Serial.println("prefetch off: no psram plane"); gReadyPage = -1; return; }
  Env e = src;
  int saved = page;
  int nxt = pageAfter(saved);
  uint32_t t0 = millis();
  page = nxt;
  enterPage(e);                                  // 网络（天气 / 六格 / 新闻）在这一步先花掉
  e.newsN = newsN;
  e.newsSrc = newsSrc;
  e.quote = quote; e.quoteSrc = quoteSrc;
  gLedPaused = true;                             // 只有排版读字库这一段要停灯，联网那段让它继续跑
  gPlane = planeAlt;
  canvasClear(CW);
  drawPage(e);
  gPlane = planeBW;
  gLedPaused = false;
  if (page != nxt) { gReadyPage = -1; return; }    // 这期间网页跳了页：保留它选的页，这张帧作废
  page = saved;
  gReadyPage = nxt;
  gReadyAt = millis();
  Serial.printf("prefetch %s %lums ink=%lu\n", PAGE_NAMES[nxt],
                (unsigned long)(millis() - t0), (unsigned long)inkOf(planeAlt));
}

// White b/w flush first, so every page starts from clean paper like the PC did.
static void wipeWhite()
{
  panelWipeWhite();
}

static void enterPage(Env& e)
{
  time_t tt = time(nullptr);
  localtime_r(&tt, &e.now);
  netBudget(page == 2 ? 40000 : 28000);   // 六格要打 6 个接口，市场页给 40 s
  beat();

  if (page == 0) {
    // 开机读的是卡上快照（wxFresh 还是 false）：第一次进天气页必须联网刷一遍；
    // 刷失败就用快照出图，10 分钟内不再重试，免得每次翻到天气页都卡 12 s。
    bool need = !wxFresh || millis() - lastWx > WEATHER_TTL;
    if (need && (wxFailAt == 0 || (int32_t)(millis() - wxFailAt) > 600000)) {
      if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
      if (fetchWeatherRetry()) { wxFresh = true; lastWx = millis(); }
      else wxFailAt = millis();
    }
    e.wx = &wx;
  }
  if (page == 1) {
    // 黄历已撤掉：不再拉 cn.apihz.cn 的宜/忌
  }
  if (page == 2) {
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    marketTilesRefresh(mktTiles, tileN, e.now);      // 六格：分时 / 30 日 K
  }
  if (page == 4) {
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    fetchQuote(quote, &quoteSrc);
  }
  if (page == 5) {
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    fetchNews(news, newsN, newsSrc);
  }
  netBudgetClear();
  beat();
}

static void appTask(void*);
static void ftBootTask(void*);
volatile bool ftBootDone = false;
void setup()
{
  Serial.begin(115200);
  delay(200);
  Serial.println("\nGDEY075Z08 standalone 800x480");
  if (!allocPlanes()) { Serial.println("FATAL: no psram for framebuffer"); delay(3000); }
  gPlane = planeBW;
  sdBoot();                       // HW-203 on HSPI, 40 MHz (needed before /config.json)
  ftSetPutPixel(setPx);           // FreeType 的落点就是画布
  // CFF 解析吃栈，ftInit 单独开一个大栈任务跑完再继续（loopTask 只有 8 KB）
  xTaskCreatePinnedToCore(ftBootTask, "ftinit", 40960, nullptr, 1, nullptr, 1);
  while (!ftBootDone) delay(10);
  cfgLoad();                      // 唯一来源：卡上的 /config.json（没有就用编译默认值）
  gQuoteOk = quoteDrawable;       // reject verse whose glyphs aren't baked
  xTaskCreatePinnedToCore(wdTask, "wd", 3072, nullptr, 1, nullptr, 0);
  beat();

  const esp_partition_t* ap = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                                      ESP_PARTITION_SUBTYPE_ANY, NULL);
  if (ap) Serial.printf("app %u / %u B\n", (unsigned)ESP.getSketchSize(), (unsigned)ap->size);

  panelBegin();
  canvasClear(CW);
  panelShowColor();                 // start from clean paper
  splash();

  ledConnecting();                  // 蓝：正在连 WiFi
  if (!wifiJoin(25)) {
    ledRaw(26, 0, 0);
    canvasClear(CW);
    drawText(400, 170, "WiFi 连接失败", F30, CB, 1);
    drawText(400, 230, "请检查热点名与密码", F22, CB, 1);
    panelShowBW();
    // stay here and keep retrying; sending 'R' over USB clears the stored config
    // (feed the watchdog while waiting, otherwise it reboots us every 90 s and
    //  every reboot re-flushes the panel)
    while (true) {
      for (int i = 0; i < 30; i++) { delay(1000); beat(); pollSerial(); }
      if (wifiJoin(15)) break;
      beat();
    }
  }
  clockSync();
  sdBootLog();                    // dated boot record, needs the RTC
  if (wxCacheGet(wx)) Serial.println("wx: boot cache loaded");   // 断网也能先出天气页
  ledStatus();                    // 联网正常：色轮循环
  webBegin();                     // 网页控制台上线

  // no second tri-colour flush here: panelBegin() already put clean paper on the
  // glass, and the first page wipes itself (wipeWhite) before it is pushed.
  // The old extra flush cost 26 s of boot time and erased the boot splash.
  lastWx = 0;
  page = 0;
  xTaskCreatePinnedToCore(appTask, "apploop", 40960, nullptr, 1, nullptr, 1);
}

static void appLoop()
{
  if (gQuoteClearReq) {                    // 网页/串口要求清金句缓存：只在 appTask 里动 SD
    gQuoteClearReq = false;
    if (SD.exists("/quotes/cache.txt")) SD.remove("/quotes/cache.txt");
    quoteForget();
    dropPrefetch();                        // 金句可能就在预渲染帧里
    Serial.println("quote: cache cleared");
  }

  webApplyPending();                        // 网页改城市 / 倒计时的请求，在这里落地

  // 请求统一落地：跳页 / 重画 就是原来的 skipWait 那两种用法
  if (gCmd.jump) {
    int n = gCmd.jump - 1;
    gCmd.jump = 0;
    if (n >= 0 && n < PAGE_COUNT) page = n;
    dropPrefetch();
  }
  if (gCmd.redraw) { gCmd.redraw = false; dropPrefetch(); }

  // 刚切换过显示模式：整屏三色全刷一次，把上一个模式留下的残影（尤其 24 档灰的深墨）擦干净。
  // 切到相框时这里不用刷——出图第一步本身就是同一条 panelShowColor 全刷，重复一次白等 26 s。
  bool flushDone = false;
  if (gCmd.modeFlush) {
    gCmd.modeFlush = false;
    if (modeInfo()) {
      fullFlush("mode switch");
      flushDone = true;
    }
  }

  Env e;
  e.wx = &wx;
  e.tiles = mktTiles; e.tileN = tileN;
  e.news = news; e.newsN = newsN; e.newsSrc = newsSrc;
  e.quote = quote; e.quoteSrc = quoteSrc;

  // ---------------------------------------------------------------- 模式一：电子相框
  // 屏上一直是一张照片：出图 → 定格 → 到点换下一张，全程不回信息页。
  if (modeFrame()) {
    // 屏上不是照片（刚开机 / 刚从信息轮播切过来 / 这张被清掉了）就立刻出一张；
    // “网页点了就要这一张”走 gCmd.imgNow，不再靠把换图计时清零伪造到期。
    if (gPageVis != PAGE_IMG || imgDue() || gCmd.imgNow) {
      gCmd.imgNow = false;                   // 这次“现在就出一张”的请求在这里消费掉
      gCmd.jump = 0;                         // 已经按点播出过了，别再让 appLoop 二次分派
      showImageOnce();
      ledPulseWhite(120);
      beat();
      webShotTake();
      // 推图的 53 s 里可能已经被切到信息模式：那就别再把 page 指回图片页，
      // 否则下面「网页点播」那段会把同一张图再推一遍（白等 53 s）。
      if (modeFrame()) {
        page = PAGE_IMG;                     // 停在图片页上：快照接口给 400x240 的灰图预览
        frameHold();
      }
    } else {
      page = PAGE_IMG;
      frameHold();
    }
    return;
  }

  // ---------------------------------------------------------------- 模式二：信息轮播
  // cfg.mode 只有一个真相，走到这里必然是信息轮播，不存在“两个开关都开”的第三种状态。

  // 网页点播（/api/page?n=7）：出这一张，然后从第一页继续轮播
  if (page == PAGE_IMG) {
    showImageOnce();
    ledPulseWhite(120);
    beat();
    page = firstPage();
    dropPrefetch();
    if (holdImage()) return;
  }

  bool pre = usePrefetched();                // 有现成的就只拷平面，联网和排版都省了
  uint32_t tDraw = 0, tPush = 0;
  if (!pre) {
    uint32_t tNet = millis();
    enterPage(e);
    e.newsN = newsN;
    e.newsSrc = newsSrc;
    e.quote = quote; e.quoteSrc = quoteSrc;
    Serial.printf("page=%s net=%lums\n", PAGE_NAMES[page], (unsigned long)(millis() - tNet));
    if (!flushDone) wipeWhite();           // 刚全刷过就是干净纸，再白擦一遍纯属多花 10 s
  }

  uint32_t tDraw0 = millis();
  gLedPaused = true;                     // 排版读字 / 写卡 / 推屏期间灯不动，别让 RMT 打断 SPI
  if (!pre) drawPage(e);
  tDraw = millis() - tDraw0;
  quoteCacheFlush();                     // 金句缓存等画完再落盘，免得写卡打断字形读
  uint32_t t0 = millis();
  Serial.printf("pre-push ink=%lu\n", (unsigned long)blackPixels());
  panelShowBW();
  gPageVis = page;                       // 这一页真的上屏了
  Serial.printf("post-push ink=%lu\n", (unsigned long)blackPixels());
  tPush = millis() - t0;
  static uint32_t lastSd = 0, lastGl = 0;
  Serial.printf("page=%s draw=%lums push=%lums ink=%lu pre=%d t=%lus sdread=+%lu glyph=+%lu\n", PAGE_NAMES[page],
                (unsigned long)tDraw, (unsigned long)tPush, (unsigned long)blackPixels(),
                (int)pre, (unsigned long)(millis() / 1000),
                (unsigned long)(gFtSdReads - lastSd), (unsigned long)(gFtGlyphLoads - lastGl));
  lastSd = gFtSdReads;
  lastGl = gFtGlyphLoads;
  sdLogPage(PAGE_NAMES[page], tPush, blackPixels());
  beat();
  gLedPaused = false;

  ledPulseWhite(120);                   // 白闪一下表示这一页推完了
  beat();
  webShotTake();                        // 网页要快照就趁现在（平面已推完，稳定）
  beat();

  static bool gPreWarmed = false;
  if (!gPreWarmed && page == 0) {       // 首屏已上屏：趁这段空闲把常用字预热进字形缓存
    gPreWarmed = true;
    prewarmGlyphs();
    beat();
  }

  if (pre) {                            // 预渲染帧的时钟是画它那一刻的，先补一次
    time_t tt = time(nullptr);
    struct tm now;
    localtime_r(&tt, &now);
    clockTick(now);
    beat();
  }

  // 屏幕停在这一页：刷时钟，并在翻页前 60 s 才开始烤下一页（数据新、又不占翻页时间）
  {                                    // 这一页的头部时钟是刚画的，先记下它代表哪一分钟
    time_t tt = time(nullptr);
    struct tm now;
    localtime_r(&tt, &now);
    gClockMin = now.tm_hour * 60 + now.tm_min;
  }
  bool jumped = stayInfoPage(e);

  if (!jumped) {                 // a jump already selected the page to show next
    bool wrap = false;
    int nx = pageNext(page, &wrap);
    page = nx;                   // 不用 page++ 再兜底，避免页号越界
    if (wrap) fullFlush("wrap"); // 一圈走完：一次三色全刷把累积的鬼影擦掉
  }
  beat();
}

// 信息页停 turn 秒：等的时候每秒补一次网、对齐整分钟刷时钟、翻页前 PRE_LEAD 烤下一页。
// 返回 true = 网页跳页了（下一页由 appLoop 按 gCmd 分派）。
static bool stayInfoPage(Env& e)
{
  const uint32_t stayMs = (uint32_t)cfg.turn * 1000UL;
  const uint32_t tStay = millis();
  bool jumped = false, preDone = false;
  for (;;) {
    if (gCmd.pending()) { jumped = true; break; }
    if (!modeInfo()) break;                       // 被切成相框：别烤了，交给 appLoop 出图
    uint32_t waited = millis() - tStay;
    if (waited >= stayMs) break;
    delay(1000);
    svcTick();
    if (WiFi.status() != WL_CONNECTED && !WiFi.isConnected()) wifiJoin(5);
    {                                             // 分钟一变就刷，对齐整分钟（60 s 盲刷会落后近一分钟）
      time_t tt = time(nullptr);
      struct tm now;
      localtime_r(&tt, &now);
      int mm = now.tm_hour * 60 + now.tm_min;
      if (mm != gClockMin) { clockTick(now); beat(); }
    }
    int remain = (int)((stayMs - (millis() - tStay)) / 1000);
    if (!preDone && remain <= PRE_LEAD) {          // 到点：把下一页整张画进 planeAlt
      prefetchPage(e);
      preDone = true;
      beat();
    }
  }
  if (!jumped && modeInfo() && !preDone) prefetchPage(e);   // turn 比 60 s 还短时的兜底
  return jumped;
}

static void ftBootTask(void*)
{
  ftSetSdReboot(sdBoot);
  ftInit();
  ftBootDone = true;
  vTaskDelete(nullptr);
}

// 渲染跑在自己的任务里：CFF 光栅化比 TrueType 吃栈，默认 8 KB 的 loopTask 会踩栈保护
static void appTask(void*)
{
  for (;;) appLoop();
}

void loop()
{
  webTick();                       // 网页请求处理，非阻塞
  ledTick();                       // 20 fps 驱动板载 WS2812，非阻塞
  vTaskDelay(pdMS_TO_TICKS(50));
}
















