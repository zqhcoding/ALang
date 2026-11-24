# Issue #304 — [vm/语义·低-中] 资源配额异常族不一致：`--max-output-bytes` 抛 `BudgetExceededError` 而 `--max-coroutines` 抛 `RuntimeError`，宿主无法统一接住资源上限

- **分类**: VM / 执行治理（资源配额错误族 × 异常类型契约）
- **风险**: **低-中**——agent 宿主按 exceptions.h 设计注释
  （「BudgetExceededError — a VM-native resource budget ... Soft budgets
  throw this catchable error so agent hosts can wrap up gracefully」）
  用 `catch e : BudgetExceededError` 统一接住软资源上限；协程上限命中
  时实际抛裸 `RuntimeError: coroutine limit exceeded (--max-coroutines)`，
  统一接住面失效（只能兜底 catch 全部）。
- **日期**: 2026-11-20（蓝军 quota 探针实测）
- **状态**: **resolved（2026-11-24 红方验收）**——test_safety_quotas 守卫
  直跑 rc=0（协程上限臂按消息钉 + 异常族断言过）+ 聚焦套件
  type_annot,cli,safety 三模式 53/53 全绿（macOS ASan 树 `c2e773b7`）。
  spawn 站点的协程
  上限抛点改抛 `BudgetExceededError`（`.kind = "coroutines"`），消息保持
  `coroutine limit exceeded (--max-coroutines)` 不变（既有断言按消息钉）；
  同一检查点同时覆盖 `--max-coroutines` 与 `capability.setQuota` 运行时
  调低两种入口。SPEC §20.7 配额表行与 §8.3.5.15 `.kind` 清单同步；SPEC
  守卫 test_resource_quotas.al 协程臂补异常族断言；safety/runtime-tuning
  注释同步。聚焦门禁 safety + SPEC 20_governance 全绿。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64 release）

| 配额 | 命中异常 |
|---|---|
| `--max-output-bytes 40` 超额 print | `BudgetExceededError`（可捕获，探测输出 "output-quota=deny ok"） |
| `--max-coroutines 3` 第 4 个 spawn | `RuntimeError: coroutine limit exceeded (--max-coroutines)` |

## 期望

同一资源上限概念（RuntimeQuota 家族 + 墙钟预算）统一 `BudgetExceededError`
（或统一并入其一个族），`.capability` 式资源名属性（如 `.quota =
"coroutines"`）供宿主细分。exceptions.h 的 BudgetExceededError 设计注释
即为该契约的权威表述。

## 源码证据

- `lang/c/vm/exceptions.h` BudgetExceededError 注释（软预算契约）；
- 协程上限抛点（RuntimeError 站点，待红方随修对齐；grep
  "coroutine limit exceeded" 定位）。

## 复现

```bash
al --max-coroutines 3 <(loop spawning 8 coroutines)  # 第 4 个 spawn 抛 RuntimeError
al --max-output-bytes 40 <(print 200 bytes)          # 抛 BudgetExceededError
```
