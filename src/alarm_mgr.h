#pragma once
#include <stdint.h>
#include "config.h"

// 一组闹铃
struct Alarm {
  bool     enabled;    // 是否启用
  uint8_t  hour;       // 0-23
  uint8_t  minute;     // 0-59
  uint16_t duration;   // 持续秒数（默认 ALARM_DEFAULT_DURATION，上限 ALARM_MAX_DURATION）
  uint8_t  days;       // 星期位掩码：bit0=周日 … bit6=周六；0 = 只在当天响一次（响完自动关闭）
};

// 闹铃列表（最多 MAX_ALARMS 组）
struct AlarmList {
  uint8_t count;
  Alarm   items[MAX_ALARMS];
};

// 闹铃模块：到点驱动 GPIO3 上的蜂鸣器。
//
// 独立任务（alarm_mgr::begin() 里创建），每 200ms 查一次时间：
//   - 到点且当天的星期符合 → 开始响铃，蜂鸣器拉起，默认持续 60 秒
//   - 持续时间到 → 自动停
//   - 响铃期间这一组被删掉 → 自动停
//   - "只响一次"（星期掩码=0）的闹铃触发后自动关闭并落盘
//
// ⚠️ 闹铃**不放在 ClockSettings 里**，自己有一个 NVS 命名空间（"ralarm"）：
// 否则任何一方保存设置（设置页/闹铃页）都会把对方的快照一起写回去，
// 出现"保存后看不到以前设的闹铃"这类问题。
namespace alarm_mgr {

void       begin();            // 初始化 GPIO + 读 NVS + 起 alarm 任务（开机调用一次）
void       stop();             // 手动停掉正在响的闹铃（网页按钮）
void       test(uint16_t sec); // 试听：响 sec 秒（不改变已保存的闹铃）

bool       isRinging();        // 当前是否在响
int        ringingIndex();     // 正在响的是第几组，-1=没响，-2=试听
uint32_t   remainSec();        // 还要响几秒

AlarmList  list();             // 当前闹铃列表（副本）
void       save(const AlarmList &l);  // 保存（落盘 + 更新内存副本）
void       clear();            // 清空（恢复出厂时用）

}  // namespace alarm_mgr
