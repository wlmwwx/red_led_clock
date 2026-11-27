#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "settings.h"

ClockSettings g_cfg;

static Preferences nvs;
static SemaphoreHandle_t lock;

static void applyDefaults() {
  memset(&g_cfg, 0, sizeof(g_cfg));
  strlcpy(g_cfg.tz,   "CST-8",           sizeof(g_cfg.tz));
  strlcpy(g_cfg.ntp1, "ntp.aliyun.com",  sizeof(g_cfg.ntp1));
  strlcpy(g_cfg.ntp2, "pool.ntp.org",    sizeof(g_cfg.ntp2));
  g_cfg.brightness = 4;    // 中高档，红灯白天够亮
  g_cfg.blink      = true;
  g_cfg.fmt24      = true;
  g_cfg.blankLead  = true;
  g_cfg.dimEnable  = false;  // 默认关：避免夜里调试时以为屏幕坏了
  strlcpy(g_cfg.dimStart, "23:00", sizeof(g_cfg.dimStart));
  strlcpy(g_cfg.dimEnd,   "07:00", sizeof(g_cfg.dimEnd));
  g_cfg.dimLevel = 1;
}

void settings_load() {
  lock = xSemaphoreCreateMutex();
  applyDefaults();
  nvs.begin("rclock", false);
  String s;
  s = nvs.getString("ssid", ""); strlcpy(g_cfg.ssid, s.c_str(), sizeof(g_cfg.ssid));
  s = nvs.getString("pass", ""); strlcpy(g_cfg.pass, s.c_str(), sizeof(g_cfg.pass));
  s = nvs.getString("tz",   g_cfg.tz);   strlcpy(g_cfg.tz,   s.c_str(), sizeof(g_cfg.tz));
  s = nvs.getString("ntp1", g_cfg.ntp1); strlcpy(g_cfg.ntp1, s.c_str(), sizeof(g_cfg.ntp1));
  s = nvs.getString("ntp2", g_cfg.ntp2); strlcpy(g_cfg.ntp2, s.c_str(), sizeof(g_cfg.ntp2));
  g_cfg.brightness = nvs.getUChar("bri",   g_cfg.brightness);
  g_cfg.blink      = nvs.getBool("blink",  g_cfg.blink);
  g_cfg.fmt24      = nvs.getBool("fmt24",  g_cfg.fmt24);
  g_cfg.blankLead  = nvs.getBool("blank",  g_cfg.blankLead);
  g_cfg.dimEnable  = nvs.getBool("dimEn",  g_cfg.dimEnable);
  s = nvs.getString("dimS", g_cfg.dimStart); strlcpy(g_cfg.dimStart, s.c_str(), sizeof(g_cfg.dimStart));
  s = nvs.getString("dimE", g_cfg.dimEnd);   strlcpy(g_cfg.dimEnd,   s.c_str(), sizeof(g_cfg.dimEnd));
  g_cfg.dimLevel = nvs.getUChar("dimLv", g_cfg.dimLevel);
  nvs.end();
}

ClockSettings settings_snapshot() {
  xSemaphoreTake(lock, portMAX_DELAY);
  ClockSettings c = g_cfg;
  xSemaphoreGive(lock);
  return c;
}

void settings_commit(const ClockSettings &c) {
  xSemaphoreTake(lock, portMAX_DELAY);
  g_cfg = c;
  xSemaphoreGive(lock);
  // 落盘放锁外：NVS 写入慢，不阻塞时钟任务
  nvs.begin("rclock", false);
  nvs.putString("ssid", c.ssid);
  nvs.putString("pass", c.pass);
  nvs.putString("tz",   c.tz);
  nvs.putString("ntp1", c.ntp1);
  nvs.putString("ntp2", c.ntp2);
  nvs.putUChar("bri",   c.brightness);
  nvs.putBool("blink",  c.blink);
  nvs.putBool("fmt24",  c.fmt24);
  nvs.putBool("blank",  c.blankLead);
  nvs.putBool("dimEn",  c.dimEnable);
  nvs.putString("dimS", c.dimStart);
  nvs.putString("dimE", c.dimEnd);
  nvs.putUChar("dimLv", c.dimLevel);
  nvs.end();
}

void settings_clearAll() {
  nvs.begin("rclock", false);
  nvs.clear();
  nvs.end();
}
