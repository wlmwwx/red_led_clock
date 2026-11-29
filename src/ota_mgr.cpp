#include <Arduino.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <string.h>
#include "ota_mgr.h"

// Web OTA 状态机。真正的写入交给 arduino-esp32 的 Update 类：
// 它直接往目标分区写（逐扇区擦除），并且把镜像头的前 16 字节留到最后才写回，
// 这样写到一半的固件不会被 bootloader 认成可启动镜像。
namespace ota_mgr {

static State   st = IDLE;
static size_t  writtenBytes = 0;
static size_t  totalBytes = 0;
static char    errBuf[96] = {0};

void reset() {
  st = IDLE;
  writtenBytes = 0;
  totalBytes = 0;
  errBuf[0] = 0;
}

bool start() {
  reset();

  // 先问清楚目标槽多大，用于进度显示；真正开始时再让 Update 自己去挑。
  const esp_partition_t *target = esp_ota_get_next_update_partition(nullptr);
  if (!target) {
    snprintf(errBuf, sizeof(errBuf), "没有可用的 OTA 分区");
    st = FAILED;
    return false;
  }
  totalBytes = target->size;

  // 文件大小在上传协议里事先拿不到（multipart 的 totalSize 是"已收字节数"，
  // 开始时还是 0），所以用 UPDATE_SIZE_UNKNOWN：核心按整个槽的大小准备，
  // 收尾时用实际写入长度校验镜像。
  if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
    snprintf(errBuf, sizeof(errBuf), "开始失败: %s", Update.errorString());
    st = FAILED;
    return false;
  }
  st = WRITING;
  return true;
}

bool write(const uint8_t *buf, size_t len) {
  if (st != WRITING) return false;
  size_t n = Update.write((uint8_t *)buf, len);
  if (n != len) {
    snprintf(errBuf, sizeof(errBuf), "写入失败: %s", Update.errorString());
    st = FAILED;
    Update.abort();
    return false;
  }
  writtenBytes += n;
  return true;
}

bool finish() {
  if (st != WRITING) return false;
  // evenIfRemaining=true：按实际写入长度收尾（上传中断时也能给出明确错误）
  if (!Update.end(true)) {
    snprintf(errBuf, sizeof(errBuf), "校验失败: %s", Update.errorString());
    st = FAILED;
    return false;
  }
  st = DONE;
  return true;
}

void abort() {
  if (st == WRITING) Update.abort();
  if (st != DONE) {
    snprintf(errBuf, sizeof(errBuf), "已取消");
    st = FAILED;
  }
}

// 回退到出厂固件(app0)。
// factory 应用不是 OTA 分区，esp_ota_set_boot_partition() 不接受它；IDF 的约定是
// **otadata 为空时 bootloader 启动 factory 应用**，所以这里把 otadata 整段擦掉，
// 重启后就回到 app0。只动 otadata 这 8KB，NVS（WiFi 凭据/设置）不受影响。
bool rollbackToFactory() {
  reset();
  const esp_partition_t *otadata =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  if (!otadata) {
    snprintf(errBuf, sizeof(errBuf), "找不到 otadata 分区");
    st = FAILED;
    return false;
  }
  if (esp_partition_erase_range(otadata, 0, otadata->size) != ESP_OK) {
    snprintf(errBuf, sizeof(errBuf), "擦除 otadata 失败");
    st = FAILED;
    return false;
  }
  st = DONE;   // 等调用方安排重启
  return true;
}

State state() { return st; }

size_t written() { return writtenBytes; }

size_t total() { return totalBytes; }

const char *error() { return errBuf; }

bool pendingReboot() { return st == DONE; }

}  // namespace ota_mgr
