# Issue #110: [协程/低] 存在停车协程时主协程 exit(0) 以致命 SystemExit 渲染

- **分类**: 协程×退出路径（SystemExit 展开与停车协程交互）
- **风险**: **低**。只命中"有协程停车且主协程调用 exit(0)"的收尾场景，结果是退出码错误，不是数据损坏
- **日期**: 2026-09-29
- **状态**: resolved（2026-09-30 审计方验收通过，见 `tofix_issue_110_resolved.md`）。与 #108 同根因：泄漏的观察驱动标记
  使 main 的 SystemExit 被判入泵包含分支。guard 修复后，Windows 实机 rc=0

## 现象（实测，Windows 单 worker 全轮）

`tests/http/test_http_post_streaming_https.al` 在 Windows 单 worker 下触发 SKIP 分支
（自建 TLS 服务器握手失败，与 #109 属同一关联问题链），`exit(0)` 未干净退出而是渲染：

```
SystemExit: SystemExit
    exit(0)
    ^
rc=1（应为 0）
```

最小对照均为 rc=0：顶层 `exit(0)` ✓，`try/catch 内 exit(0)` ✓。差异在于该测试在
exit(0) 时仍有一个**停车在 accept 上的服务器协程**（未 join、未关闭）。怀疑 SystemExit
的展开在调度器还持有 WAITING 协程时，走了未观察故障/未处理异常路径，而不是快速退出。

## 根因方向（供开发方参考）

`exit(0)`（SystemExit 载荷）在协程运行中调用时，展开路径应无条件终止调度泵并按退出码
退出，等待者与停车协程直接废弃。`1b90274c` 已修复 fatal 退出废弃排队工作的问题，SystemExit
是否复用同一路径需核实。当前 SystemExit 疑似被当作普通未捕获异常渲染。macOS 上未复现，是因为
握手成功，从未进入该分支。**建议在 POSIX 上补一个同构场景的复现**：spawn 停车协程，主协程调用 exit(0)。

## 复现

Windows 单 worker 全轮 `tests/http/test_http_post_streaming_https.al`（触发路径：#109 的
握手失败 → SKIP → exit(0)）；定向复现需构造"停车协程 + 主协程 exit(0)"，由开发方补充。
