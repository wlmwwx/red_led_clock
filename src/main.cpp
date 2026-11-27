#include <Arduino.h>
#include "config.h"
#include "settings.h"
#include "tm1629a.h"
#include "display.h"
#include "net_mgr.h"
#include "web_app.h"

// 任务分工（TM1629A 自带扫描，MCU 无需刷屏循环）：
//   ui  : 时钟渲染 + 冒号闪烁 + 夜间亮度 + 探测工具，独占显示总线
//   net : WiFi STA/AP 状态机 + captive portal DNS + SNTP
//   web : HTTP 服务（设置页/门户/探测页/API）
// 线程间通信：web → display_push(命令队列) → ui 消费；设置用 snapshot/commit。

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\n== 红灯钟 v%s ==\n", FIRMWARE_VER);

  settings_load();
  tm1629a::begin(PIN_TM_STB, PIN_TM_CLK, PIN_TM_DIO);
  display_init();   // 含 0.8s 全屏自检，随后创建 ui 任务
  web_app::begin();
  net_mgr::begin();
}

void loop() {
  vTaskDelay(portMAX_DELAY);  // 全部工作在任务里，loop 只挂起
}
