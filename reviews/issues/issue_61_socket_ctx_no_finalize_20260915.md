# Issue #61: socket 模块 tcpListen/udpBind 返回裸 PTR SocketContext（没有 __finalize）：持有到进程退出，或者丢弃时没有 close，就会泄漏

- **日期**: 2026-09-15
- **状态**: resolved（2026-09-16 审计方验收通过，见 `tofix_issue_61_resolved.md`。修复内容：统一到容器路径，扫描并清理命名空间注册表，保留 fire-and-forget 契约，重复关闭改为幂等，守卫用例已移出白名单）
- **严重度**: 低-中（每个 128B，并且 fd 不关闭；只有用户不调用 close 时才触发；fd 最终由操作系统关闭）
- **类别**: 原生模块资源生命周期（socket）
- **发现途径**: 阶段 5.5 GC 收口专项 T3，针对「资源对象持有至进程退出」的定向探针，配合 Linux LSan

## 现象（LSan 实测，Linux ASan 构建）

```
Direct leak of 128 byte(s) in 1 object(s) allocated from:
    #1 SocketContextNew()          modules/socket/socket_context.cc:5
    #2 SocketTcpListen(...)        modules/socket/socket_adapter.cc:698
```

`socket.tcpListen` 与 `socket.udpBind` 的守卫探针各复现 1×128B（`tests/socket/
test_hold_listener_exit.al`、`test_hold_udp_exit.al`）。

## 根因

| API | 返回值 | __finalize | 实测 |
|---|---|---|---|
| `tcpConnect` | 容器对象（socket_adapter.cc:227-229 注册 `__finalize`，指向 `SocketTcpFinalize`，关 fd 并调用 `SocketContextFree`） | 有 | 不泄漏（ctx 经 ReleaseAll→CallFinalizer 释放，守卫探针干净） |
| `tcpListen`（:713） | `api->MakePtr(ctx)` 得到裸 PTR（尾注释自认：handle 必须是 `SocketContext*` 供 `udpClose` 统一解引用） | 无 | 泄漏 128B |
| `udpBind`（:823） | `api->MakePtr(ctx)` 得到裸 PTR（同上，注释 :36-40 已自认「bare user-held PTR with no GC finalizer (UdpRecvfrom)」属于同一族） | 无 | 泄漏 128B |

裸 PTR slot 不受 GC 追踪（不是 GcHeader），`CallFinalizer`（gc.cc:798）也就无从触发。
无论 GC 回收还是 VM 关停（~VM → ReleaseAll），该 ctx 都没有释放路径。

对照组（实测有效，不属于缺口）：fs（`FsFileFinalize`）、array（`NdArrayFinalize`）、
pty（`PtyFinalize`）、http（`HttpResponseFinalize`，`MakeObject` 容器）的资源对象
「持有至退出」探针全部干净，因为 `ReleaseAll → CallFinalizer` 链覆盖 `GcType_Object`
容器的 __finalize。tcpConnect 的容器路径也是如此。

## 复现测试用例

- `tests/socket/test_hold_listener_exit.al`（用例已在仓库中，常规套件 rc=0；
  在泄漏门禁下就是守卫信号）
- `tests/socket/test_hold_udp_exit.al`（用例已在仓库中，同上）
- 门禁无豁免：两个守卫在门禁下保持失败状态，直到本单修复完成（所有者裁决，不做白名单隐藏）。

## SPEC 引用

- §12.3 socket 模块（tcpListen/udpBind 返回值语义；「close 责任在调用方」没有说明
  进程退出时的保底行为）
- §21.7 GC 引用计数规则 / §22.3（原生 ctx 依附对象的释放契约）

## 修复建议（供开发方裁量）

1. **统一容器路径（推荐）**：tcpListen/udpBind 返回与 tcpConnect 相同的带
   `__finalize` 的容器对象，`tcpClose`/`udpClose` 内部改为从容器 attr 取 ctx
   （`SocketTcpFinalize` 已有完整关停逻辑，可复用为 close 语义）。向后兼容方面
   需要评估现有把返回值当 PTR 使用的代码（含 udpClose 的解引用约定）。
2. **关停阶段的保底处理**：VM 关停（`EmergencyReleaseAll`/`~VM`）时对 event loop 遗留的
   `WatchFd` 注册统一执行 `UnwatchFd + close + SocketContextFree`。这不改变 API 形态，
   但覆盖不到「中途丢弃且没有 close」这种情况。
3. 两者可以叠加使用：1 修根因，2 是关停阶段的保底防御。

## 验证记录

- Linux（Deepin 8C，ASan+LSan）：tcpListen/udpBind 探针各复现 1×128B 的 `SocketContext`
  泄漏；tcpConnect/fs/array/pty/http 的对照探针全部干净。
- 全量 LSan 门禁审计（698 项语料）0 泄漏。既有测试都显式 close，缺口只出现在
  「没有 close」这种情形，由本单的守卫用例固定住。
