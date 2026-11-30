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
  BootStage,   // 启动阶段指示：全屏快闪 d[0] 次（开机定位卡点用，不依赖 segmap.h）
  GoClock,     // 启动阶段指示结束，正式开始走时
};

struct UiCmd {
  UiCmdType type;
  int8_t d[4];        // Pattern: 0-9 数字，-1=灭，-2='-'; BootStage: 阶段号
  bool colon;         // Pattern: 冒号亮灭
  uint8_t addr, mask; // RawCell
  bool on;            // RawCell
  uint8_t bri;        // ProbeBri
};

void display_init();                    // 创建 UI 任务（含上电全屏自检）
void display_push(const UiCmd &c);      // 任意线程调用；队列满则丢弃
bool display_datePhase();              // 当前是不是日期相位（网页状态里显示用）
const char *display_shown();           // 当前屏幕内容，如 "12:34" / "1130"

// --- 启动阶段指示 -------------------------------------------------------
// 开机时全屏快闪 N 次 = "已经走到第 N 步"。没有串口/逻辑分析仪时，
// 数闪光次数就能判断卡在哪一步（1=显示就绪 2=网络栈就绪 3=HTTP 就绪）。
// 闪烁由 UI 任务驱动（独占总线），调用方会等它闪完再返回。
// 阶段号在 config.h 的 BOOT_STAGE_INDICATOR 里关掉后即变成空操作。
void display_stage(uint8_t n);   // 推进到第 n 步（阻塞到闪完，最多等 3 秒）
void display_go_clock();         // 阶段指示结束，正式开始走时
