#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <DNSServer.h>
#include <esp_sntp.h>
#include <time.h>
#include "net_mgr.h"
#include "config.h"
#include "settings.h"

// 注：SNTP 走 esp_sntp.h（本工程在 arduino-esp32 2.x/IDF4.4 下编译通过）。
// 不同核心版本 API 命名有差异（如 ESP_SNTP_OPMODE_POLL、
// sntp_set_time_sync_notification_cb），升级核心后若报错以当版头文件为准微调。

namespace net_mgr {

enum State : uint8_t { ST_STA, ST_PORTAL };
static State st = ST_STA;

static DNSServer dns;
static bool dnsUp = false;
static bool sntpStarted = false;
static bool mdnsUp = false;
static volatile bool portalReq = false;
static volatile uint32_t lastSyncEp = 0;
static char apName[24];

static void sntpStart(const ClockSettings &cfg) {
  if (sntpStarted) return;
  esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
  esp_sntp_setservername(0, cfg.ntp1);
  esp_sntp_setservername(1, cfg.ntp2);
  esp_sntp_set_sync_interval(60 * 60 * 1000);  // 每小时重同步
  esp_sntp_init();
  sntpStarted = true;
}

static void sntpStop() {
  if (!sntpStarted) return;
  esp_sntp_stop();
  sntpStarted = false;
}

// NTP 校准成功通知（lwIP 网络栈上下文），只做一次赋值，安全
static void onTimeSync(struct timeval *tv) {
  lastSyncEp = (uint32_t)tv->tv_sec;
}

static void enterPortal(const char *why) {
  if (st == ST_PORTAL) return;
  st = ST_PORTAL;
  sntpStop();
  Serial.printf("[net] 进入配网模式(%s)，热点: %s\n", why, apName);
  WiFi.mode(WIFI_AP_STA);  // AP_STA 以便门户里能扫描周围网络
  WiFi.softAP(apName);
  if (!dnsUp) {
    dns.start(53, "*", WiFi.softAPIP());  // 劫持所有域名 → 门户页
    dnsUp = true;
  }
}

static bool staConnect() {
  ClockSettings cfg = settings_snapshot();
  Serial.printf("[net] 正在连接 \"%s\" ...\n", cfg.ssid);
  WiFi.begin(cfg.ssid, cfg.pass);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    vTaskDelay(pdMS_TO_TICKS(200));
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[net] 已连接，IP: %s\n", WiFi.localIP().toString().c_str());
    return true;
  }
  Serial.println("[net] 连接失败");
  WiFi.disconnect();
  vTaskDelay(pdMS_TO_TICKS(200));
  return false;
}

static void netTask(void *) {
  ClockSettings cfg = settings_snapshot();
  setenv("TZ", cfg.tz, 1);  // localtime() 按 TZ 输出本地时间
  tzset();
  sntp_set_time_sync_notification_cb(onTimeSync);

  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(apName, sizeof(apName), "%s%02X%02X", AP_SSID_PREFIX, mac[4], mac[5]);

  // WiFi 的 persistent/setSleep/setAutoReconnect 已在 begin() 里同步设置好（见那里注释）

  if (!cfg.ssid[0]) {
    enterPortal("无WiFi凭证");
  } else {
    WiFi.mode(WIFI_STA);
    int fails = 0;
    while (fails < 3 && !staConnect()) fails++;
    if (fails >= 3) {
      enterPortal("连续3次连接失败");
    } else {
      st = ST_STA;
    }
  }

  for (;;) {
    if (portalReq) {
      portalReq = false;
      enterPortal("网页请求");
    }
    if (st == ST_STA) {
      if (WiFi.status() == WL_CONNECTED) {
        if (!sntpStarted) sntpStart(settings_snapshot());
        if (!mdnsUp) {
          mdnsUp = MDNS.begin(HOSTNAME);
          if (mdnsUp) MDNS.addService("http", "tcp", 80);
        }
      } else {
        sntpStop();  // 断网期间停 SNTP，免得 DNS 查询反复失败刷日志
      }
    } else {  // ST_PORTAL
      dns.processNextRequest();
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void begin() {
  // ⚠️ 必须在这里同步初始化网络栈，不能挪到 net 任务里：
  // 第一次 WiFi.mode() 会触发 wifiLowLevelInit() -> esp_netif_init() -> 启动 lwIP 的
  // TCP/IP 线程（tcpip_init）。web 任务的 server.begin() 会开 socket ->
  // netconn_apimsg -> tcpip_send_msg_wait_sem，如果此刻 TCP/IP 线程还没起来，
  // lwIP 直接 assert（"tcpip_send_msg_wait_sem ... Invalid mbox"）→ panic 复位。
  // net 任务和 web 任务优先级相同，谁先跑不确定，所以这里必须在建任务前做完。
  ClockSettings cfg = settings_snapshot();

  WiFi.persistent(false);   // 凭据由我们自己的 NVS 管理，避免核心重复落盘
  WiFi.mode(cfg.ssid[0] ? WIFI_STA : WIFI_AP_STA);  // ← 这里会把 TCP/IP 线程拉起来
  WiFi.setSleep(false);     // 时钟设备不缺电，关省电降低延迟抖动
  WiFi.setAutoReconnect(true);

  xTaskCreate(netTask, "net", TASK_NET_STACK, nullptr, TASK_NET_PRIO, nullptr);
}

bool inPortal()      { return st == ST_PORTAL; }
void startPortal()   { portalReq = true; }
bool timeValid()     { return time(nullptr) > (time_t)TIME_VALID_EPOCH; }
uint32_t lastSync()  { return lastSyncEp; }
const char *apSsid() { return apName; }

void applySettings() {
  ClockSettings c = settings_snapshot();
  setenv("TZ", c.tz, 1);
  tzset();
  if (sntpStarted) {  // 停启一遍，立刻按新服务器重新轮询
    sntpStop();
    sntpStart(c);
  }
}

void ntp_resync() {
  if (!sntpStarted) return;
  esp_sntp_stop();
  esp_sntp_init();
}

}  // namespace net_mgr
