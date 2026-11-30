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
#define FIRMWARE_VER    "0.4.0"

// NTP 时间有效性判定阈值（晚于此时间点即认为已校准）
#define TIME_VALID_EPOCH 1700000000ULL   // 2023-11-14

// 开机阶段指示：全屏快闪 N 次 = 已走到第 N 步（1=显示就绪 2=网络栈就绪 3=HTTP就绪）。
// 没有串口时靠数闪光次数定位开机卡点。设为 0 可关闭（开机不再闪）。
#define BOOT_STAGE_INDICATOR 1

// ============================================================
// 蜂鸣器 / 闹铃
// ============================================================
// 蜂鸣器接 GPIO3（低电平触发的三极管模块把 GPIO3 拉低就响）。
#define PIN_BUZZER        3
#define BUZZER_ACTIVE_LOW 0     // 1 = 低电平响（模块是低触发时改成 1）
#define BUZZER_PWM        0     // 1 = 用 LEDC 输出方波（无源蜂鸣器才需要，有源蜂鸣器保持 0）
#define BUZZER_FREQ       2048  // PWM 频率 Hz（BUZZER_PWM=1 时用）
#define BUZZER_CH         0     // LEDC 通道（BUZZER_PWM=1 时用）
#define BUZZER_DUTY       512   // 占空比 0-1023（BUZZER_PWM=1 时用，512≈50%）

#define MAX_ALARMS             8  // 最多几组闹铃
#define ALARM_DEFAULT_DURATION 60 // 闹铃默认持续秒数（可在网页里改）
#define ALARM_MAX_DURATION     600 // 闹铃最长持续秒数

// ============================================================
// 日期交替显示
// ============================================================
// 开启后屏幕上每 DATE_DEFAULT_INTERVAL 秒在"时间"和"日期(月日)"之间切换一次。
#define DATE_DEFAULT_INTERVAL 10   // 默认交替间隔（秒）
#define DATE_MAX_INTERVAL     600  // 交替间隔上限（秒）

// FreeRTOS 任务参数
#define TASK_UI_STACK   4096
#define TASK_UI_PRIO    5                 // 时钟渲染最轻，放最高优先级
#define TASK_NET_STACK  8192
#define TASK_NET_PRIO   3
#define TASK_WEB_STACK  10240
#define TASK_WEB_PRIO   3
#define TASK_ALARM_STACK 3072
#define TASK_ALARM_PRIO  4               // 闹铃要准时，比 net/web 高一点
