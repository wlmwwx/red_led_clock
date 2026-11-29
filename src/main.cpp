#include <Arduino.h>
#include "config.h"
#include "settings.h"
#include "tm1629a.h"
#include "display.h"
#include "net_mgr.h"
#include "web_app.h"
#include "alarm_mgr.h"

// 任务分工（TM1629A 自带扫描，MCU 无需刷屏循环）：
//   ui   : 时钟渲染 + 冒号闪烁 + 夜间亮度 + 探测工具，独占显示总线
//   net  : WiFi STA/AP 状态机 + captive portal DNS + SNTP
//   web  : HTTP 服务（设置页/门户/探测/闹铃/OTA/API）
//   alarm: 闹铃定时检查 + 蜂鸣器驱动
// 线程间通信：web → display_push(命令队列) → ui 消费；设置用 snapshot/commit。

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\n== 红灯钟 v%s ==\n", FIRMWARE_VER);

  settings_load();
  tm1629a::begin(PIN_TM_STB, PIN_TM_CLK, PIN_TM_DIO);
  display_init();   // 含 0.8s 全屏自检，随后创建 ui 任务（此时还没开始走时）
  alarm_mgr::begin();   // 蜂鸣器 GPIO 初始化 + 闹铃任务（默认不响）

  // 开机阶段指示：全屏快闪 N 次 = 已走到第 N 步。
  // 没有串口/逻辑分析仪时，数闪光次数就能定位卡在哪一步。
  display_stage(1);            // 显示 + 设置就绪
  net_mgr::begin();            // 内部同步初始化网络栈（起 lwIP TCP/IP 线程）
  display_stage(2);            // 网络栈就绪
  web_app::begin();            // 必须在网络栈之后：server.begin() 要开 socket
  display_stage(3);            // HTTP 任务已创建
  display_go_clock();          // 正式开始走时

  Serial.printf("[boot] 启动完成\n");
}

void loop() {
  vTaskDelay(portMAX_DELAY);  // 全部工作在任务里，loop 只挂起
}
