# Issue #127: [模块API/内存安全] 晚到的完成回调对已释放帧调用 CoroUnblock：fs/os/pty/time-pool/http 缺少 abandon 钩子，dnsResolve 后台线程没有 retain

- **分类**: 模块 API（park 生命周期 / 完成回调帧安全）
- **风险**: 高（取消操作并释放句柄之后，晚到的完成回调会访问已释放内存（UAF）。dnsResolve 是必然触发的路径）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 审计方验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：修复 `1b5b4902`：放弃型停泊保持 registry pin + 迟到完成消费（ConsumeAbandonedNativePark/ReleaseAbandonedPark）；守护 test_co_os_cancel_late_delivery ×3 轮绿）

## 现象

fs.readFile/writeFile、os.system/popen、pty.read、time pool 回退、http get/post/serve
都以 `CoroBlockWithCleanup`（v1，没有 abandon 钩子）停泊，完成回调持有未经引用的裸 `langCoro` 指针：

1. 取消时 `ConsumeAbandonedNativePark` 把条目移入 `abandonedParks_`，此时 ctx 仍然存活。
2. 协程抛出 CancelledError 进入 DONE，`PruneParkedNativeCoros` 释放注册表的 pin。
3. 用户句柄释放，帧的引用计数归零，对象被立即释放。
4. 模块 worker 完成，`PostCompletion → ApiCoroUnblock(悬空帧)` 读取 `hf->state`，发生 UAF。

`ApiCoroUnblock`（module_api.cc:677）只检查空指针，悬挂指针会直接通过检查。

### dnsResolve（必现路径）

`SocketDnsResolve`（socket_adapter.cc:1477）在 detach 的线程里持有裸 ctx，没有 retain，对照
tcpConnect:498 是有 retain 的。停泊时 abandon 回调是 `SocketCoroContextCleanup`（引用计数归零即释放）。
取消后 abandon 释放 ctx，随后 getaddrinfo 返回，`OnDnsResolved`（1432，没有 cancelled 检查）
写入 `ctx->resultStr`，这既是一次 UAF 写，又对悬空帧调用 CoroUnblock。

### http.serve 取消后无法再次使用，stop() 访问已释放内存

serve 的停泊没有 abandon 回调，取消后 `serveCtx/serveCoro` 仍然保留：`stop()` 会对已结束的帧
调用 CoroUnblock；第二次 serve() 被 "already being served" 永久拒绝（失败用例复现）：

```
test_http_serve_cancel_restart.al: ConnectionRefusedError: http request: connection refused
```

### signal PumpWaiter 无界 re-post

目标处于 DONE 或属于另一个 ctx 时 rc 始终为 1，于是无限重新投递，并且读取已经释放的 waiter（signal_module.cc:165-233）。

## 修复方向

- 通用：park 注册表条目增加 abandoned 状态并保留帧的 pin，模块晚到的完成经注册表校验并消费之后才放掉 pin
- dnsResolve：后台任务 retain，`OnDnsResolved` 增加 cancelled 检查，abandon 时把 langCoro 置空
- http serve：abandon 时清空 serveCtx/serveCoro，流式传输被拒绝时的重试次数设上限
- signal：与 time 模块的 dead-handshake 处理一致，重新投递的次数设上限

## 复现

```bash
output/bin/al tests/http/test_http_serve_cancel_restart.al          # 红：二次 serve 被拒
output/bin/al tests/coroutine/test_co_os_cancel_late_delivery.al    # 守护（ASan 下红）
```

## 关联

- `test_co_os_cancel_late_delivery.al`（release 下作为守护用例通过，ASan 下失败）、`test_http_serve_cancel_restart.al`（失败）
