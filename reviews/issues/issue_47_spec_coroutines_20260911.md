# Issue #47: SPEC §13 协程：§13.3 与 §13.7 输入阻塞语义两说、CORO_SUSPENDED 状态漏 yield 来源

- **分类**：SPEC 一致性（协程）
- **风险等级**：中（`.state` 是用户可见 API，SPEC 给出的状态串与机制均过时）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC10/§BC13

## 现象（基线 `78cdcb41` 验证）

### 1. §13.3 与 §13.7 输入语义互相矛盾
§13.3（11209 行区段 @78cdcb41）：非阻塞输入"立即让出协程（**SUSPENDED 状态**），等待下次调度时重试。在主协程（非协程上下文）中保持传统的阻塞读取行为不变……仅当存在用户创建的协程时才会让出；主协程（单协程模式）保持阻塞行为不变"。

§13.7（11326 行区段）：主协程 I/O 为"**协作式阻塞**：挂起主协程，事件循环持续泵动……本协程在 I/O 完成或超时后自动恢复"——同章两表互斥。

实现支持 §13.7、否定 §13.3：
- `readLine`/`readRaw`/`InstStdCin`（即 `>: x`）空闲时一律置 **CORO_WAITING**（非 SUSPENDED），注册 stdin watcher 由 `StdinReadyCallback → CoroUnblock` 事件驱动恢复并 rewind 重试 pc（`lang/c/vm/vm.cc` 对应路径）；
- 主协程本身就是协程（Go 式调度："main code runs as a HeapFrame (coroutine)"），"主协程传统阻塞读取"分支已删除；
- 实测：读端协程阻塞 stdin 时另一协程查询其 `.state` 输出 **`waiting`**，非 "suspended"。

### 2. CORO_SUSPENDED 状态描述漏 yield 来源
§13.2.3/§13.8 状态表（11188/11373 行区段）：`COROSUSPENDED | "suspended" | 时间片用完，等待下次调度`。实现注释（`lang/c/vm/vm.h:888`）明确含第二来源："Cooperative yield — paused via `co yield` or intrinsic yield"。§13.9 yield 章节未说明 yield 后 `.state` 返回什么。

## 复现

```bash
# 两协程：一个阻塞读 stdin，另一个轮询其 .state → waiting（SPEC §13.3 称 suspended）
printf 'c = co(function() { x = readLine() })\n<: c.state\n' > /tmp/coro.al
./output/bin/al /tmp/coro.al < /dev/null
```

## 修复方案建议（供开发者合入）

1. §13.3 输入段改写为"双模式：任何上下文（含主协程）挂起为 CORO_WAITING，由事件循环 stdin watcher 恢复"，与 §13.7/§4.8 同步；删除"主协程传统阻塞"与"仅多协程才让出"表述。
2. 状态表说明改为"时间片用完**或 `yield` 让出**，等待下次调度"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；stdin/EOF 语义近期上游有系列修复（#24 相关），改写时以最新实现为准
