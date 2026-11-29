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

// 闹铃在 NVS 里存成一个字符串（避免占用一堆零散 key）：
//   "启用,时,分,秒,星期掩码;..."   例如 "1,7,30,60,127;0,8,0,30,0"
static void encodeAlarms(const ClockSettings &c, char *dst, size_t n) {
  dst[0] = 0;
  size_t j = 0;
  for (uint8_t i = 0; i < c.alarmCount && i < MAX_ALARMS; i++) {
    const Alarm &a = c.alarms[i];
    int k = snprintf(dst + j, n - j, "%s%d,%u,%u,%u,%u", i ? ";" : "",
                     a.enabled ? 1 : 0, (unsigned)a.hour, (unsigned)a.minute,
                     (unsigned)a.duration, (unsigned)a.days);
    if (k < 0 || (size_t)k >= n - j) break;   // 放不下就截断，不越界
    j += (size_t)k;
  }
}

static void decodeAlarms(const char *s, ClockSettings &c) {
  c.alarmCount = 0;
  if (!s || !*s) return;
  char buf[320];
  strlcpy(buf, s, sizeof(buf));
  char *p = buf;
  while (p && *p && c.alarmCount < MAX_ALARMS) {
    char *semi = strchr(p, ';');
    if (semi) *semi = 0;
    int en = 0, h = 0, m = 0, d = 0, w = 0;
    if (sscanf(p, "%d,%d,%d,%d,%d", &en, &h, &m, &d, &w) == 5) {
      Alarm &a = c.alarms[c.alarmCount++];
      a.enabled  = en != 0;
      a.hour     = (uint8_t)constrain(h, 0, 23);
      a.minute   = (uint8_t)constrain(m, 0, 59);
      a.duration = (uint16_t)constrain(d, 1, ALARM_MAX_DURATION);
      a.days     = (uint8_t)constrain(w, 0, 127);
    }
    p = semi ? semi + 1 : nullptr;
  }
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
  applyDefaults();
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
  g_cfg.dimEnable  = nvs.getBool("dimEn",  g_cfg.dimEnable);
  loadStr(nvs, "dimS", g_cfg.dimStart, sizeof(g_cfg.dimStart), "23:00");
  loadStr(nvs, "dimE", g_cfg.dimEnd,   sizeof(g_cfg.dimEnd),   "07:00");
  g_cfg.dimLevel = nvs.getUChar("dimLv", g_cfg.dimLevel);
  char abuf[320];
  loadStr(nvs, "alarms", abuf, sizeof(abuf), "");
  decodeAlarms(abuf, g_cfg);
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
  char abuf[320];
  encodeAlarms(c, abuf, sizeof(abuf));
  nvs.putString("alarms", abuf);
  nvs.end();
}

void settings_clearAll() {
  nvs.begin("rclock", false);
  nvs.clear();
  nvs.end();
}
