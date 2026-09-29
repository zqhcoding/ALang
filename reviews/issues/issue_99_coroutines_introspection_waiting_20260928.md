# Issue #99 — [协程/低·规格澄清提案] coroutines() 不含 WAITING（停车）协程，泄漏不可观测

- **分类**: 协程内省（§13.13.4）/ 规格修订提案
- **风险**: **低**（功能按"队列快照"实现自洽；但内省的实用价值——泄漏协程检测——落空）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 验收：提案 1 采纳并实现，WAITING 协程进入快照）

## 现象（实测）

两个停车在 `time.sleep(0.3)` 的协程存活期间，`coroutines()` 返回空列表
（快照只含调度器就绪队列中的协程；`vm.cc` 队列合并语义）。SPEC 13.13.4：
"返回当前调度器跟踪的协程句柄列表（不含主协程，不含已从队列移除的完成协程）"——
"跟踪"与"队列"的措辞歧义使 WAITING 协程的归属无定论。

## 为什么值得澄清

协程泄漏（永久停车在无唤醒者的 channel/mutex 上、忘 wait 的 coScope 子协程）
恰恰只表现为 WAITING 状态——当前 API 对这类问题**零可观测性**。对照：

| 实现 | 语义 |
|---|---|
| Go `runtime.NumGoroutine()` | 统计全部存活 goroutine（含阻塞中） |
| **ALang `coroutines()`** | **仅就绪队列快照，停车协程不可见** |

## 提案（二选一）

1. **实现增强**：`coroutines()` 合并停车注册表（`nativeParkedCoros_`）、
   result 等待者、stdin/stdout 驻留与各原语等待者——返回全部非 DONE 非 main 协程；
2. **SPEC 澄清**：明文"仅就绪队列快照"，并把全量内省列为后续 API（如 `coroutines(true)`）。

相关守卫：`tests/coroutine/test_audit_variants.al`（join 后排空断言）、
`tests/coroutine/test_co_introspection.al`（既有）。
