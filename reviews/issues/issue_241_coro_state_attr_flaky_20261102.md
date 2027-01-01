# Issue #241: [coroutine/调度竞态] 协程句柄 `.state` 属性读取偶发 TypeError（str 槽）

- **类目**：coroutine / VM 竞态（非确定性）
- **风险**：中（双协程交错的观测代码可能随机崩溃）
- **日期**：2026-11-02
- **状态**：open（复现脚本待重建；2026-12-23 LoadAttr 诊断护栏已落地，见文末记录）
- **复验**：2026-11-02 在最新构建上以 3 种重建变体（双协程观测句柄、in-coroutine
  属性读取 + 主线程读取、yield 后双句柄读取）共 70 次运行**均未复现**。审计时的
  复现脚本为一次性临时文件、已删除，原始交错的某个要素未被重建命中。保留工单与
  根因方向；修复前需先按原始描述重建可靠复现（建议 TSan 复跑辅助定位）。

## 现象（实测）

协程句柄 `.state` / `.done` 属性读取在特定双协程交错形态下**非确定性**失败：

```
TypeError: expected object slot for LoadAttr, got: str
```

同一脚本多次运行：12/20 与 4/10 比例失败；失败点既出现在协程体内
（watcher 打印 `y.state`），也出现在主线程（`w.state`）。控制组（单协程读
done 句柄 `.state`/`.done`、相同模式但少一个句柄）各 20 次全稳定。

## 复现形态（要点）

生成器协程 `yield` 后由另一协程与主线程同时观测同一句柄的 `.state`
（两个观测方 + yield 停泊 + 句柄作为参数传入协程体）。完整脚本随修复
任务重建；要点：两个 `co` 交错 + `yield` 停泊 + 双方读 `.state`。

## 影响

基于 `.state` 的观测/看护代码（轮询等待、超时看护）可能随机崩溃；
指向句柄槽位/属性存储在交错调度下的生命周期缺口。

## 根因方向

疑似句柄对象在 yield 停泊 + 双引用观测交错下的槽位复用/GC 时序问题
（属性加载读到非对象槽）。非 SPEC 偏差，纯实现缺陷。

## 修复方向

1. `LoadAttr` 协程句柄路径增加可诊断断言（失败时打印槽 tag 与来源指令）；
2. 复核 yield 停泊时句柄参数槽与 upvalue 的保活；
3. 用 TSan（见 docs/agents/tsan.md）复跑该形态。

## 开发方限时重新复现（2026-11-03）

两个重建变体（观测者协程高频轮询 `.state` × 停泊/唤醒交错、双观测者
并发轮询）共 50 跑全绿；与审计方 70 跑未复现一致——原始交错要素仍未命中。
TSan 复跑以可靠复现为前提（无复现则无信号），维持 open 待原始形态重建
（建议下游以真实观测代码对照二分）。单内修复方向 1（LoadAttr 可诊断
断言）仍可作为低成本护栏先行。


## 2026-12-20 复核（当前 HEAD）

当前 HEAD（`555a92ac5`，macOS arm64 release）条件下本单维持 open 不变：可靠复现仍
未重建（原始交错要素未命中），TSan 复跑以可靠复现为前提。上一轮两变体 50 跑全绿
与审计方 70 跑未复现的记录仍然有效；本会话预算分配给守卫可直验的缺陷面，复现重建
（建议下游以真实观测代码对照二分）保持待办。#527 批次的取消投递修复
（`CancelledError` 可捕获化）与本单的 `.state` 读取路径无相交面。

## 2026-12-23 护栏落地

修复方向 1 落地：`LoadAttr` 的非对象接收者路径在抛 `TypeError` 前向 stderr 输出
`[LOADATTR-DIAG]` 行（属性名、槽类型、读者帧的代码名与 pc）。任何套件轮或下游压力
运行再触发该形态时，崩溃输出即可直接定位读取点与污染槽，无需独立复现脚本。当前
树（含诊断）coroutine 类目聚焦套件全绿；`AL_CO_SCHED_STRESS=on` 下句柄状态观测用例
30 跑零失败，诊断行零触发（该形态仍未复现）。复现重建与 TSan 复跑维持待办。

## 2026-12-27 一次套件目击的归因

Windows 主机全量轮主轮（树 d14c45487）`tests/coroutine/test_co_state_matrix.al` 判负：消息为
`state must be one of the five SPEC states, got done`，现场没有 `[LOADATTR-DIAG]` 行。推演与
实测归因为守卫自身的竞态，不是本单记录的句柄槽形态：该断言对五个字面量各做一次
`c.state` 属性读取，工作协程在求值期间经历 RUNNING → SUSPENDED → RUNNING → DONE 时，五次
读取可以分别落在不与对应字面量相等的位置，随后消息里的读取已是 done。`state` 字段是
`std::atomic<CoroState>`，取值恒在五种状态之内。六个同写法的守卫已改为读取一次后比较
（`test_co_state_matrix.al` 与五个 cancel/waitany 窗口守卫），单次读取形式下全部通过。本单
记录的 TypeError 形态仍未复现，维持 open。

## 2026-12-28 TSan 复跑与句柄槽压力探针

- TSan 复跑（macOS arm64，本机 TSan 流程，io+coroutine 两类目默认轮）：7 份报告全部落在
  已跟踪的既有家族（exit-worker-state、safepoint 入口、按设计共享对象属性的守卫程序），
  stdin 队列与协程句柄路径零报告。
- 句柄槽压力探针（`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=1`）：24 个 Holder
  协程各持有 8 个子协程句柄、高频 `.state`/`.done`/`.result` 读取、两轮之间重度字符串
  churn（低阈值触发频繁回收），连续 5 轮全部干净完成，`[LOADATTR-DIAG]` 零触发、状态值
  全部在五种 SPEC 状态内。探针初次版本曾触发看门狗中止，归因为探针自身缺陷（子协程
  带 fault 结束后读取 `.result` 重抛异常杀死 Holder，主协程 `recv` 永久停泊），修正后
  五轮干净。
- 结论：本单的 TypeError 形态仍未复现；诊断护栏继续在套件轮内值守。维持 open。

## 2027-01-01 压力探针（macOS arm64 与 Windows 构建主机，当前树）

`tests/coroutine` 下读取 `.state` 的 40 个用例在 `AL_CO_SCHED_STRESS=on AL_CO_MN=2` 下各运行 10 轮，共 400 次，全部通过，
`[LOADATTR-DIAG]` 零触发。Windows 构建主机的 `tests\run.ps1 -only coroutine -fresh` 四轮的日志里同样没有 `[LOADATTR-DIAG]`
行。本单记录的 TypeError 形态仍未复现，维持 open。
