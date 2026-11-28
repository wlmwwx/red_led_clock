#pragma once

// ============================================================
// 硬件引脚 / 全局配置
// (段码映射在 include/segmap.h，那是实机调试时最常改的文件)
// ============================================================

// TM1629A 三线接口 —— ESP32-C3 需避开 GPIO6-11(flash)、18/19(USB)、20/21(UART0)
#define PIN_TM_STB  4
#define PIN_TM_CLK  5
#define PIN_TM_DIO  10

#define AP_SSID_PREFIX  "RedLedClock-"   // 配网热点名，后接 MAC 末 4 位
#define HOSTNAME        "redclock"       // mDNS: http://redclock.local
#define FIRMWARE_VER    "0.2.0"

// NTP 时间有效性判定阈值（晚于此时间点即认为已校准）
#define TIME_VALID_EPOCH 1700000000ULL   // 2023-11-14

// 开机阶段指示：全屏快闪 N 次 = 已走到第 N 步（1=显示就绪 2=网络栈就绪 3=HTTP就绪）。
// 没有串口时靠数闪光次数定位开机卡点。设为 0 可关闭（开机不再闪）。
#define BOOT_STAGE_INDICATOR 1

// FreeRTOS 任务参数
#define TASK_UI_STACK   4096
#define TASK_UI_PRIO    5                 // 时钟渲染最轻，放最高优先级
#define TASK_NET_STACK  8192
#define TASK_NET_PRIO   3
#define TASK_WEB_STACK  10240
#define TASK_WEB_PRIO   3
