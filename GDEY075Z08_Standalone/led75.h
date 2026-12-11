// 板载 WS2812（ESP32-S3-1 / DevKitC-1 布线，数据脚 GPIO48）
// 原来的 SD MOSI 已经从 48 挪到 42，这个脚才空出来。
// 驱动直接用 Arduino 核心自带的 neopixelWrite()，不引外部库。
//
// 状态约定：
//   连网中 = 蓝       联网正常/待机 = 色轮循环      断网 = 红
//   每推完一页 = 白闪 120 ms，然后回到色轮
// 全部非阻塞：ledTick() 由 loop() 每 50 ms 调一次（20 fps），不占 appTask。
#pragma once
#include <Arduino.h>
#include <WiFi.h>

#ifndef LED_PIN
#define LED_PIN 48
#endif

#define LED_RAINBOW_MS   6000    // 一圈色轮的时长
#define LED_RAINBOW_VAL  120     // 色轮满亮度上限
#define LED_BRIGHT_DEFAULT 55    // 默认总亮度（0..255），串口 V<n> 可临时改

enum { LEDM_BOOT = 0, LEDM_CYCLE = 1, LEDM_OFFLINE = 2, LEDM_PULSE = 3 };

static volatile bool gLedManual = false;   // 串口手填颜色：状态灯不再抢脚
static volatile bool gLedPaused = false;   // 排版/读字/推屏期间暂停，避免 RMT 打断 SPI
static uint8_t  gLedMode = LEDM_BOOT;
static uint8_t  gLedBright = LED_BRIGHT_DEFAULT;
static uint16_t gLedHue = 0;
static uint32_t gLedLast = 0, gLedPulseEnd = 0;

static inline void ledRaw(uint8_t r, uint8_t g, uint8_t b)
{
  rgbLedWrite(LED_PIN, r, g, b);   // neopixelWrite 是同一个函数的废弃别名
}

// 按总亮度缩放单个通道
static inline uint8_t ledDim(uint8_t v)
{
  return (uint8_t)((uint16_t)v * gLedBright / 255);
}

// 色轮取色：hue 0..255 转一圈，val 是亮度上限
static void ledHue(uint8_t hue, uint8_t val)
{
  uint8_t region = hue / 43;                        // 0..5
  uint8_t rem = (uint8_t)((hue - region * 43) * 6); // 0..255
  uint8_t p = 0;
  uint8_t q = (uint8_t)((255 - rem) * val / 255);
  uint8_t t = (uint8_t)(rem * val / 255);
  switch (region) {
    case 0:  ledRaw(val, t, p); break;
    case 1:  ledRaw(q, val, p); break;
    case 2:  ledRaw(p, val, t); break;
    case 3:  ledRaw(p, q, val); break;
    case 4:  ledRaw(t, p, val); break;
    default: ledRaw(val, p, q); break;
  }
}

// 按 WiFi 状态切到「红」或「色轮」
static void ledStatus()
{
  if (gLedManual) return;
  if (WiFi.status() == WL_CONNECTED) { gLedMode = LEDM_CYCLE; gLedHue = 0; gLedLast = millis() - 50; }
  else { gLedMode = LEDM_OFFLINE; ledRaw(ledDim(26), 0, 0); }
}

// 蓝：正在连 WiFi
static void ledConnecting()
{
  if (gLedManual) return;
  gLedMode = LEDM_BOOT;
  ledRaw(0, 0, ledDim(26));
}

// 白闪 ms 毫秒，到点自动回状态灯；非阻塞
static void ledPulseWhite(uint16_t ms)
{
  if (gLedManual) return;
  uint8_t w = ledDim(26);
  ledRaw(w, w, w);
  gLedMode = LEDM_PULSE;
  gLedPulseEnd = millis() + ms;
}

// 串口 / 网页要手动定色：只置标志，真正写灯在 ledTick（避免在别的任务里碰 RMT）
static volatile bool gLedColorPending = false;
static volatile bool gLedAutoReq = false;
static volatile bool gLedRefreshReq = false;   // 亮度改了，重发一次当前颜色
static uint8_t gLedR = 0, gLedG = 0, gLedB = 0;

static void ledManualColor(uint8_t r, uint8_t g, uint8_t b)
{
  gLedR = r; gLedG = g; gLedB = b;
  gLedManual = true;
  gLedColorPending = true;
}

static void ledAutoReq()
{
  gLedAutoReq = true;
}

// loop() 每 50 ms 调一次
static void ledTick()
{
  if (gLedAutoReq) { gLedAutoReq = false; gLedManual = false; ledStatus(); return; }
  if (gLedRefreshReq) {
    gLedRefreshReq = false;
    if (gLedManual) gLedColorPending = true;
    else { gLedMode = LEDM_BOOT; ledStatus(); }
    return;
  }
  if (gLedColorPending) { gLedColorPending = false; ledRaw(gLedR, gLedG, gLedB); return; }
  if (gLedManual || gLedPaused) return;
  uint32_t now = millis();
  if (gLedMode == LEDM_PULSE) {
    if (now >= gLedPulseEnd) ledStatus();
    return;
  }
  bool online = (WiFi.status() == WL_CONNECTED);
  if (!online) {
    if (gLedMode != LEDM_OFFLINE) { gLedMode = LEDM_OFFLINE; ledRaw(ledDim(26), 0, 0); }
    return;                                  // 连不上就先停在红，wifiJoin 成功后由 ledStatus 切回
  }
  if (gLedMode != LEDM_CYCLE) { gLedMode = LEDM_CYCLE; gLedHue = 0; gLedLast = now - 50; }
  if (now - gLedLast >= 50) {
    gLedLast = now;
    gLedHue = (uint16_t)(gLedHue + (256 * 50 / LED_RAINBOW_MS));
    ledHue((uint8_t)gLedHue, ledDim(LED_RAINBOW_VAL));
  }
}

// 串口 G<n>：阻塞跑 n 秒色轮（手动看效果用，期间 appTask 会停）
static void ledRainbow(uint16_t ms)
{
  bool saved = gLedManual;
  uint16_t steps = ms / 50;
  if (steps < 8) steps = 8;
  for (uint16_t i = 0; i <= steps; i++) {
    ledHue((uint8_t)((uint32_t)i * 256 / steps), ledDim(LED_RAINBOW_VAL));
    delay(50);
  }
  gLedManual = saved;
  gLedMode = LEDM_BOOT;
  ledStatus();
}
