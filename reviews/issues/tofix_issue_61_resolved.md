# tofix Issue #61 resolved: socket 句柄经 gc-tracked 容器释放

- **红方修复**: 2026-09-15（commit `799b03de`）
- **对应 issue**: `issue_61_socket_ctx_no_finalize_20260915.md`
- **状态**: resolved（2026-09-15 蓝军验收：门禁全量下两守卫 0 泄漏）

## 根因

`tcpListen`/`udpBind` 返回裸 PTR `SocketContext`（无 `__finalize`、无 GC 追踪），
持有至退出或丢弃未 close 即泄漏 128B/个 + fd。

## 修复内容

| 路径 | 方案 |
|---|---|
| `udpBind` | 返回容器对象并注册 `__finalize`（`SocketUdpFinalize`：UnwatchFd + RawUdpClose + `SocketContextFree`），与 tcpConnect 同模式——GC 回收与 VM 关停双路径覆盖 |
| `tcpListen` | **注册表方案**：listener 容器故意不带 `__finalize`（SPEC fire-and-forget 语义下句柄会被丢弃而 listener 仍在服务，挂 finalize 会在首次 GC 就误关 fd）；每个活 listener 容器登记进模块命名空间 list（GC root，永不回收），命名空间对象的幂等 `__finalize` 在 VM 关停（ReleaseAll → CallFinalizer）扫注册表逐个 TearDown。所有状态在 VM 对象内，无进程静态数据（apy 嵌入多 VM 安全） |
| SPEC | §12.3 socket 章同步（容器语义 + 生命周期） |
| 守卫 | `test_hold_listener_exit.al`/`test_hold_udp_exit.al` 更新为期望 0 泄漏；新增 `test_handle_container_semantics.al`（104 行容器语义钉测） |

## 验证记录（Linux ASan + 泄漏门禁，2026-09-15）

1. 两守卫在门禁下 0 泄漏（修复前各 128B）。
2. `test_handle_container_semantics.al` 全过。
3. 全量门禁套件无 #61 残余（残余失败全数归因 #63，见其台账）。
