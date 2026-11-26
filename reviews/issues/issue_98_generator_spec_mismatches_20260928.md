# Issue #98 — [协程/低] 生成器两处 SPEC 偏差：type 名与终态重抛类退化

- **分类**: 协程（生成器，§13.9.1）
- **风险**: **低**（功能正确，可观察元数据与 SPEC 文本不符）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 蓝军验收通过，证据见 stage75_coro_report.md §9）

## 1. type().name 返回 "object"，SPEC 要求 "generator"

SPEC 13.9.1："返回一个生成器对象（**type 名 "generator"**）"。实测：

```al
function G() { yield 1 }
print(type(G()).name)   # "object"（预期 "generator"）
```

同类对象都有专名：`channel`/`waitGroup`/`mutex`/`atomic`/`coScope`（`type().name`
可辨识）。生成器的包装对象是例外：`MakeGeneratorFromCall`（`vm.cc:21388-21457`）没有把
`className` 设为 "generator"。受影响的是 `type(x).name == "generator"` 这类判别，
以及错误消息的可读性。

## 2. 体内故障后重复 next() 的异常类退化

SPEC 13.9.1："函数体内未捕获异常从 next()/迭代处抛出，生成器随后终止
（**后续 next() 同样抛该异常**）"。实测：

```al
function G2() { yield 1; throw Exception("gen-boom") }
g = G2()
g.next()
g.next()   # Exception "gen-boom" ✓（首次，类保留）
g.next()   # RuntimeError "unhandled exception in coroutine: <file>:<line>: gen-boom"（类退化）
```

首次 next() 携带 SlotException 值，异常类保留 ✓，这是生成器任务顺带修复的行为。
生成器进入终态后的重复访问走协程故障重抛路径，异常类退化为 RuntimeError，消息形态
也随之改变。该行为与 `.result` 的幂等重抛形态一致，但与 SPEC "同样抛该异常"的文本不符。

## 复现

`/tmp/opencode/probe_gtype.al`、`/tmp/opencode/probe_generator.al`（G2 段）。
合规侧守卫已入库：`tests/coroutine/test_audit_generator.al`（首次抛出类保留断言；
两处偏差的断言若按 SPEC 书写会报失败，所以只记录在 issue 里）。
