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

同族对象均有专名：`channel`/`waitGroup`/`mutex`/`atomic`/`coScope`（`type().name`
可辨识）。生成器包装对象（`MakeGeneratorFromCall`，`vm.cc:21388-21457`，
`className` 未设为 "generator"）。影响：`type(x).name == "generator"` 判别、
错误消息可读性。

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

首次 next() 携带 SlotException 值（类保留 ✓，生成器任务顺带修复的行为）；
终态后的重复访问走协程故障重抛路径，类退化为 RuntimeError 且消息变形。
与 `.result` 幂等重抛的并行形态一致但与"同样抛该异常"文本不符。

## 复现

`/tmp/opencode/probe_gtype.al`、`/tmp/opencode/probe_generator.al`（G2 段）。
合规侧守卫已落盘 `tests/coroutine/test_audit_generator.al`（首次抛出类保留断言；
两处偏差断言按 SPEC 书写会挂红，故仅在 issue 记录）。
