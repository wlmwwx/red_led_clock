#include <Arduino.h>
#include <string.h>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "display.h"
#include "config.h"
#include "segmap.h"
#include "tm1629a.h"
#include "settings.h"
#include "alarm_mgr.h"

static QueueHandle_t q;
static uint8_t shadow[16];  // 显存影子，唯一写入方是 UI 任务

// --- 探测模式：网页点亮/图案期间暂停时钟渲染，10 分钟无操作自动恢复 ---
static bool probeMode = false;
static uint32_t probeLastMs = 0;
static const uint32_t PROBE_TIMEOUT_MS = 10UL * 60 * 1000;

// --- 启动阶段指示：全屏快闪 N 次 = 已走到第 N 步 ---
// stageDone 由 UI 任务写、调用方读，用于判断"第 n 步的闪烁是否已经闪完"。
static volatile uint8_t stageDone = 0;
// 收到 GoClock 之前不渲染时钟：开机阶段指示期间屏幕保持干净，避免误读成故障
static bool clockStarted = false;

// --- 时钟渲染去重：只有画面真变了才碰总线 ---
static uint8_t lastFont[4];
static bool lastColon = false;
static bool lastValid = false;
static uint8_t lastBri = 0xFF;  // 0xFF = 未初始化，强制首次写入
static bool lastRing = false;   // 上一次渲染时的闹铃状态（变了就打日志）
static bool lastDatePhase = false;  // 上一次渲染时是不是日期相位（变了就打日志）

static uint8_t fontOf(int v) {
  if (v == -1) return SEG7_BLANK;
  if (v == -2) return SEG7_DASH;
  if (v < 0 || v > 9) return SEG7_BLANK;
  return FONT7_DIGITS[v];
}

// 按 segmap.h 把一个逻辑数字写进 shadow（段灭时清位，不扰动其他单元）
static void drawDigit(uint8_t pos, uint8_t font) {
  for (uint8_t s = 0; s < 7; s++) {
    const segcell_t &c = SEGMAP[pos][s];
    if (font & (1 << s)) shadow[c.addr] |= c.mask;
    else                 shadow[c.addr] &= (uint8_t)~c.mask;
  }
}

static void drawColon(bool on) {
  for (uint8_t i = 0; i < 2; i++) {
    const segcell_t &c = SEGMAP_COLON[i];
    if (on) shadow[c.addr] |= c.mask;
    else    shadow[c.addr] &= (uint8_t)~c.mask;
  }
}

static void flushRam() { tm1629a::writeRam(shadow); }

// 当前屏幕上的内容（5 个字符："HH:MM"，冒号位置空格表示灭）。
// 数码管没法从外面直接看，把渲染结果报出来，网页状态里就能确认到底显示了什么。
static char g_shown[8] = "     ";
const char *display_shown() { return g_shown; }

static bool dimNow(const ClockSettings &cfg) {
  if (!cfg.dimEnable) return false;
  time_t t = time(nullptr);
  if (t <= (time_t)TIME_VALID_EPOCH) return false;
  struct tm lt;
  localtime_r(&t, &lt);
  int cur = lt.tm_hour * 60 + lt.tm_min;
  int s = atoi(cfg.dimStart) * 60 + atoi(cfg.dimStart + 3);
  int e = atoi(cfg.dimEnd) * 60 + atoi(cfg.dimEnd + 3);
  return (s <= e) ? (cur >= s && cur < e) : (cur >= s || cur < e);  // 支持跨午夜
}

// 时间/日期交替：以 millis 为基准分相位（偶数相位=时间，奇数相位=日期）。
// 用"有没有冒号"区分两种画面：时间带冒号，日期不带。
static bool datePhaseNow(const ClockSettings &cfg) {
  if (!cfg.dateShow || cfg.dateInterval < 1) return false;
  uint32_t iv = (uint32_t)cfg.dateInterval * 1000UL;
  return (((millis() / iv) & 1) == 1);
}

static void renderClock() {
  ClockSettings cfg = settings_snapshot();

  // 闹铃响铃时整屏闪烁（正常时间 ⇄ 全灭），一眼就知道是闹铃在响
  bool ring = alarm_mgr::isRinging();
  if (ring != lastRing) {   // 状态变化打一条日志，串口上能确认闪烁确实在跑
    lastRing = ring;
    Serial.printf("[display] 闹铃%s\n", ring ? "开始（整屏闪烁）" : "结束");
  }
  bool ringShow = !ring || (((millis() / 400) & 1) == 0);

  // 未同步前显示 "----"（冒号灭），兼作"没网/没时间"状态指示
  int v[4] = {-2, -2, -2, -2};
  bool colon = false;
  uint8_t bri = cfg.brightness;

  // 时间/日期交替：以 millis 为基准分相位（偶数相位=时间，奇数相位=日期）。
  bool datePhase = datePhaseNow(cfg);
  if (datePhase != lastDatePhase) {
    lastDatePhase = datePhase;
    Serial.printf("[display] 切换到%s显示\n", datePhase ? "日期" : "时间");
  }

  if (time(nullptr) > (time_t)TIME_VALID_EPOCH) {
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    if (datePhase) {
      // 日期：月日。左边两位月、右边两位日；月的前导零按 blankLead 决定，
      // 日固定两位（05 就是 05，不写成 " 5"），冒号灭掉以示和时间的区别。
      int mo = lt.tm_mon + 1, d = lt.tm_mday;
      v[0] = mo / 10; v[1] = mo % 10; v[2] = d / 10; v[3] = d % 10;
      if (cfg.blankLead && v[0] == 0) v[0] = -1;
      colon = false;
    } else {
      int h = cfg.fmt24 ? lt.tm_hour : ((lt.tm_hour % 12 == 0) ? 12 : lt.tm_hour % 12);
      v[0] = h / 10; v[1] = h % 10;
      v[2] = lt.tm_min / 10; v[3] = lt.tm_min % 10;
      if (cfg.blankLead && v[0] == 0) v[0] = -1;
      colon = cfg.blink ? (((millis() / 500) & 1) == 0) : true;
    }
    if (dimNow(cfg)) bri = cfg.dimLevel;
  }

  if (!ringShow) {   // 响铃的"灭"相位：整屏清空
    for (int i = 0; i < 4; i++) v[i] = -1;
    colon = false;
  }

  uint8_t nf[4] = {fontOf(v[0]), fontOf(v[1]), fontOf(v[2]), fontOf(v[3])};
  // 记录本次渲染的字符（给 /api/status 用）
  {
    char s[6];
    for (int i = 0; i < 4; i++) {
      if (v[i] == -2)     s[i] = '-';
      else if (v[i] < 0)  s[i] = ' ';
      else                s[i] = (char)('0' + v[i]);
    }
    s[4] = colon ? ':' : ' ';
    s[5] = 0;
    strlcpy(g_shown, s, sizeof(g_shown));
  }
  if (!lastValid || memcmp(nf, lastFont, 4) != 0 || colon != lastColon) {
    memcpy(lastFont, nf, 4);
    lastColon = colon;
    lastValid = true;
    memset(shadow, 0, sizeof(shadow));
    for (int i = 0; i < 4; i++) drawDigit((uint8_t)i, nf[i]);
    drawColon(colon);
    flushRam();
  }
  if (bri != lastBri) {
    lastBri = bri;
    tm1629a::setBrightness(bri);
  }
}

static void handleCmd(const UiCmd &c) {
  probeLastMs = millis();
  switch (c.type) {
    case UiCmdType::RawCell:
      probeMode = true;
      if (c.addr < 16) {
        if (c.on) shadow[c.addr] |= c.mask;
        else      shadow[c.addr] &= (uint8_t)~c.mask;
        flushRam();
      }
      break;
    case UiCmdType::ClearRaw:
      probeMode = true;
      memset(shadow, 0, sizeof(shadow));
      flushRam();
      break;
    case UiCmdType::Pattern: {
      probeMode = true;
      memset(shadow, 0, sizeof(shadow));
      for (int i = 0; i < 4; i++) drawDigit((uint8_t)i, fontOf(c.d[i]));
      drawColon(c.colon);
      flushRam();
      break;
    }
    case UiCmdType::ProbeBri:
      probeMode = true;
      // 直接写、绕过去重（displayOff 后必须能再点亮）
      if (c.bri == 255)      { lastBri = g_cfg.brightness; tm1629a::setBrightness(g_cfg.brightness); }
      else if (c.bri == 8)   { tm1629a::displayOff(); }
      else                   { lastBri = c.bri; tm1629a::setBrightness(c.bri); }
      break;
    case UiCmdType::ExitProbe:
      probeMode = false;
      lastValid = false;   // 强制整屏重画
      lastBri = 0xFF;      // 强制重写亮度
      if (clockStarted) renderClock();
      break;
    case UiCmdType::BootStage:
      // 开机定位用：全屏快闪 c.d[0] 次。直接写原始显存单元，不经过映射表，
      // 所以还没填 segmap.h 也能看出闪烁次数。
      for (int i = 0; i < c.d[0]; i++) {
        memset(shadow, 0xFF, sizeof(shadow));
        flushRam();
        vTaskDelay(pdMS_TO_TICKS(120));
        memset(shadow, 0, sizeof(shadow));
        flushRam();
        vTaskDelay(pdMS_TO_TICKS(120));
      }
      if ((uint8_t)c.d[0] > stageDone) stageDone = (uint8_t)c.d[0];
      lastValid = false;   // 闪完强制整屏重画
      break;
    case UiCmdType::GoClock:
      clockStarted = true;
      lastValid = false;   // 强制整屏重画
      lastBri = 0xFF;      // 强制重写亮度
      renderClock();
      break;
  }
}

static void uiTask(void *) {
  UiCmd c;
  uint32_t lastTick = 0;
  for (;;) {
    if (xQueueReceive(q, &c, pdMS_TO_TICKS(100)) == pdTRUE) {
      handleCmd(c);
    }
    uint32_t now = millis();
    if (now - lastTick >= 100) {
      lastTick = now;
      if (probeMode && now - probeLastMs > PROBE_TIMEOUT_MS) {
        probeMode = false;
        lastValid = false;
        lastBri = 0xFF;
      }
      if (!probeMode && clockStarted) renderClock();
    }
  }
}

void display_init() {
  q = xQueueCreate(8, sizeof(UiCmd));
  memset(shadow, 0, sizeof(shadow));

  // 上电自检：点亮全部显存单元 0.8s（未用的 GRID 位写 1 无副作用），
  // 32 个灯只要有一个不亮就是坏点/断线，一眼定位
  uint8_t allOn[16];
  memset(allOn, 0xFF, sizeof(allOn));
  tm1629a::writeRam(allOn);
  tm1629a::setBrightness(g_cfg.brightness);
  delay(800);
  tm1629a::writeRam(shadow);

  xTaskCreate(uiTask, "ui", TASK_UI_STACK, nullptr, TASK_UI_PRIO, nullptr);
}

void display_push(const UiCmd &c) {
  xQueueSend(q, &c, 0);  // 探测命令丢了重发即可，不阻塞网页线程
}

bool display_datePhase() {
  return datePhaseNow(settings_snapshot());
}

// 推进到第 n 个启动阶段：全屏快闪 n 次，等闪完再返回。
// 关掉指示（BOOT_STAGE_INDICATOR=0）后是空操作，不影响开机流程。
void display_stage(uint8_t n) {
#if BOOT_STAGE_INDICATOR
  UiCmd c;
  memset(&c, 0, sizeof(c));
  c.type = UiCmdType::BootStage;
  c.d[0] = (int8_t)n;
  display_push(c);

  // 等 UI 任务把这一阶段的闪烁做完；最多等 3 秒，UI 任务卡住也不阻塞开机
  uint32_t t0 = millis();
  while (stageDone < n) {
    if (millis() - t0 > 3000) break;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
#else
  (void)n;
#endif
}

void display_go_clock() {
  UiCmd c;
  memset(&c, 0, sizeof(c));
  c.type = UiCmdType::GoClock;
  display_push(c);
}
