# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## 项目性质

ESP32-C3 + TM1629A 四位共阴 7 段红色 LED 时钟。Arduino-esp32 (PlatformIO)。
**支持 Web OTA**（自己实现的，见下）和**多组闹铃**（GPIO3 驱动蜂鸣器，见下），
**没有自动化测试框架**——验证靠实机 + headless Chrome。
源码注释、网页 UI、串口日志一律用中文——新增代码请保持同样风格。

## 常用命令

`pio` 不在 PATH 上，需用绝对路径 `~/.platformio/penv/bin/pio`：

```bash
~/.platformio/penv/bin/pio run                # 编译
~/.platformio/penv/bin/pio run -t upload      # 烧录（会自动清 otadata，见"Web OTA"）
~/.platformio/penv/bin/pio device monitor     # 串口日志 (115200)
~/.platformio/penv/bin/pio run -t erase        # 整片擦除（变砖自救专用，会连 WiFi 凭据一起清）
~/.platformio/penv/bin/pio run -t clean        # 全量重编（改了 include/ 建议）
```

**改完代码怎么发到设备上**：改 `include/segmap.h` 这类只需重编译的部分 → `pio run` →
可以直接在网页「固件升级」上传 `firmware.bin`（Web OTA，不用插 USB）；要改 `src/` 里的逻辑
则需要 USB 烧录（`pio run -t upload`）。两种方式都用「app0 = factory 兜底 + 两个 OTA 槽」的分区表。

烧录后设备若没有 WiFi 凭据会开热点 `RedLedClock-XXXX`（AP 口 `http://192.168.4.1`），
联网后可用 `http://redclock.local`；**IP 由 DHCP 分配，会变**，别写死。

平台版本：`platform = espressif32` @ 7.1.3，核心 arduino-esp32 **2.0.17 (IDF 4.4)**。升级核心会破坏 `esp_sntp` 相关 API 调用（见下）。

## 网页改动怎么验证

没有自动化测试框架。改完 `web_app.cpp` 除了肉眼点，还可以用 headless Chrome + CDP 真跑一遍：

```bash
google-chrome --headless=new --disable-gpu --remote-debugging-port=9222 \
    --user-data-dir=/tmp/chrome-prof about:blank &
```

Node 侧用**内置的 `WebSocket`**（Node ≥ 22）连 `http://127.0.0.1:9222/json` 里拿到的
`webSocketDebuggerUrl`，发 CDP 命令（`Page.navigate` / `Runtime.evaluate`）就能在页面里执行 JS
并把结果读回来。

要点：**光看"结果对"没有说服力，要同时证明"触发条件真的发生了"**。比如验证
「轮询不覆盖用户输入」时，除了确认输入框的值没被改掉，还要读状态栏里的运行秒数确认
轮询确实跑过了——否则测试可能只是因为轮询压根没触发而"通过"。

**验证闹铃**（这类"到点才发生"的功能尤其要证明触发条件真的成立）：

```bash
# 1) 把闹铃设到 1-2 分钟以后（星期掩码 0 = 只响一次）
curl -X POST -d "alarms=1,7,30,60,127" http://<IP>/api/alarms
# 2) 同时盯着串口日志，应看到 "[alarm] 闹铃 #0 触发: 07:30 持续 60s"
# 3) /api/status 的 ring/ringSec 在响铃期间应为 1 / 递减
```

只听日志不够：还要确认响铃**持续了设定的时长**（曾经因为一次性闹铃在触发瞬间就被
自动关闭，响了 0.2 秒就停，日志里"触发"看起来一切正常）。

## 架构

三个 FreeRTOS 任务（`include/config.h` 定义栈/优先级），`loop()` 里只有 `vTaskDelay(portMAX_DELAY)`：

| 任务 | 优先级 | 职责 |
|---|---|---|
| `ui` | 5 | 独占 TM1629A 总线：时钟渲染、冒号闪烁、夜间降亮度、探测工具、闹铃闪烁 |
| `alarm` | 4 | 闹铃定时检查（200ms 一拍）+ 蜂鸣器 GPIO3 驱动 |
| `net` | 3 | WiFi STA/AP 状态机、captive portal DNS、SNTP 启停 |
| `web` | 3 | Arduino `WebServer`(80)：设置页 / 门户页 / 探测页 / 闹铃页 / OTA 升级页 / JSON API |

网页有 5 个页面，全部是 `web_app.cpp` 里内联的原始字符串：设置页 `/`、配网门户 `/`（AP 模式
首页）、段码探测 `/probe`、闹铃 `/alarm`、固件升级 `/ota`。

跨线程只有两条通道，没有全局锁：

1. **显示**：`web` → `display_push(UiCmd)`（`xQueueSend`, 队列深 8, 满则丢弃）→ `ui` 任务消费。
   `shadow[16]` 显存影子是唯一写入方，只属于 `ui` 任务，所以显存访问天然无锁。
2. **设置**：`settings_snapshot()` 加锁拷贝出整个 `ClockSettings`；`settings_commit()` 加锁替换。
   **不要直接读写 `g_cfg`**（唯一例外：`display.cpp` 的 `ProbeBri` 分支直接读了 `g_cfg.brightness`，属已知特例）。
   闹铃不在这个结构体里（见下面"闹铃"一节）。
3. **闹铃**：`alarm_mgr::list()` 返回闹铃列表的副本（模块内部有锁），
   `alarm_mgr::save(l)` 落盘；`alarm_mgr::isRinging()` 读一个 `volatile bool`，谁都能读。

⚠️ **启动顺序是硬约束**：`main.cpp` 里 `net_mgr::begin()` 必须排在 `web_app::begin()` 前面，
且 `net_mgr::begin()` 内部**同步**调用 `WiFi.mode()`。原因：第一次 `WiFi.mode()` 会触发
`wifiLowLevelInit()` → `esp_netif_init()` → 启动 lwIP 的 TCP/IP 线程；而 `web` 任务的
`server.begin()` 要开 socket → `netconn_apimsg()` → `tcpip_send_msg_wait_sem()`。
TCP/IP 线程没起来时 lwIP 直接 assert（`tcpip_send_msg_wait_sem ... Invalid mbox`）→ panic 复位。
两个任务优先级相同，谁先跑不确定，所以网络栈必须在建任务前就绪。

`display.cpp` 有渲染去重：只有字形/冒号状态真变了才全量写 16 字节显存，亮度变化单独发一条 `setBrightness`。
改渲染逻辑时注意 `lastFont`/`lastColon`/`lastValid`/`lastBri` 这几个影子变量——探测模式退出时必须重置 `lastValid`/`lastBri` 强制重画。

另外 `clockStarted` 标志控制"是否渲染时钟"：开机阶段指示期间（收到 `GoClock` 之前）不渲染，
屏幕保持干净，避免把开机闪烁误读成故障。

## 段码映射调试是本项目的核心工作流

`include/segmap.h` 是**实机调试时唯一需要改的文件**。表里现在是 **2026-11-28 实测值**
（用 `/probe` 页逐格点亮测出来的），换显示板才需要重测。

驱动原本假设「addr = SEG1-16，bit = GRID1-8」，**实测证明不成立**——本模块接线是交错的，
一个 addr 里的段字母并不统一。但这不影响使用：映射表项就是「显存里任意字节的任意位」，
驱动代码一行都不用改。

- 显存模型：16 字节 × 8 位。本模块共用 29 格（28 段 + 秒点 1 格），闲置 addr1 bit7、
  addr3 bit6/bit7；两个秒点内部并联，共用 addr1 bit6，故 `SEGMAP_COLON` 两项相同。
- `SEGMAP[4][7]`：4 位数字 × 7 段（固定顺序 a b c d e f g，对应 `FONT7_DIGITS` 的 bit0-bit6）→ `(addr, mask)`。
  位 0 = 最左（小时十位），位 3 = 最右（分钟个位）。
- 探测流程：设备上开 `/probe` 页 → 自动扫描逐个点亮 (addr 0-15 × bit 0-7)，记录「哪盏灯亮」→ 填表 → 重新编译烧录 → 回探测页用 `12:34` / `88:88` / `----` 三个图案验证 → 点「退出探测/恢复时钟」。
- 探测页点亮的是**原始显存单元**（不经过映射表），测试图案才经过映射表——两者配合构成「从乱到对」的闭环。

## Web OTA（`src/ota_mgr.*` + `src/web_app.cpp`）

设置页 →「固件升级 →」→ 上传 `firmware.bin` → 设备重启到新固件。

- 分区表三个 app 槽（`partitions.csv`）：`app0=factory`（出厂固件，永远保留，兜底）、
  `app1=ota_0`、`app2=ota_1`。目标槽由 `esp_ota_get_next_update_partition()` 自动挑
  "当前没在跑的那个"，两个 OTA 槽轮着用。
- 上传走内置 `WebServer` 的 multipart 流式接口（`server.on(uri, method, fn, ufn)` 四参重载），
  每 1436 字节回调一次 `server.upload()`。**`totalSize` 在 `UPLOAD_FILE_START` 时是 0**
  （那是"已收字节数"），所以用 `Update.begin(UPDATE_SIZE_UNKNOWN)`，收尾时核心按实际写入长度校验镜像。
- 写入交给 arduino-esp32 的 `Update` 类（**不是** IDF 的 `esp_ota_begin`）：它自己往分区写、
  逐扇区擦除，并把镜像头前 16 字节留到最后才写回，半截固件不会被当成可启动镜像。
- `Update.end(true)` 内部会校验镜像并 `esp_ota_set_boot_partition()` 切换启动分区。
- **不要**把 OTA 目标写成 app0（factory）：那是兜底槽，写坏了就失去回退能力。
- 「回退到出厂固件」(`ota_mgr::rollbackToFactory`) 的做法：**擦掉整个 otadata 分区**。
  factory 应用不是 OTA 分区，`esp_ota_set_boot_partition()` 不接受它；但 IDF 的约定是
  otadata 为空时 bootloader 启动 factory 应用，所以擦掉就等于"选回 app0"。
  只动 otadata 这 8KB，NVS 不受影响。
- ⚠️ **otadata 是追加写的日志**：PlatformIO 烧录时写的 boot_app0.bin 排在 Web OTA
  追加的条目**前面**，bootloader 取最后一条有效记录 → 直接 `pio run -t upload` 的话
  设备会继续跑上次 OTA 的旧固件。`scripts/after_upload.py` 在烧录后清掉 otadata
  （8KB，NVS 不受影响），让 bootloader 按约定启动 factory 应用（= 刚烧的 app0）。
  `/api/status` 的 `slot` 字段能看出当前跑在哪个槽。

## 闹铃（`src/alarm_mgr.*` + `src/web_app.cpp`）

设置页 →「闹铃设置 →」→ `/alarm` 页。最多 8 组（`MAX_ALARMS`），NVS 里存成一条紧凑字符串
（**独立命名空间 `ralarm`**，键 `alarms`）：`启用,时,分,秒,星期掩码;...`，星期掩码 bit0=周日 …
bit6=周六，`0` = 只在当天响一次。

- 独立 `alarm` 任务每 200ms 查一次时间，到点就把蜂鸣器（GPIO3）拉起、记开始时刻，
  时间到自动停。响铃状态是一个 `volatile` 标志，显示层据此决定要不要整屏闪烁。
- `alarm_mgr::test(2)` 是"试听"，用 `ringIdx == -2` 表示，它不属于任何已保存的闹铃组。
- **一次性闹铃（掩码=0）是"响完才自动关闭"**，不是在触发瞬间关闭。触发瞬间就关的话，
  `tick()` 里的"这一组还在吗"判断会立刻为假 → 响了 0.2 秒就被停掉（踩过这个坑）。
- `tick()` 里判断"这一组还在吗"只看 `ringIdx < g_list.count`（有没有被删掉），
  **不看 `enabled`**——否则和上面的自动关闭打架。用户在网页上取消勾选「启用」时，
  由 `hAlarmsSave()` 显式调 `alarm_mgr::stop()` 停铃。
- ⚠️ **闹铃不在 `ClockSettings` 里**，自己一个模块 + 一个 NVS 命名空间。放一起的话，
  设置页保存时会连闹铃快照一起写回去（反之亦然）→ "保存后看不到以前设的闹铃"（踩过）。
  早期版本的 `ClockSettings::alarms` 已经挪走，`settings_load()` 里留了一行
  `nvs.remove("alarms")` 做迁移清理。
- `alarm_mgr` 只有自己一把锁（`lock`），不再涉及 settings 锁，所以没有锁顺序问题。

**命名空间叫 `alarm_mgr` 而不是 `alarm`**：POSIX 有个 `alarm(unsigned)` 系统调用，
`unistd.h` 里会声明，命名空间撞名直接编译不过（`alarm::isRinging()` 被解析成函数调用）。

**网页字段名必须和 API 一致**：`/api/alarms` 返回 `{"e":…,"h":…,"m":…,"d":…,"w":…}`，
页面 JS 里也得用这五个名字。曾经 JS 那边写的是 `enabled/hour/minute/duration/days`，
两边对不上 → 页面永远显示默认值，一保存就把原来设的闹铃覆盖成默认值（用户报的 bug）。
改 API 字段名时记得同步改 `addRow()`。

## TM1629A 协议要点（`src/tm1629a.cpp`）

- 三线 bit-bang：STB 帧同步，CLK 上升沿采样，**LSB first**；命令之间 STB 必须回高。
- 数据命令 `0x40`（写显存 + 地址自增）/ `0x44`（固定地址，备用）/ `0x42`（读按键，未用）。
- 地址命令 `0xC0|addr`，其后连续写显存字节。
- 显示控制 `0x88|n`（开 + 占空比 n=0-7）/ `0x80`（关，显存保留）。
- 时序：软件半周期 2µs（≈250kHz），芯片上限约 1MHz。
- 只写不读，DIO 全程推挽输出是安全的（芯片仅在「读按键」命令期间才驱动 DIO）。

## 容易踩的坑

- **引脚**：C3 上要避开 18/19（原生 USB）、20/21（UART0 日志）。flash 引脚**随模块而变**：
  裸片用 GPIO12–17，而 C3-MINI-1 一类把 flash 接到 GPIO7–12 的模块上 **GPIO10 会撞 flash**。
  本板用 GPIO4/5/10 实测可用，说明不是后一种接法——但换模块时要重新确认。
- **串口无日志**：`Serial` = **UART0(GPIO20/21)**，经板载 CH343(USB-UART 桥) 出去，
  设备节点是 `/dev/ttyACM*`。板级定义带 `-DARDUINO_USB_MODE=1`（原生 USB-Serial-JTAG
  可用，名为 `USBSerial`），但**不要**加 `-DARDUINO_USB_CDC_ON_BOOT=1` —— 那会把 `Serial`
  换成原生 USB 口，而这块板只有一个走 CH343 的 USB 口，结果 App 日志全都看不到。
  IDF 的 panic 回溯走 `esp_rom_printf`，也在 UART0 上 → CH343 能直接看到回溯。
  ⚠️ CH343 每次复位后 CDC 重新枚举，`ttyACM0/1` 会换；用 `/dev/serial/by-id/usb-1a86_USB_Single_Serial_*`。
- **开机阶段指示**：`src/main.cpp` 的 setup() 里依次调 `display_stage(1/2/3)`，
  屏幕全屏快闪 N 次表示"已走到第 N 步"（1=显示就绪 2=网络栈就绪 3=HTTP 就绪）。
  无需串口即可定位开机卡点；闪的是原始显存单元，不依赖 segmap.h。
  开关在 `include/config.h` 的 `BOOT_STAGE_INDICATOR`。
- **变砖自救**：`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` 且分区表若无 `factory` 应用，
  bootloader 把所有 app 判 invalid 后就没有可启动的备份 → `esp_restart()` 无限重启，
  **重刷救不回来**（otadata 旧状态还在），只能 `pio run -t erase`。
  本项目用 `partitions.csv` 保留 app0 为 `factory` 来杜绝这一点
  （factory 永远 VALID、不参与回滚，也是 Web OTA 的兜底槽）。
- **⚠️ bootloader 的 SPI 模式**：`platformio.ini` 里写死 `board_build.boot = dio`。
  PlatformIO 按 board 的 `build.flash_mode` 选二阶 bootloader（`dio_*.elf` / `qio_*.elf`），
  而本板 flash 芯片（0xC2/0x2016）只能用 DIO —— QIO bootloader 读不到 app，
  会静默地 `esp_restart()` 无限重启，App 连一行日志都出不来。
  板子用 `airm2m_core_esp32c3`（`build.flash_mode = dio`）。
- **设置页的 5 秒轮询**：状态栏（模式/IP/NTP/槽位/内存）每 5 秒刷新，但**绝不能覆盖用户正在编辑的输入框**——
  否则刚输入的亮度之类会被服务器旧值刷回去。页面上用 `dirty` 标记：任一 input/select 改动后置位，
  `fill()` 只在 `!dirty` 时才回填；保存成功后清 `dirty` 恢复同步。
- **启动时 lwIP assert**（`tcpip_send_msg_wait_sem ... Invalid mbox`）：web 任务在 lwIP 的
  TCP/IP 线程起来之前就 `server.begin()` 开 socket 了 —— 见上面"启动顺序是硬约束"。
- **SNTP API**：`net_mgr.cpp` 用的是 IDF 4.4 版 `esp_sntp.h`（`esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL)`、`sntp_set_time_sync_notification_cb`）。
  换核心版本后 API 命名会变（3.x 把 `esp_sntp_*` 改成了 `esp_netif_sntp_*`，同步通知回调签名也变），以当版头文件为准。
- **时区**：POSIX TZ 串（`CST-8` = UTC+8，注意符号方向与 POSIX 相反）。用 `setenv("TZ", ...)` + `tzset()` 设置，`localtime_r()` 读取。
- **日期交替显示**：`display.cpp` 的 `datePhaseNow()` 用 `millis()/间隔` 的奇偶分相位——不基于真实时间，
  改间隔后相位立即按新周期重排（无需时间源）。日期画面 = 月日 + 冒号灭（"有没有冒号"就是时间/日期的视觉区分）。
  数码管内容从外面看不到，`/api/status` 里的 `disp` 字段（如 `"9:41 "`）是渲染结果的文本快照，验证显示逻辑就看它。
- **断电丢时间**：C3 无 RTC，冷启动未 NTP 校准前显示 `----`。`TIME_VALID_EPOCH` 是"是否已校准"的判据。
- **captive portal**：AP 模式下 `server.onNotFound` 把所有未知路径 302 重定向到门户根，这是安卓弹出配网页面的关键，不能省。
- **重启时机**：`web_app.cpp` 的重启一律用 `restartAtMs = millis() + 延迟` 延后执行，保证 HTTP 响应先送达。
- **WiFi 凭据**：由本项目自己的 NVS（命名空间 `rclock`）管理，`WiFi.persistent(false)` 避免核心重复落盘。
  `WiFi.setSleep(false)` 降低延迟抖动。
- **NVS 写入慢**：`settings_commit()` 刻意把落盘放在锁外，避免阻塞时钟任务。
- **NVS 的 Preferences 实例不是线程安全的**：`settings.cpp` 用的是一个全局 `Preferences`
  对象，`begin()/put*/end()` 必须成对、不能被打断。所以另有一把 `nvsLock` 专门护住
  NVS 段——网页线程和闹铃任务都可能调 `settings_commit()`，共用一个实例会交错写坏。
- **网页资源全部内联**在 `web_app.cpp` 的 `R"HTML(...)HTML"` 原始字符串里（离线可用，无外部依赖）。改 UI 时注意 HTML 里用 `__VER__` 占位符替换版本号。
- `web_app.cpp` 的 JSON 手写拼接用固定大小栈缓冲（`hStatus` 的 `js[1600]`）——加字段时要同步调大，否则被截断。
- **按钮按下反馈**：移动端浏览器的 `:active` 状态太短，按下去几乎看不出来。所以 CSS 同时写了
  `button:active,button.pressed{...}`，并用 `pointerdown` 给按钮强制加 `.pressed` 类、
  `pointerup`/`pointercancel` 移除。四个页面共用同一段样式和脚本，新增页面要一并带上。

## 目录

```
platformio.ini
partitions.csv     自定义分区表（factory + 两个 OTA 槽，防变砖、支持 Web OTA）
scripts/
  after_upload.py  USB 烧录后清 otadata，保证启动 factory 槽
include/config.h    引脚、任务参数、热点名、版本号
include/segmap.h    ★ 段码映射表（实机调试唯一要改的文件）
src/main.cpp        setup(): settings_load → tm1629a::begin → display_init → 阶段指示 → net_mgr → web_app
src/settings.*      NVS 设置（snapshot/commit 互斥访问）
src/tm1629a.*       三线 bit-bang 驱动
src/display.*       逻辑帧缓冲 → 映射翻译 → 显存；UI 任务与命令队列
src/net_mgr.*       WiFi 状态机 / captive portal / SNTP
src/alarm_mgr.*     闹铃：定时检查 + 蜂鸣器驱动
src/ota_mgr.*       Web OTA 状态机（包装 arduino 的 Update 类）
src/web_app.*       全部网页与 API
```
