#pragma once
#include <stdint.h>

// Web OTA：把新固件写进另一个 app 分区，校验通过后切换启动分区并重启。
//
// 流程（web_app.cpp 的上传处理驱动）：
//   start() → write() 多次 → finish()
//   finish() 里核心会校验镜像（magic/长度/SHA256）并把目标槽设为启动分区，
//   之后由 web_app 安排重启，新固件生效。
//
// 目标分区由 esp_ota_get_next_update_partition() 自动挑选（当前没在跑的那个
// OTA 槽），app0 的 factory 应用作为兜底始终保留。
namespace ota_mgr {

enum State : uint8_t {
  IDLE,     // 空闲
  WRITING,  // 正在接收/写入固件
  DONE,     // 写入成功、已切换启动分区，等重启
  FAILED,   // 失败
};

void        reset();             // 复位状态机
bool        start();             // 开始：选目标槽、准备擦除
bool        write(const uint8_t *buf, size_t len);
bool        finish();            // 收尾：校验 + 切换启动分区
void        abort();             // 放弃写入
bool        rollbackToFactory(); // 回退到出厂固件(app0)：清空 otadata，重启后生效

State       state();
size_t      written();           // 已写入字节
size_t      total();             // 目标槽大小（写入上限）
const char *error();             // 失败原因，无错时返回空串
bool        pendingReboot();     // 已就绪、等着重启

}  // namespace ota_mgr
