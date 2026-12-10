// Runtime settings, same shape as the 4.2" build: NVS-backed, seeded with the
// values the board ships with so a reflash keeps working on the same LAN.
#pragma once
#include <Preferences.h>
#include <SD.h>
#include <ArduinoJson.h>

#if __has_include("secret75.h")
#include "secret75.h"      // 本机私钥，不进仓库；没有就当没配
#endif
#ifndef APIHZ_ID
#define APIHZ_ID  ""
#define APIHZ_KEY ""
#endif

struct Cfg {
  char  ssid[33] = "YOUR_SSID";
  char  pass[64] = "YOUR_PASSWORD";
  char  city[40] = "秦皇岛";
  float lat = 39.94f;
  float lon = 119.60f;
  uint16_t turn = 180;              // 信息轮播：每页停几秒
  bool     infoOn = true;           // 模式：信息轮播（天气…热点六页）
  bool     imgOn = false;           // 模式：电子相框（SD /img，图定格在屏上）
  uint16_t imgEvery = 600;          // 相框换图间隔（秒）
  uint8_t  pageMask = 0x3F;         // 信息轮播参与页，bit0..bit5 = 页 0..5
  char  apihz_id[16]  = APIHZ_ID;   // apihz.cn 用户 ID / KEY，空 = 不联网取句
  char  apihz_key[40] = APIHZ_KEY;
  uint8_t payday = 15;              // 每月发薪日（1..28，遇周末提前到周五）
  char  cdName[16] = "";            // 自定义倒计时名称（空 = 用「元旦」）
  char  cdDate[11] = "";            // 自定义倒计时日期 YYYY-MM-DD
};

Cfg cfg;
Preferences prefs;

static void cfgCopy(char* dst, size_t n, const char* key)
{
  String v = prefs.getString(key, String(dst));
  snprintf(dst, n, "%s", v.c_str());
}

// 两个模式互斥：信息轮播 / 电子相框。手改 /config.json 写成两个都开时，
// 以 infoOn 为准落到「信息轮播」，避免出现第三种没人设计的模式。
static void cfgPageModeFix()
{
  if (cfg.infoOn && cfg.imgOn) cfg.imgOn = false;
  if (!cfg.infoOn && !cfg.imgOn) cfg.infoOn = true;   // 两个都关没有意义，回到信息轮播
}

void cfgLoad()
{
  prefs.begin("epdcfg", false);
  cfgCopy(cfg.ssid, sizeof(cfg.ssid), "ssid");
  cfgCopy(cfg.pass, sizeof(cfg.pass), "pass");
  cfgCopy(cfg.city, sizeof(cfg.city), "city");
  cfg.lat  = prefs.getFloat("lat",  cfg.lat);
  cfg.lon  = prefs.getFloat("lon",  cfg.lon);
  cfg.turn = prefs.getUShort("turn", cfg.turn);
  cfg.infoOn    = prefs.getBool("infoon", cfg.infoOn);
  cfg.imgOn     = prefs.getBool("imgon",  cfg.imgOn);
  cfg.imgEvery  = prefs.getUShort("ievery", cfg.imgEvery);
  cfg.pageMask  = prefs.getUChar("pmask", cfg.pageMask);
  if (cfg.turn < 10) cfg.turn = 10;
  if (cfg.imgEvery < 30) cfg.imgEvery = 30;
  if ((cfg.pageMask & 0x3F) == 0) cfg.pageMask = 0x3F;   // 全关会卡死在翻页里
  cfgPageModeFix();
}

// /sd/config.json wins over NVS: it can be edited on a PC without a rebuild.
static void cfgFromSd()
{
  if (!SD.exists("/config.json")) return;
  File f = SD.open("/config.json", FILE_READ);
  if (!f) return;
  String txt;
  while (f.available()) txt += (char)f.read();
  f.close();

  JsonDocument doc;
  if (deserializeJson(doc, txt) != DeserializationError::Ok) {
    Serial.println("cfg: /config.json parse FAIL, keeping NVS");
    return;
  }
  if (doc["ssid"].is<const char*>()) snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", doc["ssid"].as<const char*>());
  if (doc["pass"].is<const char*>()) snprintf(cfg.pass, sizeof(cfg.pass), "%s", doc["pass"].as<const char*>());
  if (doc["city"].is<const char*>()) snprintf(cfg.city, sizeof(cfg.city), "%s", doc["city"].as<const char*>());
  if (!doc["lat"].isNull()) cfg.lat = doc["lat"].as<float>();
  if (!doc["lon"].isNull()) cfg.lon = doc["lon"].as<float>();
  if (!doc["turn"].isNull()) cfg.turn = doc["turn"].as<uint16_t>();
  if (!doc["info_on"].isNull())   cfg.infoOn = doc["info_on"].as<bool>();
  if (!doc["img_on"].isNull())    cfg.imgOn = doc["img_on"].as<bool>();
  if (!doc["img_every"].isNull()) cfg.imgEvery = (uint16_t)constrain((int)doc["img_every"], 30, 86400);
  if (!doc["page_mask"].isNull()) cfg.pageMask = (uint8_t)((int)doc["page_mask"] & 0x3F);
  if (doc["apihz_id"].is<const char*>()) snprintf(cfg.apihz_id, sizeof(cfg.apihz_id), "%s", doc["apihz_id"].as<const char*>());
  if (doc["apihz_key"].is<const char*>()) snprintf(cfg.apihz_key, sizeof(cfg.apihz_key), "%s", doc["apihz_key"].as<const char*>());
  if (!doc["payday"].isNull()) cfg.payday = (uint8_t)constrain((int)doc["payday"], 1, 28);
  if (doc["cd_name"].is<const char*>()) snprintf(cfg.cdName, sizeof(cfg.cdName), "%s", doc["cd_name"].as<const char*>());
  if (doc["cd_date"].is<const char*>()) snprintf(cfg.cdDate, sizeof(cfg.cdDate), "%s", doc["cd_date"].as<const char*>());
  if (cfg.turn < 10) cfg.turn = 10;
  if ((cfg.pageMask & 0x3F) == 0) cfg.pageMask = 0x3F;
  cfgPageModeFix();
  Serial.printf("cfg: /config.json applied ssid=%s city=%s turn=%u apihz=%s\n",
                cfg.ssid, cfg.city, (unsigned)cfg.turn, cfg.apihz_id[0] ? "on" : "off");
}

// 网页改城市 / 倒计时后回写 /config.json（只在 appTask 里调用，别在 Web 线程动 SD）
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
  doc["info_on"] = cfg.infoOn;
  doc["img_on"]  = cfg.imgOn;
  doc["img_every"] = cfg.imgEvery;
  doc["page_mask"] = cfg.pageMask;
  doc["payday"] = cfg.payday;
  doc["cd_name"] = cfg.cdName;
  doc["cd_date"] = cfg.cdDate;
  if (cfg.apihz_id[0]) { doc["apihz_id"] = cfg.apihz_id; doc["apihz_key"] = cfg.apihz_key; }
  String s;
  serializeJson(doc, s);
  f.print(s);
  f.close();
  if (SD.exists("/config.json")) SD.remove("/config.json");
  return SD.rename("/config.tmp", "/config.json");
}

