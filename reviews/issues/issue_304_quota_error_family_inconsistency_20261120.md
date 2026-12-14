# Issue #304: [vm/语义·低-中] 资源配额异常族不一致：`--max-output-bytes` 抛 `BudgetExceededError` 而 `--max-coroutines` 抛 `RuntimeError`，宿主无法统一捕获资源上限异常

- **分类**: VM / 执行治理：资源配额错误族与异常类型契约
- **风险**: 低-中。agent 宿主按 exceptions.h 的设计注释
  （「BudgetExceededError — a VM-native resource budget ... Soft budgets
  throw this catchable error so agent hosts can wrap up gracefully」）
  用 `catch e : BudgetExceededError` 统一捕获软资源上限异常。命中协程上限
  时实际抛出的是裸 `RuntimeError: coroutine limit exceeded (--max-coroutines)`，
  统一捕获失效，宿主只能 catch 全部异常做保底处理。
- **日期**: 2026-11-20（审计方 quota 探针实测）
- **状态**: resolved（2026-11-24 开发方验收）。test_safety_quotas 守卫
  直跑 rc=0（协程上限分支按异常消息匹配，异常族断言通过）；聚焦套件
  type_annot,cli,safety 三模式 53/53 全部通过（macOS ASan 树 `c2e773b7`）。
  spawn 站点的协程
  上限抛点改抛 `BudgetExceededError`（`.kind = "coroutines"`），消息保持
  `coroutine limit exceeded (--max-coroutines)` 不变（既有断言按消息匹配）；
  同一检查点同时覆盖 `--max-coroutines` 与 `capability.setQuota` 运行时
  调低两种入口。SPEC §20.7 配额表行与 §8.3.5.15 `.kind` 清单同步；SPEC
  守卫 test_resource_quotas.al 协程分支补异常族断言；safety/runtime-tuning
  注释同步。聚焦验证 safety + SPEC 20_governance 全部通过。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64 release）

| 配额 | 命中异常 |
|---|---|
| `--max-output-bytes 40` 超额 print | `BudgetExceededError`（可捕获，探测输出 "output-quota=deny ok"） |
| `--max-coroutines 3` 第 4 个 spawn | `RuntimeError: coroutine limit exceeded (--max-coroutines)` |

## 期望

同一资源上限概念（RuntimeQuota 家族与墙钟预算）统一抛 `BudgetExceededError`
（或统一并入同一个异常族），并带 `.capability` 式资源名属性（如 `.quota =
"coroutines"`）供宿主细分处理。exceptions.h 的 BudgetExceededError 设计注释
即为该契约的权威表述。

## 源码证据

- `lang/c/vm/exceptions.h` BudgetExceededError 注释（软预算契约）；
- 协程上限抛点（RuntimeError 站点，待开发方随修对齐；grep
  "coroutine limit exceeded" 定位）。

## 复现

```bash
al --max-coroutines 3 <(loop spawning 8 coroutines)  # 第 4 个 spawn 抛 RuntimeError
al --max-output-bytes 40 <(print 200 bytes)          # 抛 BudgetExceededError
```
