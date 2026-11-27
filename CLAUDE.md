# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## 项目性质

ESP32-C3 + TM1629A 四位共阴 7 段红色 LED 时钟。Arduino-esp32 (PlatformIO)，无 OTA、无测试框架。
源码注释、网页 UI、串口日志一律用中文——新增代码请保持同样风格。

## 常用命令

`pio` 不在 PATH 上，需用绝对路径 `~/.platformio/penv/bin/pio`：

```bash
~/.platformio/penv/bin/pio run                # 编译
~/.platformio/penv/bin/pio run -t upload      # 烧录
~/.platformio/penv/bin/pio device monitor     # 串口日志 (115200)
~/.platformio/penv/bin/pio run -t clean       # 全量重编（改了 segmap.h 后通常不必，改了 include/ 也建议）
```

烧录后设备自身会开热点 `RedLedClock-XXXX`（AP 口 `http://192.168.4.1`），联网后可用 `http://redclock.local`。

平台版本：`platform = espressif32` @ 7.1.3，核心 arduino-esp32 **2.0.17 (IDF 4.4)**。升级核心会破坏 `esp_sntp` 相关 API 调用（见下）。

## 架构

三个 FreeRTOS 任务（`include/config.h` 定义栈/优先级），`loop()` 里只有 `vTaskDelay(portMAX_DELAY)`：

| 任务 | 优先级 | 职责 |
|---|---|---|
| `ui` | 5 | 独占 TM1629A 总线：时钟渲染、冒号闪烁、夜间降亮度、探测工具 |
| `net` | 3 | WiFi STA/AP 状态机、captive portal DNS、SNTP 启停 |
| `web` | 3 | Arduino `WebServer`(80)：设置页 / 门户页 / 探测页 / JSON API |

跨线程只有两条通道，没有全局锁：

1. **显示**：`web` → `display_push(UiCmd)`（`xQueueSend`, 队列深 8, 满则丢弃）→ `ui` 任务消费。
   `shadow[16]` 显存影子是唯一写入方，只属于 `ui` 任务，所以显存访问天然无锁。
2. **设置**：`settings_snapshot()` 加锁拷贝出整个 `ClockSettings`；`settings_commit()` 加锁替换。
   **不要直接读写 `g_cfg`**（唯一例外：`display.cpp` 的 `ProbeBri` 分支直接读了 `g_cfg.brightness`，属已知特例）。

`display.cpp` 有渲染去重：只有字形/冒号状态真变了才全量写 16 字节显存，亮度变化单独发一条 `setBrightness`。
改渲染逻辑时注意 `lastFont`/`lastColon`/`lastValid`/`lastBri` 这几个影子变量——探测模式退出时必须重置 `lastValid`/`lastBri` 强制重画。

## 段码映射调试是本项目的核心工作流

`include/segmap.h` 是**实机调试时唯一需要改的文件**，且当前内容是**占位猜测值**（文件内有显著标注），必须以实测替换。

- 显存模型：16 字节 × 8 位。驱动假设「addr = SEG1-16，bit = GRID1-8」——**这个假设即使错了也不用改驱动**，因为映射表项就是「显存里任意字节的任意位」。
- `SEGMAP[4][7]`：4 位数字 × 7 段（固定顺序 a b c d e f g，对应 `FONT7_DIGITS` 的 bit0-bit6）→ `(addr, mask)`。
  位 0 = 最左（小时十位），位 3 = 最右（分钟个位）。
- `SEGMAP_COLON[2]`：两个秒点。硬件上若内部并联，两项填**同一个** `(addr, mask)` 即可。
- 探测流程：设备上开 `/probe` 页 → 自动扫描逐个点亮 (addr 0-15 × bit 0-7)，记录「哪盏灯亮」→ 填表 → 重新编译烧录 → 回探测页用 `12:34` / `88:88` / `----` 三个图案验证 → 点「退出探测/恢复时钟」。
- 探测页点亮的是**原始显存单元**（不经过映射表），测试图案才经过映射表——两者配合构成「从乱到对」的闭环。

## TM1629A 协议要点（`src/tm1629a.cpp`）

- 三线 bit-bang：STB 帧同步，CLK 上升沿采样，**LSB first**；命令之间 STB 必须回高。
- 数据命令 `0x40`（写显存 + 地址自增）/ `0x44`（固定地址，备用）/ `0x42`（读按键，未用）。
- 地址命令 `0xC0|addr`，其后连续写显存字节。
- 显示控制 `0x88|n`（开 + 占空比 n=0-7）/ `0x80`（关，显存保留）。
- 时序：软件半周期 2µs（≈250kHz），芯片上限约 1MHz。
- 只写不读，DIO 全程推挽输出是安全的（芯片仅在「读按键」命令期间才驱动 DIO）。

## 容易踩的坑

- **引脚**：C3 必须避开 GPIO6-11（内置 flash）、18/19（USB）、20/21（UART0 日志）。当前用 4/5/10。
- **串口无日志**：C3 原生 USB CDC。板子若是 USB-UART 桥，需在 `build_flags` 加 `-DARDUINO_USB_CDC_ON_BOOT=0`。
  `platformio.ini` 已设 `monitor_rts = 0` / `monitor_dtr = 0`，防止打开串口时误复位。
- **SNTP API**：`net_mgr.cpp` 用的是 IDF 4.4 版 `esp_sntp.h`（`esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL)`、`sntp_set_time_sync_notification_cb`）。
  换核心版本后 API 命名会变（3.x 把 `esp_sntp_*` 改成了 `esp_netif_sntp_*`，同步通知回调签名也变），以当版头文件为准。
- **时区**：POSIX TZ 串（`CST-8` = UTC+8，注意符号方向与 POSIX 相反）。用 `setenv("TZ", ...)` + `tzset()` 设置，`localtime_r()` 读取。
- **断电丢时间**：C3 无 RTC，冷启动未 NTP 校准前显示 `----`。`TIME_VALID_EPOCH` 是"是否已校准"的判据。
- **captive portal**：AP 模式下 `server.onNotFound` 把所有未知路径 302 重定向到门户根，这是安卓弹出配网页面的关键，不能省。
- **重启时机**：`web_app.cpp` 的重启一律用 `restartAtMs = millis() + 延迟` 延后执行，保证 HTTP 响应先送达。
- **WiFi 凭据**：由本项目自己的 NVS（命名空间 `rclock`）管理，`WiFi.persistent(false)` 避免核心重复落盘。
  `WiFi.setSleep(false)` 降低延迟抖动。
- **NVS 写入慢**：`settings_commit()` 刻意把落盘放在锁外，避免阻塞时钟任务。
- **网页资源全部内联**在 `web_app.cpp` 的 `R"HTML(...)HTML"` 原始字符串里（离线可用，无外部依赖）。改 UI 时注意 HTML 里用 `__VER__` 占位符替换版本号。
- `web_app.cpp` 的 JSON 手写拼接用固定大小栈缓冲（`hStatus` 的 `js[768]`）——加字段时要同步调大，否则被截断。

## 目录

```
platformio.ini
include/config.h    引脚、任务参数、热点名、版本号
include/segmap.h    ★ 段码映射表（实机调试唯一要改的文件）
src/main.cpp        setup(): settings_load → tm1629a::begin → display_init → web_app → net_mgr
src/settings.*      NVS 设置（snapshot/commit 互斥访问）
src/tm1629a.*       三线 bit-bang 驱动
src/display.*       逻辑帧缓冲 → 映射翻译 → 显存；UI 任务与命令队列
src/net_mgr.*       WiFi 状态机 / captive portal / SNTP
src/web_app.*       全部网页与 API
```
