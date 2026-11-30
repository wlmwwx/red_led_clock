# 红灯钟 · red_led_clock

ESP32-C3 + TM1629A 四位共阴 7 段红色 LED 时钟。NTP 校时、Web 配网、Web 设置、
**多组闹铃**（GPIO3 驱动蜂鸣器）、内置**段码映射探测工具**（应对段码分布未实测的情况）。

- 框架：Arduino-esp32（PlatformIO），底层即 FreeRTOS，四个任务
- 显示：`HH:MM`，冒号两点 1Hz 闪烁（可关），前导零熄灭（可关），12/24h（可切）；
  可开启**时间/日期交替显示**（日期显示月日，间隔 1-600 秒可设）
- 亮度：0-7 共 8 档（TM1629A 占空比控制），支持夜间定时降亮度（支持跨午夜）
- 闹铃：最多 8 组，到点 GPIO3 驱动蜂鸣器，默认响 60 秒（每组可设 1-600 秒）
- 时间：NTP 校准（主 `ntp.aliyun.com` / 备 `pool.ntp.org`，可改），每 1h 重同步
- 断网：内部时钟继续走（约 1-2s/天漂移），静默重连；断电必丢时间（C3 无 RTC），
  冷启动未同步前显示 `----`
- 配网：无凭证或连不上（3 次 × 20s）→ 自动开热点 `RedLedClock-XXXX` + captive
  portal；联网后也可在设置页"重进配网模式"

## 硬件接线

| TM1629A 模块 | ESP32-C3 | 说明 |
|---|---|---|
| STB | GPIO4 | 片选/命令帧 |
| CLK | GPIO5 | 时钟（软件 bit-bang ~250kHz） |
| DIO | GPIO10 | 数据（只写，推挽输出即可） |
| VCC | 3V3 | TM1629A 支持 3.0-5.5V；5V 更亮但存在 VIH 电平匹配风险 |
| GND | GND | |

| 蜂鸣器 | ESP32-C3 | 说明 |
|---|---|---|
| + | 3V3 | 有源蜂鸣器模块（自带振荡器）直接供电 |
| - | GPIO3 | 高电平响（低触发的模块把 `config.h` 的 `BUZZER_ACTIVE_LOW` 改成 1） |
| | GND | 与开发板共地 |

引脚定义在 `include/config.h`。C3 要避开 GPIO6-11（内置 flash）、GPIO18/19
（USB）、GPIO20/21（UART0 日志）。

## 快速开始

```bash
pio run -t upload          # 烧录
pio device monitor         # 串口日志
```

首次开机流程：**全屏自检 0.8s**（32 个灯全亮，有坏点一眼可见）→ 随后全屏快闪
**1 次 / 2 次 / 3 次**（开机阶段指示，见下）→ 显示 `----` →
自动开热点 → 手机连接 `RedLedClock-XXXX`（开放网络）→ 自动弹出配置页（或手动
访问 `http://192.168.4.1`）→ 选 WiFi 保存 → 设备重启连网 → NTP 校时 → 正常走时。
之后访问 `http://redclock.local` 或局域网 IP 进设置页。

## 开机阶段指示（定位开机卡点）

开机时屏幕依次全屏快闪，**闪几次 = 走到了第几步**，不需要串口就能判断卡点。
闪的是原始显存单元，不依赖还没实测的 segmap.h 映射表。

| 看到 | 含义 |
|---|---|
| 0 次 | 卡在 `settings_load()` / `tm1629a::begin()` / 上电自检之前 |
| 1 次 | 显示和设置已就绪，卡在 `net_mgr::begin()`（网络栈初始化） |
| 2 次 | 网络栈就绪，卡在 `web_app::begin()` |
| 3 次 | 全部就绪，启动完成 |
| 3 次后正常走时、随后又重启 | net / web 任务内部崩溃（热点有没有出现可区分两者） |

不想开机闪灯：`include/config.h` 里把 `BOOT_STAGE_INDICATOR` 改成 0。

## 固件升级（Web OTA）

改完代码（比如调 `segmap.h`）不用再插 USB 烧录：设备开着 WiFi 时，直接在网页上传
`firmware.bin` 即可。

**操作**：设置页 → 「固件升级 →」→ 选 `.pio/build/red-led-clock/firmware.bin` → 开始升级。
上传完设备自动重启到新固件。

也可以在同一个页面点「**回退到出厂固件**」：设备会清空 otadata 启动记录并重启，
bootloader 按 IDF 的约定（otadata 为空 → 启动 factory 应用）回到 app0 槽里的出厂固件。

**原理**（`src/ota_mgr.cpp` + `src/web_app.cpp`）：

- 分区表有三个 app 槽（见 `partitions.csv`）：
  | 槽 | 类型 | 用途 |
  |---|---|---|
  | app0 | `factory` | 出厂固件，**永远保留**，兜底 |
  | app1 | `ota_0` | OTA 目标槽 1 |
  | app2 | `ota_1` | OTA 目标槽 2 |
- 上传用内置 `WebServer` 的 multipart 流式接口（每 1436 字节回调一次），
  写入交给 arduino-esp32 的 `Update` 类：它直接往目标槽写、逐扇区擦除，
  并把镜像头的前 16 字节留到最后才写回 —— 写到一半的固件不会被 bootloader 认成可启动镜像。
- 文件大小事先拿不到（multipart 的 `totalSize` 在开始时还是 0），所以用
  `Update.begin(UPDATE_SIZE_UNKNOWN)`，收尾时由核心按实际写入长度校验镜像并切换启动分区。
- 目标槽由 `esp_ota_get_next_update_partition()` 自动挑"当前没在跑的那个"，两个 OTA 槽轮着用。
- 升级失败/固件起不来都不会变砖：app0 的 factory 固件始终在，且 bootloader 带
  `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`，会回滚到上一个能启动的镜像。

**USB 烧录和 Web OTA 的关系**（容易踩的坑）：

IDF 的 otadata 分区是**追加写**的日志。PlatformIO 烧录时写的 boot_app0.bin 排在
Web OTA 追加的条目**前面**，bootloader 取最后一条有效记录 —— 直接 `pio run -t upload`
的话，设备会继续跑上次 OTA 写进去的旧固件，刚烧的 app0 不生效。

所以 `scripts/after_upload.py` 在 USB 烧录**之后**清掉 otadata（8KB，NVS 不受影响），
bootloader 没有启动分区记录就按约定启动 factory 应用，也就是刚烧进去的那份。
设置页的「状态」里能看到当前跑在哪个槽（`app0` = 出厂固件，`app1`/`app2` = OTA 槽）。

**已验证**：USB 烧录 → app0、Web OTA → app1、回退出厂 → app0 往返全部正常，
app0 的出厂固件保持完好；WiFi / NTP / Web 服务均正常。

## 闹铃

设置页 →「闹铃设置 →」（或直接访问 `http://<设备IP>/alarm`）。

最多 **8 组**闹铃，每组包含：

| 项 | 说明 | 默认 |
|---|---|---|
| 启用 | 关掉这组（保留设置，不删） | — |
| 时间 | `HH:MM` | 07:00 |
| 持续 | 响铃秒数，1-600 | 60 |
| 重复 | 星期多选；**一个都不勾 = 只在当天响一次** | 每天 |

行为：

- 到点后 GPIO3 拉高驱动蜂鸣器，屏幕**整屏闪烁**（正常时间 ⇄ 全灭），一眼能认出是闹铃
- 响够设定的秒数自动停；网页上也能随时「停止响铃」
- 「只响一次」（星期全不勾）的闹铃**响完自动关闭**并落盘，不会第二天再响
- 没校时（没网、刚开机）时不触发——没有可靠时间就没有"到点"可言
- 网页上有「试听蜂鸣器（2 秒）」，不用等到点就能确认蜂鸣器接好了

串口日志里能看到触发记录：

```
[alarm] 闹铃 #0 触发: 07:30 持续 60s
[alarm] 一次性闹铃 #0 已自动关闭
```

数据存在**独立的 NVS 命名空间** `ralarm`（键 `alarms`），是一条紧凑字符串：

```
启用,时,分,秒,星期掩码;...      例：1,7,30,60,127;0,22,0,120,0
```

星期掩码 bit0=周日 … bit6=周六，`0` 表示不按星期过滤（只响一次）。

> 闹铃**故意不放进**普通设置的结构体/命名空间：否则在设置页保存一次，就会把
> 当时的闹铃快照一起写回去，出现"保存后看不到以前设的闹铃"。现在设置页和闹铃页
> 各存各的，互不牵连。

实现见 `src/alarm_mgr.*`：独立的 `alarm` 任务每 200ms 查一次时间，
到点就把蜂鸣器拉起并记录开始时刻，时间到自动停。响铃状态用一个 `volatile` 标志
跨任务共享，显示层据此决定要不要整屏闪烁。

## 变砖自救

核心 sdkconfig 里 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`。如果分区表里没有
`factory` 应用，一旦 bootloader 把所有 app 判成 invalid/aborted 就没有可启动的备份
→ bootloader 调 `esp_restart()` → 无限重启，而且**重新烧录救不回来**（otadata
还是旧状态），只能整片擦除：

```bash
pio run -t erase      # 清掉 otadata 和 NVS
pio run -t upload
```

本项目用 `partitions.csv` 把 app0 保留为 `factory` 类型：factory 应用永远是
VALID 状态、不参与回滚，因此永远有一个能启动的兜底，不会再变砖；
它同时也是 Web OTA 的兜底槽（升级永远不动它）。

## 段码映射调试 SOP（核心工作流）

> 显存模型：TM1629A 显存 16 字节 × 8 位。驱动原本**假设**"地址 = SEG1-16，bit =
> GRID1-8"——**实测证明这个假设不成立**（本模块的接线是交错的，addr 里的段字母不
> 统一）。但这不影响使用：映射表项就是"显存里随便哪个字节哪个位"，照实测结果填表
> 即可，驱动代码一行都不用改。

1. **探测**：进 `http://<设备IP>/probe`，点"开始扫描"。屏幕上依次点亮各显存
   单元（addr 0-15 × bit 0-7，网页有当前坐标提示）。逐个记录：点亮的是
   **哪个数字的哪一段**（如 "addr3 bit0 = 第 2 位数字的 c 段"）。
   - 只想测某一点：手动填 addr/bit 点亮/熄灭。
   - 两个秒点若内部并联，会同时亮——两项填同一 (addr, mask) 即可。
2. **填表**：编辑 [`include/segmap.h`](include/segmap.h)（全项目唯一要改的文件）：
   - `SEGMAP[4][7]`：4 位数字 × 7 段（固定顺序 a b c d e f g）→ (addr, mask)
   - `SEGMAP_COLON[2]`：两个秒点
   - 表里现在是 **2026-11-28 实测值**（本模块：共用 29 格，闲置 addr1 bit7、
     addr3 bit6/bit7；两个秒点并联共用 addr1 bit6）。换显示板才需要重测。
3. **验证**：重编译烧录后回探测页点 `12:34` → `88:88` → `----`，三张图案都对
   即映射正确；然后点"退出探测/恢复时钟"回到正常走时。
4. 顺带用亮度滑条确认 8 档亮度都有效（档位与占空比的对应以实测为准）。

提示：探测页点亮的是原始显存单元，不经过映射表；测试图案才经过映射表——
两者配合正好是"从乱到对"的完整闭环。

## 设置项（网页可改，NVS 掉电保存）

| 项 | 说明 | 默认 |
|---|---|---|
| 亮度 | 0-7 档 | 4 |
| 冒号闪烁 | 1Hz，亮 0.5s 灭 0.5s | 开 |
| 24h 制 | 关闭则 12h（无 AM/PM 指示灯，有歧义） | 开 |
| 前导零熄灭 | 9:41 而非 09:41 | 开 |
| 日期交替 | 时间/日期(月日)轮流显示，间隔 1-600s；日期画面冒号灭 | 开（10s） |
| 夜间降亮度 | 起止 HH:MM（可跨午夜）+ 降后亮度 | 关（23:00-07:00 → 1 档） |
| 时区 | 预设下拉 + 自定义 POSIX TZ（如 `CST-8`） | CST-8 |
| NTP 服务器 | 主/备两个 | aliyun / pool |
| 闹铃 | 最多 8 组（时间/持续秒数/重复星期），见上面「闹铃」一节 | 无 |
| 维护 | 立即同步 NTP / 重进配网 / 重启 / 恢复出厂 | — |

## 任务结构

```
ui(优先级5)   时钟渲染/闪烁/夜间亮度/探测/闹铃闪烁  —— 独占 TM1629A 总线
alarm(4)      闹铃定时检查 + 蜂鸣器(GPIO3)驱动
net(3)        WiFi STA/AP 状态机 + portal DNS + SNTP 启停
web(3)        HTTP 服务（设置页/门户页/探测页/闹铃页/OTA/API）
                │ display_push(UiCmd)                 ┌────────────┐
                └────────命令队列──────────────────────▶│ ui 任务消费 │
```

- TM1629A 自带扫描/PWM，MCU 只在画面变化时全量写 16 字节显存（~0.3ms），
  无刷屏任务
- 显示访问全部走命令队列，无锁；设置结构体走 snapshot/commit 互斥拷贝
- 探测模式下时钟渲染暂停，10 分钟无操作自动恢复

## 目录结构

```
platformio.ini
partitions.csv     自定义分区表（factory + 两个 OTA 槽，防变砖、支持 Web OTA）
include/config.h    引脚、任务参数、热点名等全局配置
include/segmap.h    ★ 段码映射表（实机调试唯一要改的文件）
src/main.cpp        初始化
src/settings.*      NVS 设置（snapshot/commit 互斥访问）
src/tm1629a.*       三线 bit-bang 驱动（0x40/0x44 命令、0xC0 地址、0x8x 亮度）
src/display.*       逻辑帧缓冲 → 映射翻译 → 显存；UI 任务与命令队列
src/net_mgr.*       WiFi 状态机 / captive portal / SNTP
src/alarm_mgr.*     闹铃：定时检查 + 蜂鸣器驱动
src/ota_mgr.*       Web OTA 状态机（包装 arduino 的 Update 类）
src/web_app.*       全部网页与 API（纯内联 HTML，离线可用）
```

## TM1629A 协议速查

- 三线：STB 帧同步，CLK 上升沿采样，LSB first；命令间 STB 必须回高
- 数据命令 `0x40`（写显存+地址自增）/ `0x44`（固定地址）；`0x42` 读按键（未用）
- 地址命令 `0xC0|addr`，其后连续写显存字节
- 显示控制 `0x88|n`（开+占空比 n=0-7）/ `0x80`（关）
- 显存 16 字节 `0x00-0x0F`，每字节 8 位（本驱动假设 = SEG1-16 × GRID1-8）
- 时序余量：软件 bit-bang 半周期 2µs（250kHz），芯片上限 ~1MHz

## FAQ

- **串口设备号总在变**（`/dev/ttyACM0` / `ttyACM1` 换着来）：CH343 每次复位后
  CDC 会重新枚举，节点号会重排。用稳定路径 `/dev/serial/by-id/usb-1a86_USB_Single_Serial_*`，
  或者直接 `pio device monitor`（它自己找设备）。
- **串口没日志**：本板 `Serial` = **UART0(GPIO20/21)**，经板载 CH343(USB-UART 桥)
  出去，就是 `/dev/ttyACM*`，`pio device monitor` 直接能用。板级定义里带了
  `-DARDUINO_USB_MODE=1`（原生 USB-Serial-JTAG 可用，名为 `USBSerial`），但
  **不要**再加 `-DARDUINO_USB_CDC_ON_BOOT=1`：那会把 `Serial` 换成原生 USB 口，
  而这块板只有一个走 CH343 的 USB 口，等于什么都看不到。
  IDF 的 panic 回溯走 `esp_rom_printf`，也在 UART0 上 → CH343 能直接看到回溯。
- **一直重启**：先按上面"变砖自救"整片擦除；擦完还是重启，见下面两条。
- **只有 ESP-ROM 日志、App 一行都不输出、无限重启**：多半是 bootloader 的 SPI 模式
  选错了。PlatformIO 按 board 的 `build.flash_mode` 挑 bootloader（`dio_*.elf` /
  `qio_*.elf`），而本板 flash 芯片（0xC2/0x2016）**只能用 DIO**：换 QIO bootloader
  它就读不到 app，bootloader 直接 `esp_restart()`，于是完全静默地无限重启。
  现在 `platformio.ini` 用 `board = airm2m_core_esp32c3`（dio），并额外写死
  `board_build.boot = dio` 兜底。
- **启动时 lwIP assert**（`tcpip_send_msg_wait_sem ... Invalid mbox`）：web 任务在
  lwIP 的 TCP/IP 线程起来之前就 `server.begin()` 开 socket 了。两个任务优先级相同，
  谁先跑不确定。现在 `net_mgr::begin()` 会**同步**做 `WiFi.mode()` 把 TCP/IP 线程
  拉起来，并且 `main.cpp` 里 `net_mgr::begin()` 必须排在 `web_app::begin()` 前面
  —— 改启动顺序时留意这条。
- **太暗/太亮**：先调设置页亮度；仍不满意说明该档位占空比不合适，
  属 TM1629A 档位特性。
- **闹铃不响**：① 闹铃页上「试听蜂鸣器」先试；② 没校时（状态栏 NTP 未同步）不触发；
  ③ 「重复」里一天都没勾 = 只响一次，响完自动关闭了；④ 响铃时间到了但没声音，
  检查蜂鸣器接线和 `config.h` 里的 `BUZZER_ACTIVE_LOW`（低触发模块要改成 1）；
  ⑤ 无源蜂鸣器（不带振荡器）要靠方波驱动，把 `BUZZER_PWM` 改成 1。
- **时间不对**：先看设置页状态"上次校准"；时区选错最常见（中国应为 UTC+8）。
- **热点连上弹不出页面**：手动访问 `http://192.168.4.1`。
- **恢复出厂**：设置页"恢复出厂"按钮（清 WiFi + 全部设置）。

## 后续可做（未实现）

- 实体按键触发配网 / 切换显示 / 贪睡
- 光敏电阻自动亮度
- 闹铃贪睡（snooze）、铃声选择
