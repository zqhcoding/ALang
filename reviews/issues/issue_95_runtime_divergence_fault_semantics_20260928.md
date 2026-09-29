# Issue #95 — [协程/中] 单 worker 与并行运行时行为分歧（违反 §13.14 调度透明性）

- **分类**: 协程运行时（M:N 透明性 / 故障语义）
- **风险**: **中**（同一程序两种运行时下可观察行为不同；观察方无法写出可移植的 catch 代码）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 蓝军验收通过，证据见 stage75_coro_report.md §9）

SPEC 13.14："**调度透明性**：协程结果/异常/取消/超时契约（13.2、13.6）在并行模式下不变"。
以下实测分歧违反该契约（`AL_CO_MAXPROCS=1` vs 默认并行）：

## 1. 故障重抛的类与消息形态

`co` 内 `throw Exception("boom")`，观察方 catch：

| 运行时 | `type(e).name` | `e.message` |
|---|---|---|
| 并行 | `RuntimeError` | `unhandled exception in coroutine: <file>:<line>: boom` |
| 单 worker | **`Exception`**（原类保留） | **`boom`**（原始消息，无包裹前缀） |

两个运行时各执一词：单 worker 符合 27.5.1（"原异常类名保留"），并行符合 13.2.1
（"RuntimeError + unhandled exception in coroutine: <msg>"）——**SPEC 自身两节矛盾**，
实现各自选边。裸值 throw（`throw "str"`）两运行时一致转 RuntimeError。
裸 rethrow（`catch { throw }`）同样分歧（单 worker 保留 Exception，并行包 RuntimeError）。

## 2. waitAny 对故障子协程的语义

SPEC 13.2.6："全部故障不拦截——返回先完成者的索引"。

| 运行时 | 行为 |
|---|---|
| 并行 | 返回索引 ✓，`.result` 幂等重抛 ✓ |
| 单 worker | **故障直接从 waitAny 传播**（`waitAny threw: Exception \| q-fault`），索引语义丢失 |

## 3. 无人观察故障的致死时机

SPEC 13.6（单 worker 语义：调度点浮出即终止）与 13.14（并行："无人观察的故障在
观察前不终止进程"，退出时统一结算）各自自洽，但同一程序在两种运行时下
"故障后到观察前"之间能否执行后续语句不同。属文档化分歧，建议 SPEC 统一叙述。

## 复现

- `/tmp/opencode/probe_faultclass.al`（分歧 1，两种模式各跑一次）
- `/tmp/opencode/probe_wa_fault.al`（分歧 2）
- 套件守卫：`test_audit_wait_combinators.al` / `test_audit_states.al` /
  `test_audit_variants.al`（双形态兼容断言 + 注释引用本 issue）

## 修复方向

定案一个权威形态（建议：并行形态——带来源前缀的 RuntimeError 包裹 + 原类名入消息，
与 27.5.1 的"类名保留"解释为"消息中保留"），单 worker 对齐；waitAny 单 worker
在驱动期吞下故障改为登记观察（返回索引）。
