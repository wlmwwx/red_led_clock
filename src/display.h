#pragma once
#include <stdint.h>

// 逻辑显示层：独占 TM1629A 总线的 UI 任务（时钟渲染 + 探测工具）。
// 其他线程一律通过 display_push() 发命令，天然线程安全，不需要锁显存。

enum class UiCmdType : uint8_t {
  RawCell,     // 探测：点亮/熄灭显存任意原始单元（不经过映射表）
  ClearRaw,    // 探测：显存清零
  Pattern,     // 逻辑段测试图案（依赖 segmap.h 当前内容）
  ProbeBri,    // 探测期间临时亮度：0-7 档 / 8=显示关 / 255=恢复设置亮度
  ExitProbe,   // 退出探测模式，恢复时钟显示
};

struct UiCmd {
  UiCmdType type;
  int8_t d[4];        // Pattern: 0-9 数字，-1=灭，-2='-'
  bool colon;         // Pattern: 冒号亮灭
  uint8_t addr, mask; // RawCell
  bool on;            // RawCell
  uint8_t bri;        // ProbeBri
};

void display_init();                    // 创建 UI 任务（含上电全屏自检）
void display_push(const UiCmd &c);      // 任意线程调用；队列满则丢弃
