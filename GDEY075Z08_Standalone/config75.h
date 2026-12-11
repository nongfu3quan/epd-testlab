// Runtime settings. /config.json on the card is the only place they live:
// 以前这里还从 NVS 读一份（cfgLoad 里的 8 行 prefs.get*），但全工程除了串口 'R' 的
// prefs.clear() 之外没有任何一处写 NVS——那一份读到的是旧固件残留值，会静默盖掉
// 编译默认值，属于纯死路，已删。
#pragma once
#include <SD.h>
#include <ArduinoJson.h>

#if __has_include("secret75.h")
#include "secret75.h"      // 本机私钥，不进仓库；没有就当没配
#endif
#ifndef APIHZ_ID
#define APIHZ_ID  ""
#define APIHZ_KEY ""
#endif

// 显示模式：两个模式互斥，所以只需要一个字段。
// （以前是 infoOn / imgOn 两个 bool 描述同一件事，还要 cfgPageModeFix() 兜底归一，
//   网页 /api/state 里还得同时发 cast 和 info 两个反相字段。）
static const uint8_t MODE_INFO  = 0;      // 信息轮播：天气…热点六页
static const uint8_t MODE_FRAME = 1;      // 电子相框：SD /img 一张图定格

struct Cfg {
  char  ssid[33] = "YOUR_SSID";
  char  pass[64] = "YOUR_PASSWORD";
  char  city[40] = "秦皇岛";
  float lat = 39.94f;
  float lon = 119.60f;
  uint16_t turn = 180;              // 信息轮播：每页停几秒
  uint8_t  mode = MODE_INFO;        // 显示模式（唯一真相）
  uint16_t imgEvery = 600;          // 相框换图间隔（秒）
  uint8_t  pageMask = 0x3F;         // 信息轮播参与页，bit0..bit5 = 页 0..5
  char  apihz_id[16]  = APIHZ_ID;   // apihz.cn 用户 ID / KEY，空 = 不联网取句
  char  apihz_key[40] = APIHZ_KEY;
  uint8_t payday = 15;              // 每月发薪日（1..28，遇周末提前到周五）
  char  cdName[16] = "";            // 自定义倒计时名称（空 = 用「元旦」）
  char  cdDate[11] = "";            // 自定义倒计时日期 YYYY-MM-DD
  char  imgFix[32]  = "";           // 「固定这张」：落盘，重启还在（空 = 每轮随机）
};

Cfg cfg;

static inline bool modeFrame() { return cfg.mode == MODE_FRAME; }
static inline bool modeInfo()  { return cfg.mode != MODE_FRAME; }

static void cfgSanitize()
{
  if (cfg.turn < 10) cfg.turn = 10;
  if (cfg.imgEvery < 30) cfg.imgEvery = 30;
  if ((cfg.pageMask & 0x3F) == 0) cfg.pageMask = 0x3F;   // 全关会卡死在翻页里
  if (cfg.mode > MODE_FRAME) cfg.mode = MODE_INFO;       // 两个都关没有意义，回到信息轮播
}

// /config.json 是唯一来源：PC 上直接改，不用重新编译
static void cfgLoad()
{
  if (!SD.exists("/config.json")) { cfgSanitize(); return; }
  File f = SD.open("/config.json", FILE_READ);
  if (!f) { cfgSanitize(); return; }
  String txt;
  while (f.available()) txt += (char)f.read();
  f.close();

  JsonDocument doc;
  if (deserializeJson(doc, txt) != DeserializationError::Ok) {
    Serial.println("cfg: /config.json parse FAIL, keeping defaults");
    cfgSanitize();
    return;
  }
  if (doc["ssid"].is<const char*>()) snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", doc["ssid"].as<const char*>());
  if (doc["pass"].is<const char*>()) snprintf(cfg.pass, sizeof(cfg.pass), "%s", doc["pass"].as<const char*>());
  if (doc["city"].is<const char*>()) snprintf(cfg.city, sizeof(cfg.city), "%s", doc["city"].as<const char*>());
  if (!doc["lat"].isNull()) cfg.lat = doc["lat"].as<float>();
  if (!doc["lon"].isNull()) cfg.lon = doc["lon"].as<float>();
  if (!doc["turn"].isNull()) cfg.turn = doc["turn"].as<uint16_t>();
  // 新版只写 mode；老文件里的 info_on / img_on 照旧认（img_on=1 即相框）
  if (!doc["mode"].isNull()) cfg.mode = (uint8_t)constrain((int)doc["mode"].as<int>(), 0, 1);
  else if (!doc["img_on"].isNull()) cfg.mode = doc["img_on"].as<bool>() ? MODE_FRAME : MODE_INFO;
  else if (!doc["info_on"].isNull()) cfg.mode = doc["info_on"].as<bool>() ? MODE_INFO : MODE_FRAME;
  if (!doc["img_every"].isNull()) cfg.imgEvery = (uint16_t)constrain((int)doc["img_every"], 30, 86400);
  if (!doc["page_mask"].isNull()) cfg.pageMask = (uint8_t)((int)doc["page_mask"] & 0x3F);
  if (doc["apihz_id"].is<const char*>()) snprintf(cfg.apihz_id, sizeof(cfg.apihz_id), "%s", doc["apihz_id"].as<const char*>());
  if (doc["apihz_key"].is<const char*>()) snprintf(cfg.apihz_key, sizeof(cfg.apihz_key), "%s", doc["apihz_key"].as<const char*>());
  if (!doc["payday"].isNull()) cfg.payday = (uint8_t)constrain((int)doc["payday"], 1, 28);
  if (doc["cd_name"].is<const char*>()) snprintf(cfg.cdName, sizeof(cfg.cdName), "%s", doc["cd_name"].as<const char*>());
  if (doc["cd_date"].is<const char*>()) snprintf(cfg.cdDate, sizeof(cfg.cdDate), "%s", doc["cd_date"].as<const char*>());
  if (doc["img_fix"].is<const char*>()) snprintf(cfg.imgFix, sizeof(cfg.imgFix), "%s", doc["img_fix"].as<const char*>());
  cfgSanitize();
  Serial.printf("cfg: /config.json applied ssid=%s city=%s turn=%u mode=%u fix=%s\n",
                cfg.ssid, cfg.city, (unsigned)cfg.turn, (unsigned)cfg.mode,
                cfg.imgFix[0] ? cfg.imgFix : "-");
}

// 回写 /config.json（只在 appTask 里调用，别在 Web 线程动 SD）
// 先写 /config.tmp 再改名，写到一半掉电也不会把原配置弄丢
static bool cfgSaveSd()
{
  if (SD.exists("/config.tmp")) SD.remove("/config.tmp");
  File f = SD.open("/config.tmp", FILE_WRITE);
  if (!f) return false;
  JsonDocument doc;
  doc["ssid"]   = cfg.ssid;
  doc["pass"]   = cfg.pass;
  doc["city"]   = cfg.city;
  doc["lat"]    = cfg.lat;
  doc["lon"]    = cfg.lon;
  doc["turn"]   = cfg.turn;
  doc["mode"]     = cfg.mode;
  doc["info_on"]  = (cfg.mode == MODE_INFO);    // 老固件 / 老脚本仍认这两个
  doc["img_on"]   = (cfg.mode == MODE_FRAME);
  doc["img_every"] = cfg.imgEvery;
  doc["page_mask"] = cfg.pageMask;
  doc["payday"] = cfg.payday;
  doc["cd_name"] = cfg.cdName;
  doc["cd_date"] = cfg.cdDate;
  doc["img_fix"] = cfg.imgFix;
  if (cfg.apihz_id[0]) { doc["apihz_id"] = cfg.apihz_id; doc["apihz_key"] = cfg.apihz_key; }
  String s;
  serializeJson(doc, s);
  f.print(s);
  f.close();
  if (SD.exists("/config.json")) SD.remove("/config.json");
  return SD.rename("/config.tmp", "/config.json");
}

// 恢复出厂：删掉卡上的配置，重启后回到编译默认值（原来这条走 prefs.clear()，
// 但 NVS 已经不是配置来源了，清了也不生效）
static bool cfgFactoryReset()
{
  bool ok = true;
  if (SD.exists("/config.json")) ok = SD.remove("/config.json");
  if (SD.exists("/config.tmp")) SD.remove("/config.tmp");
  return ok;
}
