# Issue #61: socket 模块 tcpListen/udpBind 返回裸 PTR SocketContext（无 __finalize）——持有至退出或丢弃未 close 即泄漏

- **日期**: 2026-09-15
- **状态**: resolved（2026-09-16 蓝军验收通过，见 `tofix_issue_61_resolved.md`——统一容器路径 + 命名空间注册表扫除，fire-and-forget 契约保留，双关幂等化，守卫已移出白名单）
- **严重度**: 低-中（128B/个 + fd 不关；用户不调用 close 才触发；fd 由 OS 兜底）
- **类别**: 原生模块资源生命周期（socket）
- **发现途径**: 阶段 5.5 GC 收口专项 T3——「资源对象持有至进程退出」定向探针 × Linux LSan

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
| `tcpConnect` | 容器对象（socket_adapter.cc:227-229 注册 `__finalize` → `SocketTcpFinalize` 关 fd + `SocketContextFree`） | 有 | **不泄漏**（ctx 经 ReleaseAll→CallFinalizer 释放，守卫探针干净） |
| `tcpListen`（:713） | `api->MakePtr(ctx)` **裸 PTR**（尾注释自认：handle 必须是 `SocketContext*` 供 `udpClose` 统一解引用） | **无** | **泄漏 128B** |
| `udpBind`（:823） | `api->MakePtr(ctx)` **裸 PTR**（同上，注释 :36-40 已自认「bare user-held PTR with no GC finalizer (UdpRecvfrom)」同族） | **无** | **泄漏 128B** |

裸 PTR slot 不受 GC 追踪（非 GcHeader），`CallFinalizer`（gc.cc:798）也无从触发——
无论 GC 回收还是 VM 关停（~VM → ReleaseAll），该 ctx 都没有释放路径。

**对照面（实测有效，非缺口）**：fs（`FsFileFinalize`）、array（`NdArrayFinalize`）、
pty（`PtyFinalize`）、http（`HttpResponseFinalize`，`MakeObject` 容器）的资源对象
「持有至退出」探针全部干净——`ReleaseAll → CallFinalizer` 链覆盖 `GcType_Object`
容器的 __finalize。tcpConnect 的容器路径亦然。

## 复现测试用例

- `tests/socket/test_hold_listener_exit.al`（已落盘，常规套件 rc=0；泄漏门禁下
  即守卫信号）
- `tests/socket/test_hold_udp_exit.al`（已落盘，同上）
- 门禁无豁免：两守卫在门禁下保持红色失败，直到本单修复落地（所有者裁决，不做白名单隐藏）。

## SPEC 引用

- §12.3 socket 模块（tcpListen/udpBind 返回值语义；「close 责任在调用方」未声明
  退出时的兜底行为）
- §21.7 GC 引用计数规则 / §22.3（原生 ctx 依附对象的释放契约）

## 修复建议（供红方裁量）

1. **统一容器路径（推荐）**：tcpListen/udpBind 返回与 tcpConnect 相同的带
   `__finalize` 的容器对象，`tcpClose`/`udpClose` 内部改为从容器 attr 取 ctx
   （`SocketTcpFinalize` 已有完整关停逻辑，可复用为 close 语义）；向后兼容面
   需评估现有把返回值当 PTR 用的代码（含 udpClose 解引用约定）。
2. **关停兜底**：VM 关停（`EmergencyReleaseAll`/`~VM`）时对 event loop 遗留的
   `WatchFd` 注册统一 `UnwatchFd + close + SocketContextFree`（不改变 API 形态，
   但不覆盖「中途丢弃未 close」的面）。
3. 两者可叠加：1 修根因、2 兜底防御。

## 验证记录

- Linux（Deepin 8C，ASan+LSan）：tcpListen/udpBind 探针各 1×128B `SocketContext`
  泄漏复现；tcpConnect/fs/array/pty/http 对照探针全部干净。
- 全量 LSan 门禁审计（698 项语料）0 泄漏——既有测试均显式
  close，缺口仅在「未 close」面，由本单守卫钉住。
