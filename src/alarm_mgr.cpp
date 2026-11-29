#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <time.h>
#include "alarm_mgr.h"
#include "config.h"

// 闹铃的存储：独立 NVS 命名空间 "ralarm"，键 "alarms"。
// 故意不放在 ClockSettings 里——设置页和闹铃页各保存各的，互不牵连。
namespace alarm_mgr {

static const char *NVS_NS  = "ralarm";
static const char *NVS_KEY = "alarms";

static SemaphoreHandle_t lock = nullptr;
static AlarmList g_list;              // 内存副本：唯一的读来源

static volatile bool     ringing     = false;
static volatile int      ringIdx     = -1;   // 正在响的闹铃序号；-2 = 试听
static uint32_t          ringStartMs = 0;
static uint16_t          ringDurSec  = ALARM_DEFAULT_DURATION;

// 上次触发时的"绝对分钟"，防止同一分钟内被反复触发
static uint64_t lastFireMin = 0;
static uint8_t  lastFireIdx = 0xFF;

// --- NVS 编解码 ---
// 存成一条紧凑字符串："启用,时,分,秒,星期掩码;..."
// 例："1,7,30,60,127;0,22,0,120,0"
static void encode(const AlarmList &l, char *dst, size_t n) {
  dst[0] = 0;
  size_t j = 0;
  for (uint8_t i = 0; i < l.count && i < MAX_ALARMS; i++) {
    const Alarm &a = l.items[i];
    int k = snprintf(dst + j, n - j, "%s%d,%u,%u,%u,%u", i ? ";" : "",
                     a.enabled ? 1 : 0, (unsigned)a.hour, (unsigned)a.minute,
                     (unsigned)a.duration, (unsigned)a.days);
    if (k < 0 || (size_t)k >= n - j) break;   // 放不下就截断，不越界
    j += (size_t)k;
  }
}

static void decode(const char *s, AlarmList &l) {
  l.count = 0;
  if (!s || !*s) return;
  char buf[320];
  strlcpy(buf, s, sizeof(buf));
  char *p = buf;
  while (p && *p && l.count < MAX_ALARMS) {
    char *semi = strchr(p, ';');
    if (semi) *semi = 0;
    int en = 0, h = 0, m = 0, d = 0, w = 0;
    if (sscanf(p, "%d,%d,%d,%d,%d", &en, &h, &m, &d, &w) == 5) {
      Alarm &a = l.items[l.count++];
      a.enabled  = en != 0;
      a.hour     = (uint8_t)constrain(h, 0, 23);
      a.minute   = (uint8_t)constrain(m, 0, 59);
      a.duration = (uint16_t)constrain(d, 1, ALARM_MAX_DURATION);
      a.days     = (uint8_t)constrain(w, 0, 127);
    }
    p = semi ? semi + 1 : nullptr;
  }
}

static void loadFromNvs() {
  Preferences p;
  char buf[320] = {0};
  if (p.begin(NVS_NS, false)) {
    if (p.isKey(NVS_KEY)) {
      String s = p.getString(NVS_KEY, "");
      strlcpy(buf, s.c_str(), sizeof(buf));
    }
    p.end();
  }
  decode(buf, g_list);
}

static void saveToNvs(const char *buf) {
  Preferences p;
  if (p.begin(NVS_NS, false)) {
    p.putString(NVS_KEY, buf);
    p.end();
  }
}

// --- 蜂鸣器 ---
static void buzzerRaw(bool on) {
#if BUZZER_PWM
  // 无源蜂鸣器：LEDC 输出方波。有源蜂鸣器保持 BUZZER_PWM=0（直接电平控制）。
  ledcWrite(BUZZER_CH, on ? BUZZER_DUTY : 0);
#else
  if (BUZZER_ACTIVE_LOW) digitalWrite(PIN_BUZZER, on ? LOW : HIGH);
  else                    digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
#endif
}

// 调用方必须持有 lock
static void stopLocked() {
  ringing = false;
  ringIdx = -1;
  buzzerRaw(false);
}

static void alarmTask(void *);

void begin() {
  lock = xSemaphoreCreateMutex();
  loadFromNvs();
  pinMode(PIN_BUZZER, OUTPUT);
#if BUZZER_PWM
  ledcSetup(BUZZER_CH, BUZZER_FREQ, 10);
  ledcAttachPin(PIN_BUZZER, BUZZER_CH);
  ledcWrite(BUZZER_CH, 0);
#else
  buzzerRaw(false);
#endif
  Serial.printf("[alarm] 已加载 %u 组闹铃\n", g_list.count);
  xTaskCreate(alarmTask, "alarm", TASK_ALARM_STACK, nullptr, TASK_ALARM_PRIO, nullptr);
}

void stop() {
  if (!lock) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  stopLocked();
  xSemaphoreGive(lock);
}

void test(uint16_t sec) {
  if (!lock) return;
  if (!sec) sec = 2;
  xSemaphoreTake(lock, portMAX_DELAY);
  ringing = true;
  ringIdx = -2;          // 试听
  ringStartMs = millis();
  ringDurSec = sec;
  buzzerRaw(true);
  xSemaphoreGive(lock);
}

bool isRinging() { return ringing; }

int ringingIndex() { return ringIdx; }

uint32_t remainSec() {
  if (!ringing) return 0;
  uint32_t used = (millis() - ringStartMs) / 1000;
  return (ringDurSec > used) ? (ringDurSec - used) : 0;
}

AlarmList list() {
  AlarmList l;
  if (!lock) { l.count = 0; return l; }
  xSemaphoreTake(lock, portMAX_DELAY);
  l = g_list;
  xSemaphoreGive(lock);
  return l;
}

void save(const AlarmList &l) {
  if (!lock) return;
  char buf[320];
  xSemaphoreTake(lock, portMAX_DELAY);
  g_list = l;
  if (g_list.count > MAX_ALARMS) g_list.count = MAX_ALARMS;
  encode(g_list, buf, sizeof(buf));   // 编码在锁内做，落盘在锁外
  xSemaphoreGive(lock);
  saveToNvs(buf);
  Serial.printf("[alarm] 已保存 %u 组闹铃\n", g_list.count);
}

void clear() {
  AlarmList l{};
  l.count = 0;
  save(l);
}

// --- 定时检查 ---
// 由 alarm 任务每 200ms 调一次。
static void tick() {
  if (!lock) return;

  time_t t = time(nullptr);
  bool haveTime = (t > (time_t)TIME_VALID_EPOCH);
  struct tm lt;
  if (haveTime) localtime_r(&t, &lt);
  uint64_t minute = (uint64_t)t / 60;

  int  fireIdx = -1;
  uint16_t fireDur = 0;
  int  oneShotDone = -1;   // 响完要自动关闭的一次性闹铃

  xSemaphoreTake(lock, portMAX_DELAY);

  // 1) 响铃中：时间到、或这一组被删掉 → 停
  //    ringIdx == -2 是"试听"，不属于任何已保存的闹铃组，只按时间停。
  //    注意这里只看"这一组还在不在"，不看 enabled —— 一次性闹铃是响完才关闭的，
  //    如果这里看 enabled，它会在触发瞬间就被判成"不存在"而秒停。
  if (ringing) {
    bool still = (ringIdx == -2) || (ringIdx >= 0 && ringIdx < g_list.count);
    uint32_t elapsed = millis() - ringStartMs;
    if (!still || elapsed >= (uint32_t)ringDurSec * 1000UL) {
      int doneIdx = ringIdx;
      stopLocked();
      // "只响一次"的闹铃：响完自动关闭
      if (doneIdx >= 0 && doneIdx < g_list.count && g_list.items[doneIdx].days == 0) {
        oneShotDone = doneIdx;
      }
    }
  }

  // 2) 到点了？逐组检查
  if (haveTime && !ringing) {
    for (uint8_t i = 0; i < g_list.count && i < MAX_ALARMS; i++) {
      const Alarm &a = g_list.items[i];
      if (!a.enabled) continue;
      if (a.hour != lt.tm_hour || a.minute != lt.tm_min) continue;
      // days = 0 → 只在当天响一次（不按星期过滤）
      if (a.days != 0 && !((a.days >> lt.tm_wday) & 1)) continue;
      if (lastFireIdx == i && lastFireMin == minute) continue;   // 同一分钟只触发一次
      lastFireIdx = i;
      lastFireMin = minute;
      fireIdx = i;
      fireDur = a.duration ? a.duration : ALARM_DEFAULT_DURATION;
      break;
    }
  }

  if (fireIdx >= 0) {
    ringing = true;
    ringIdx = fireIdx;
    ringStartMs = millis();
    ringDurSec = fireDur;
    buzzerRaw(true);
    Serial.printf("[alarm] 闹铃 #%d 触发: %02u:%02u 持续 %us\n",
                  fireIdx, g_list.items[fireIdx].hour, g_list.items[fireIdx].minute,
                  (unsigned)ringDurSec);
  }

  xSemaphoreGive(lock);

  // 3) "只响一次"的闹铃响完后自动关闭
  if (oneShotDone >= 0) {
    AlarmList l = list();
    if (oneShotDone < l.count && l.items[oneShotDone].enabled) {
      l.items[oneShotDone].enabled = false;
      save(l);
      Serial.printf("[alarm] 一次性闹铃 #%d 已自动关闭\n", oneShotDone);
    }
  }
}

static void alarmTask(void *) {
  for (;;) {
    tick();
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

}  // namespace alarm_mgr
