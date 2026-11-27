#pragma once

// HTTP 服务：独立 web 任务。
// - STA 模式：设置页(/) + 状态/设置 API + 映射探测页(/probe)
// - AP 门户模式：captive portal 配网页(/)，同一套探测/设置 API 仍可用
namespace web_app {

void begin();  // 创建 web 任务并启动 WebServer(80)

}  // namespace web_app
