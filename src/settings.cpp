#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "settings.h"
#include "config.h"

ClockSettings g_cfg;

static Preferences nvs;
static SemaphoreHandle_t lock;
// NVS 单独一把锁：Preferences 是有状态的对象（begin/put/end），
// 网页线程和闹铃任务可能同时调 settings_commit()，共用一个实例会交错写坏。
static SemaphoreHandle_t nvsLock;

static void applyDefaults() {
  memset(&g_cfg, 0, sizeof(g_cfg));
  strlcpy(g_cfg.tz,   "CST-8",           sizeof(g_cfg.tz));
  strlcpy(g_cfg.ntp1, "ntp.aliyun.com",  sizeof(g_cfg.ntp1));
  strlcpy(g_cfg.ntp2, "pool.ntp.org",    sizeof(g_cfg.ntp2));
  g_cfg.brightness = 4;    // 中高档，红灯白天够亮
  g_cfg.blink      = true;
  g_cfg.fmt24      = true;
  g_cfg.blankLead  = true;
  g_cfg.dateShow   = true;  // 默认交替显示月日
  g_cfg.dateInterval = DATE_DEFAULT_INTERVAL;
  g_cfg.dimEnable  = false;  // 默认关：避免夜里调试时以为屏幕坏了
  strlcpy(g_cfg.dimStart, "23:00", sizeof(g_cfg.dimStart));
  strlcpy(g_cfg.dimEnd,   "07:00", sizeof(g_cfg.dimEnd));
  g_cfg.dimLevel = 1;
}

// 读一个字符串设置。键不存在时直接用默认值，不用 getString()——
// arduino 核心在 getString() 里遇到 NVS_NOT_FOUND 会打一条 error 级日志，
// 全新设备上开机就是一串 "nvs_get_str len fail: xxx NOT_FOUND"，看着像故障。
static void loadStr(Preferences &p, const char *key, char *dst, size_t dstlen, const char *def) {
  if (p.isKey(key)) {
    String s = p.getString(key, def);
    strlcpy(dst, s.c_str(), dstlen);
  } else {
    strlcpy(dst, def, dstlen);
  }
}

void settings_load() {
  lock = xSemaphoreCreateMutex();
  nvsLock = xSemaphoreCreateMutex();
  applyDefaults();
  xSemaphoreTake(nvsLock, portMAX_DELAY);
  nvs.begin("rclock", false);
  loadStr(nvs, "ssid", g_cfg.ssid, sizeof(g_cfg.ssid), "");
  loadStr(nvs, "pass", g_cfg.pass, sizeof(g_cfg.pass), "");
  loadStr(nvs, "tz",   g_cfg.tz,   sizeof(g_cfg.tz),   "CST-8");
  loadStr(nvs, "ntp1", g_cfg.ntp1, sizeof(g_cfg.ntp1), "ntp.aliyun.com");
  loadStr(nvs, "ntp2", g_cfg.ntp2, sizeof(g_cfg.ntp2), "pool.ntp.org");
  g_cfg.brightness = nvs.getUChar("bri",   g_cfg.brightness);
  g_cfg.blink      = nvs.getBool("blink",  g_cfg.blink);
  g_cfg.fmt24      = nvs.getBool("fmt24",  g_cfg.fmt24);
  g_cfg.blankLead  = nvs.getBool("blank",  g_cfg.blankLead);
  g_cfg.dateShow   = nvs.getBool("dtShow", g_cfg.dateShow);
  g_cfg.dateInterval = (uint16_t)constrain(nvs.getUChar("dtIv", (uint8_t)g_cfg.dateInterval),
                                            1, DATE_MAX_INTERVAL);
  g_cfg.dimEnable  = nvs.getBool("dimEn",  g_cfg.dimEnable);
  loadStr(nvs, "dimS", g_cfg.dimStart, sizeof(g_cfg.dimStart), "23:00");
  loadStr(nvs, "dimE", g_cfg.dimEnd,   sizeof(g_cfg.dimEnd),   "07:00");
  g_cfg.dimLevel = nvs.getUChar("dimLv", g_cfg.dimLevel);
  // 迁移清理：早期版本把闹铃存在这个命名空间里，现在挪到 "ralarm" 去了
  if (nvs.isKey("alarms")) nvs.remove("alarms");
  nvs.end();
  xSemaphoreGive(nvsLock);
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
  xSemaphoreTake(nvsLock, portMAX_DELAY);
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
  nvs.putBool("dtShow", c.dateShow);
  nvs.putUChar("dtIv",  (uint8_t)constrain(c.dateInterval, 1, DATE_MAX_INTERVAL));
  nvs.putBool("dimEn",  c.dimEnable);
  nvs.putString("dimS", c.dimStart);
  nvs.putString("dimE", c.dimEnd);
  nvs.putUChar("dimLv", c.dimLevel);
  nvs.end();
  xSemaphoreGive(nvsLock);
}

void settings_clearAll() {
  xSemaphoreTake(nvsLock, portMAX_DELAY);
  nvs.begin("rclock", false);
  nvs.clear();
  nvs.end();
  xSemaphoreGive(nvsLock);
}
