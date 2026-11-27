#pragma once
#include <stdint.h>

// TM1629A 底层驱动：三线 bit-bang（STB/CLK/DIO），只写不读（不使用按键扫描）。
// DIO 全程推挽输出是安全的：TM1629A 仅在"读按键"命令期间才驱动 DIO。
namespace tm1629a {

void begin(int stb, int clk, int dio);
void writeRam(const uint8_t ram[16]);  // 全量写 16 字节显存（地址自增模式）
void setBrightness(uint8_t level);     // 0-7，占空比档位（显示开）
void displayOff();                     // 显示关（显存内容保留）

}  // namespace tm1629a
