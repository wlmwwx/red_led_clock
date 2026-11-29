#pragma once
#include <stdint.h>

// 闹铃模块：到点驱动 GPIO3 上的蜂鸣器。
//
// 独立任务（alarm_mgr::begin() 里创建），每 200ms 查一次时间：
//   - 到点且当天的星期符合 → 开始响铃，蜂鸣器拉起，默认持续 60 秒
//   - 持续时间到 → 自动停
//   - 响铃期间这一组被删掉/被关掉 → 自动停
//   - "只响一次"（星期掩码=0）的闹铃触发后自动关闭并落盘
//
// 闹铃组本身存在 NVS 里（settings.* 的 ClockSettings::alarms），本模块只管触发。
namespace alarm_mgr {

void begin();           // 初始化 GPIO + 起 alarm 任务（开机调用一次）
void stop();            // 手动停掉正在响的闹铃（网页按钮）
void test(uint16_t sec); // 试听：响 sec 秒（不改变已保存的闹铃）

bool     isRinging();   // 当前是否在响
int      ringingIndex();// 正在响的是第几组，-1=没响，-2=试听
uint32_t remainSec();   // 还要响几秒

}  // namespace alarm_mgr
