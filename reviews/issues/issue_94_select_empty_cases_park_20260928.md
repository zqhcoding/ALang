# Issue #94 — [协程/中] channelSelect 空 cases / 非法 case 项永久停车，不抛 TypeError

- **分类**: 协程同步原语（channelSelect）
- **风险**: **中**（SPEC 明文 TypeError；主协程上下文直接挂死进程，协程上下文永久泄漏该协程 + 5ms 轮询定时器）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 蓝军验收通过，证据见 stage75_coro_report.md §9）

## 现象（实测）

SPEC 13.12："`cases` 为 list，每项 `[ch, "recv"]` 或 `[ch, "send", value]`；
**空 list 或非法项抛 TypeError**"。实际：

| 输入 | 预期 | 实际 |
|---|---|---|
| `channelSelect([])`（主协程） | TypeError | **永久停车，进程挂死**（gtimeout 4s 不退出） |
| `channelSelect([])`（协程内） | TypeError | 协程永久停车（`.wait(2000)` 超时实证），5ms 轮询定时器持续空转 |
| `channelSelect([42])`（主协程） | TypeError | 同挂死 |
| `channelSelect([[ch, "recvx"]])` | TypeError | TypeError ✓（`case kind must be 'recv' or 'send'`） |

对照：非法 **kind 字符串** 的校验存在且正确；**空 list 与非 list 项**完全无校验，
落入"无就绪 case → 挂起轮询"路径。主协程上下文又因 issue #91 的死守卫无法拦截。

## 修复方向

`IntrinsicChannelSelect` 入口（`vm.cc:4251` 起）扫描 cases 时对空 list 与
非 list/缺 kind 项抛 TypeError（扫描发生在挂起前，同步可抛）；主协程无就绪
且无 deadline 的场景与 issue #91/#92 一并纳入 all-asleep 死锁检测。

## 复现

`/tmp/opencode/probe_sel1.al`（主协程挂死）、`/tmp/opencode/probe_sel3.al`
（协程内挂死）。合规侧守卫已落盘：`tests/coroutine/test_audit_select_edge.al`。
