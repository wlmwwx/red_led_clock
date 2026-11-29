#pragma once
#include <stdint.h>
#include "config.h"

// 所有可掉电保存的设置（NVS，命名空间 "rclock"）。
// 多线程访问规则：读用 settings_snapshot()（加锁拷贝），
// 写用 settings_commit()（加锁替换 + 落盘），不要直接摸 g_cfg。

// 一组闹铃
struct Alarm {
  bool     enabled;    // 是否启用
  uint8_t  hour;       // 0-23
  uint8_t  minute;     // 0-59
  uint16_t duration;   // 持续秒数（默认 ALARM_DEFAULT_DURATION，上限 ALARM_MAX_DURATION）
  uint8_t  days;       // 星期位掩码：bit0=周日 … bit6=周六；0 = 只在当天响一次（响完自动关闭）
};

struct ClockSettings {
  char ssid[33];        // WiFi 凭据（WiFi SSID 最长 32）
  char pass[65];        // WPA2 密码最长 64
  char tz[48];          // POSIX TZ 串，如 "CST-8"（=UTC+8）
  char ntp1[48];
  char ntp2[48];
  uint8_t brightness;   // 0-7
  bool blink;           // 冒号 1Hz 闪烁
  bool fmt24;           // true=24 小时制
  bool blankLead;       // 熄灭小时前导零（9:41 而非 09:41）
  bool dimEnable;       // 夜间定时降亮度
  char dimStart[6];     // "HH:MM"
  char dimEnd[6];       // "HH:MM"（支持跨午夜，如 23:00→07:00）
  uint8_t dimLevel;     // 夜间亮度 0-7
  uint8_t alarmCount;   // 已配置的闹铃组数
  Alarm   alarms[MAX_ALARMS];
};

extern ClockSettings g_cfg;

void settings_load();                            // 开机调用一次
ClockSettings settings_snapshot();               // 线程安全读取
void settings_commit(const ClockSettings &c);    // 线程安全替换 + NVS 落盘
void settings_clearAll();                        // 恢复出厂（含 WiFi 凭据）
