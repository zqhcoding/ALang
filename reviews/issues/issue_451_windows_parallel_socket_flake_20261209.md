# 451 — [socket/协程·中] Windows 宿主并行轮 socket 唤醒/注销间歇失败家族

- **分类**: socket 原生模块 × M:N 调度（并行轮事件环时序）
- **风险**: 中（Windows 宿主 socket 类目并行轮间歇失败，直跑与单 worker 轮稳定全绿——并行调度下 socket 唤醒/注销时序竞态，回归门结果不可信）
- **日期**: 2026-12-09
- **状态**: open（2026-12-09，三平台全量验证轮发现；本票同时为 Windows socket/协程间歇失败家族立案）

## 现象（实测，Windows 宿主 MSVC 构建，ssh 会话）

三个用例在 socket 类目多轮中间歇失败，形态一致：

| 用例 | 失败轮次形态 | 直跑 | Single-Worker 轮 |
|---|---|---|---|
| socket/test_recv_on_peer_reset.al | 主轮 + Forced-Parallel 轮间歇（多轮统计 36: 34/36/35） | 5× 全绿 | 全绿 |
| socket/test_socket_client_main_context.al | 单轮偶发 | 绿 | — |
| coroutine/test_co_module_race_family.al | Forced-Parallel 轮间歇（该轮修复分隔符比较后直跑绿） | 绿 | — |

同族特征：全部依赖并行 worker 下的事件环唤醒/注销时序；单 worker 与串行执行稳定通过。

## 影响

Windows socket 类目回归门在并行轮间歇失败——真缺陷与调度噪声不可区分；与 #448（socket close 唤醒竞态，macOS 1/4 直跑中止）同属唤醒/注销竞态家族，但分支不同（Windows 为 WSA 事件环）。

## 根因方向

1. Windows WSA 事件环分支的 fd watcher 注册/注销与停放唤醒的时序——逐行对照 macOS kqueue 分支（#443 修复的 mu 内 claim 协议 + scan-break-rescan 形状是否覆盖 WSA 分支）；
2. peer reset / close 后的 CoroUnblock 注销闭环在 WSA 分支的等价形状（#448 的 TSan 定位顺序在 Windows 以代码审计 + 压测替代）；
3. test_co_module_race_family 的模块级并发面在并行轮的调度窗口（与 #449 在途导入等待交互面核对——该修复已落库后仍间歇）。

## 复现命令

```powershell
cd <checkout>
powershell -ExecutionPolicy Bypass -Command "& tests\run.ps1 -only 'socket' -fresh"
# 多轮观察：主轮/Forced-Parallel 轮间歇 FAIL，Single-Worker 轮稳定 PASS
# 直跑单用例多数全绿（时序噪声）：
output\bin\al.exe tests\socket\test_recv_on_peer_reset.al
```

## 验收

socket 类目连续 20 次（三轮制）全绿；定位期间以轮次统计与 COROTRACE（AL_CO_TRACE）佐证，不放宽阈值。

## 当前代码审计与复测（2026-12-10）

Windows 事件环的 `WSAPoll` 每轮从 `watchers` 快照构造轮询数组。跨 worker 的 `WatchFd` 和 `UnwatchFd` 原先只修改表，不唤醒正在阻塞的 `WSAPoll`，因此新停放或注销的 socket 可能要等待无关的 poll 超时。提交 `4b6e37245` 在 Windows watcher 变更后唤醒事件环，使下一轮重新构造快照。

该修复已在 Windows 11 构建完成，并对三个代表用例连续执行 20 轮。当前仍有 7 次 `0xC0000374` heap corruption，失败集中在 `test_recv_on_peer_reset`，另有一次 `test_socket_client_main_context` 失败。说明跨 worker poll 唤醒缺口已覆盖，但 peer reset 路径仍存在独立的内存所有权或重复释放问题。

下一步审计 `OnTcpReadEvent` 的 `resultStr` 转移、`CoroUnblock` 后的 context 生命周期和 Windows peer-reset 错误路径，使用 Windows PageHeap 或 Application Verifier 取得第一释放栈后再收口本单。
