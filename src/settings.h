#pragma once
#include <stdint.h>

// 所有可掉电保存的设置（NVS，命名空间 "rclock"）。
// 多线程访问规则：读用 settings_snapshot()（加锁拷贝），
// 写用 settings_commit()（加锁替换 + 落盘），不要直接摸 g_cfg。
//
// ⚠️ 闹铃**不在这里**：它有自己的模块和 NVS 命名空间（alarm_mgr.h）。
// 混在一起的话，任何一方保存设置都会把对方的快照一起写回去。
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
  bool dateShow;        // 时间/日期交替显示（日期显示月日）
  uint16_t dateInterval;// 交替间隔秒数（时间显示 N 秒，日期显示 N 秒）
  bool dimEnable;       // 夜间定时降亮度
  char dimStart[6];     // "HH:MM"
  char dimEnd[6];       // "HH:MM"（支持跨午夜，如 23:00→07:00）
  uint8_t dimLevel;     // 夜间亮度 0-7
};

extern ClockSettings g_cfg;

void settings_load();                            // 开机调用一次
ClockSettings settings_snapshot();               // 线程安全读取
void settings_commit(const ClockSettings &c);    // 线程安全替换 + NVS 落盘
void settings_clearAll();                        // 恢复出厂（含 WiFi 凭据）
