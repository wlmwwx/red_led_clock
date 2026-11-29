#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <time.h>
#include "alarm_mgr.h"
#include "config.h"
#include "settings.h"

namespace alarm_mgr {

static SemaphoreHandle_t lock = nullptr;

static volatile bool     ringing     = false;
static volatile int      ringIdx     = -1;   // 正在响的闹铃序号；-2 = 试听
static uint32_t          ringStartMs = 0;
static uint16_t          ringDurSec  = ALARM_DEFAULT_DURATION;

// 上次触发时的"绝对分钟"，防止同一分钟内被反复触发
static uint64_t lastFireMin = 0;
static uint8_t  lastFireIdx = 0xFF;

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
  pinMode(PIN_BUZZER, OUTPUT);
#if BUZZER_PWM
  ledcSetup(BUZZER_CH, BUZZER_FREQ, 10);
  ledcAttachPin(PIN_BUZZER, BUZZER_CH);
  ledcWrite(BUZZER_CH, 0);
#else
  buzzerRaw(false);
#endif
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

// --- 定时检查 ---
// 由 alarm 任务每 200ms 调一次。
static void tick() {
  if (!lock) return;

  // 设置快照在锁外取：settings_commit() 自己会拿 settings 锁，
  // 如果这里拿着 alarm 锁再去拿 settings 锁，就和网页线程形成锁顺序反转的风险。
  ClockSettings cfg = settings_snapshot();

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
    bool still = (ringIdx == -2) || (ringIdx >= 0 && ringIdx < cfg.alarmCount);
    uint32_t elapsed = millis() - ringStartMs;
    if (!still || elapsed >= (uint32_t)ringDurSec * 1000UL) {
      int doneIdx = ringIdx;
      stopLocked();
      // "只响一次"的闹铃：响完自动关闭（下一轮 tick 才落盘）
      if (doneIdx >= 0 && doneIdx < cfg.alarmCount && cfg.alarms[doneIdx].days == 0) {
        oneShotDone = doneIdx;
      }
    }
  }

  // 2) 到点了？逐组检查
  if (haveTime && !ringing) {
    for (uint8_t i = 0; i < cfg.alarmCount && i < MAX_ALARMS; i++) {
      const Alarm &a = cfg.alarms[i];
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
                  fireIdx, cfg.alarms[fireIdx].hour, cfg.alarms[fireIdx].minute,
                  (unsigned)ringDurSec);
  }

  xSemaphoreGive(lock);

  // 3) "只响一次"的闹铃响完后自动关闭（落盘在锁外，避免和 settings 锁嵌套）
  if (oneShotDone >= 0) {
    ClockSettings c2 = settings_snapshot();
    if (oneShotDone < c2.alarmCount && c2.alarms[oneShotDone].enabled) {
      c2.alarms[oneShotDone].enabled = false;
      settings_commit(c2);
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
