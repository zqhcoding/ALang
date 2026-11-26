# Issue #100 — [协程/低·规格澄清提案] recover() 在 finally 之外静默返回 void

- **分类**: 协程（panic/recover，§13.6.1）/ 规格澄清提案
- **风险**: **低**（位置写错的 recover() 调用静默无效，本应暴露的编程错误被掩盖）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 验收：采纳原设计定案，编译期拒绝已实现）

## 现象（实测）

```al
try {
    r = recover()   # finally 之外调用
    # r == void，无任何错误
} catch e { }
```

设计文档（`design/coro_concurrency_plan.md` §6.1）原始定案："**仅在 finally 块内
合法（编译期检查，其它位置抛 RuntimeError）**"。交付的 SPEC §13.6.1 只定义了
finally 内的行为（消费在途 panic / 无 panic 返回 void），未写 finally 之外的
行为——实现为静默 void。与设计定案相比丢了编译期/运行期拒绝。

## 风险

`recover()` 误写进 catch 块或普通代码路径时静默返回 void：若有在途 panic，
**panic 被静默丢弃**（消费语义是否在任意位置生效，实测 finally 之外有在途 panic 时的
行为需红队复核；本审计探针仅覆盖无 panic 场景），编程错误被掩盖。

## 提案

按原设计定案补齐：recover() 在 finally 之外调用 → 编译期拒绝（优先，parser
已知所在 handler 栈）或运行时 RuntimeError；SPEC §13.6.1 补一句边界描述。
在定案前，SPEC 应至少补"finally 之外行为未定义/返回 void"的明文。

## 复现

`/tmp/opencode/probe_panic.al`（R1 段：`recover outside finally returned: void`）。
