#include <Arduino.h>
#include "tm1629a.h"

namespace tm1629a {

static int pStb, pClk, pDio;

// 半周期 ~2µs ≈ 250kHz，远低于芯片上限(~1MHz)，留足余量
static inline void halfBit() { delayMicroseconds(2); }

// LSB first，DIO 建立后 CLK 上升沿被芯片采样
static void sendByte(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(pDio, (b >> i) & 0x01);
    halfBit();
    digitalWrite(pClk, HIGH);
    halfBit();
    digitalWrite(pClk, LOW);
    halfBit();
  }
}

// 一条命令：STB 拉低 → 传字节 → STB 拉高（此时 CLK 必须为低）
static void sendCmd(uint8_t c) {
  digitalWrite(pStb, LOW);
  halfBit();
  sendByte(c);
  digitalWrite(pStb, HIGH);
  halfBit();
}

void begin(int stb, int clk, int dio) {
  pStb = stb; pClk = clk; pDio = dio;
  pinMode(pStb, OUTPUT);
  pinMode(pClk, OUTPUT);
  pinMode(pDio, OUTPUT);
  digitalWrite(pStb, HIGH);
  digitalWrite(pClk, LOW);
  digitalWrite(pDio, LOW);
  displayOff();
}

void writeRam(const uint8_t ram[16]) {
  sendCmd(0x40);  // 数据命令：写显存、地址自增
  digitalWrite(pStb, LOW);
  halfBit();
  sendByte(0xC0);  // 地址命令：从 00H 开始，其后 16 字节连续写入
  for (uint8_t i = 0; i < 16; i++) sendByte(ram[i]);
  digitalWrite(pStb, HIGH);
  halfBit();
}

void setBrightness(uint8_t level) {
  sendCmd(0x88 | (level & 0x07));  // 显示控制命令：显示开 + 占空比档位
}

void displayOff() {
  sendCmd(0x80);  // 显示控制命令：显示关
}

}  // namespace tm1629a
