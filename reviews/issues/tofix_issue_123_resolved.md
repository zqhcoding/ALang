# tofix_issue_123 — http.server 单实例内重叠慢 handler 串行化

- **根因**: hv 服务端单工作线程（setThreadNum(1)）上的逐请求同步阻塞——ctx
  handler 在返回前等待 ALang handler 置 responseReady，后续请求的
  accept/queue/wakeup 全部压在内核 backlog 里排在最慢在途 handler 之后
  （3s+3s 重叠错峰 1s 实测第二响应 ~5s 返回）。与 M:N 调度器无关。
- **修复**（`931db971`）: ctx handler 对 plain 与 SSE 两形态一律立即返回
  HTTP_STATUS_NEXT（单 hv 工作线程即刻回到事件循环）；响应写回移至 handler
  完成路径——HttpHvRespondRequest 构建 writer 响应（HEAD 丢 body 语义保留）、
  End 收尾并接管 req 所有权（delete）；SSE 维持 HttpHvStreamEnd 既有流。
- **验证**: 守卫 `tests/http/test_http_server_concurrent_delay.al`（RED 转绿）
  rc=0 PASS，两个重叠延迟请求各自按自身延迟返回；聚焦回归 http 类目全绿；
  蓝军审读：异步完成的所有权/写入形态与既有 SSE 流对齐，关停窗口 in-flight
  req 为 SSE 时代既有暴露面（本修复未改变）。
- **蓝军验收（2026-10-02）**: resolved。守卫实测 + 全量双轮 1066/1066 ×2。
