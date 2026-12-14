# 451 — [socket/协程·中] Windows 宿主并行轮 socket 唤醒/注销间歇失败家族

- **分类**: socket 原生模块 × M:N 调度（并行轮事件环时序）
- **风险**: 中（Windows 宿主 socket 类目并行轮间歇失败，直跑与单 worker 轮稳定全绿——并行调度下 socket 唤醒/注销时序竞态，回归门结果不可信）
- **日期**: 2026-12-09
- **状态**: resolved（2026-12-10，Windows 修复后代表用例连续 20 轮、每轮三用例全部通过）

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
2. peer reset / close 后的 CoroUnblock 注销完成在 WSA 分支的等价形状（#448 的 TSan 定位顺序在 Windows 以代码审计 + 压测替代）；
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

该修复已在 Windows 11 构建完成。第一轮复测仍有 7 次 `0xC0000374` heap corruption，失败集中在 `test_recv_on_peer_reset`，另有一次 `test_socket_client_main_context` 失败。继续审计发现 `RunEventLoop` 在未持有 `watchersMutex` 时读取 `watchers.size()` 并构造 `WSAPoll` 快照，worker 线程可同时扩容或删除该 vector。提交 `77aadf62f` 将 Windows poll 快照的计数、容量预留和元素复制统一放入 watcher 锁保护范围，并同步修正入口诊断计数。

修复后重新构建 Windows 版本，对 `test_recv_on_peer_reset`、`test_socket_client_main_context` 和 `test_co_module_race_family` 连续执行 20 轮，三用例共 60 次运行全部通过，失败次数为 0。

验收完成。`OnTcpReadEvent` 的 result 转移和 context 生命周期保留在后续 socket 竞态复核范围内。
