#pragma once
#include <stdint.h>

// WiFi/网络管理：STA 状态机 + AP 配网兜底 + SNTP 启停。
// 策略：无凭证或连续 3 次连接失败 → 开放热点 + captive portal；
// 断网时内部时钟继续走，后台静默重连（WiFi.setAutoReconnect）。
namespace net_mgr {

void begin();                 // 创建 net_task
bool inPortal();              // 当前处于配网热点模式
void startPortal();           // 网页"重进配网"入口（异步生效）
void applySettings();         // 设置被网页修改后调用：重载时区 + NTP 服务器
bool timeValid();             // 系统时间已被 NTP 校准
uint32_t lastSync();          // 最近一次 NTP 校准的 epoch（0=从未）
void ntp_resync();            // 立即重新同步（在线时有效）
const char *apSsid();         // 配网热点名

}  // namespace net_mgr
