# Issue #127 — [模块API/内存安全] 晚到完成对已释放帧 CoroUnblock：fs/os/pty/time-pool/http 无 abandon 钩子 + dnsResolve 后台线程无 retain

- **分类**: 模块 API（park 生命周期 / 完成回调帧安全）
- **风险**: **高**（cancel + 句柄释放后晚到完成 → UAF；dnsResolve 必现路径）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：修复 `1b5b4902`：放弃型停泊保持 registry pin + 迟到完成消费（ConsumeAbandonedNativePark/ReleaseAbandonedPark）；守护 test_co_os_cancel_late_delivery ×3 轮绿）

## 现象

fs.readFile/writeFile、os.system/popen、pty.read、time pool 回退、http get/post/serve
均以 `CoroBlockWithCleanup`（v1，无 abandon 钩子）park，完成回调持有裸 `langCoro`：

1. cancel → `ConsumeAbandonedNativePark` 将 entry 移入 `abandonedParks_`（ctx 存活）
2. 协程 CancelledError → DONE → `PruneParkedNativeCoros` 释放注册表 pin
3. 用户句柄释放 → 帧计数归零 → **RC 立即释放**
4. 模块 worker 完成 → `PostCompletion → ApiCoroUnblock(悬空帧)` → 读 `hf->state` UAF

`ApiCoroUnblock`（module_api.cc:677）仅查空指针，悬挂指针直通。

### dnsResolve（必现路径）

`SocketDnsResolve`（socket_adapter.cc:1477）detach 线程持裸 ctx（无 retain，对比
tcpConnect:498 有）；park 用 abandon=`SocketCoroContextCleanup`（refcount 归零即释放）。
cancel → abandon 释放 ctx → getaddrinfo 返回 → `OnDnsResolved`（1432，无 cancelled 检查）
写 `ctx->resultStr` → UAF 写 + CoroUnblock 悬空帧。

### http.serve cancel 后永久不可复用 + stop() UAF

serve park 无 abandon → cancel 后 `serveCtx/serveCoro` 残留：`stop()` 对死帧
CoroUnblock；二次 serve() 被 "already being served" 永久拒绝（红测复现）：

```
test_http_serve_cancel_restart.al: ConnectionRefusedError: http request: connection refused
```

### signal PumpWaiter 无界 re-post

对 DONE/异 ctx 目标 rc 永=1 → 无限 re-post 且读已释放 waiter（signal_module.cc:165-233）。

## 修复方向

- 通用：park 注册表条目加 abandoned 状态并**保留帧 pin**，模块晚到完成经注册表校验/消费后放 pin
- dnsResolve：后台任务 retain + `OnDnsResolved` cancelled 检查 + abandon 置空 langCoro
- http serve：abandon 清 serveCtx/serveCoro；流式拒绝重试有界
- signal：对齐 time 模块 dead-handshake；re-post 有界

## 复现

```bash
output/bin/al tests/http/test_http_serve_cancel_restart.al          # 红：二次 serve 被拒
output/bin/al tests/coroutine/test_co_os_cancel_late_delivery.al    # 守护（ASan 下红）
```

## 关联

- `test_co_os_cancel_late_delivery.al`（release 守护 / ASan 红）、`test_http_serve_cancel_restart.al`（红）
