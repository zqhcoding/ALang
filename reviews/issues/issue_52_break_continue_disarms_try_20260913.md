# Issue #52: try 体内 break/continue 使 catch 失效——循环后同 try 区域内的 throw 逃逸

- **日期**: 2026-09-13
- **状态**: fixed (2026-09-15, compiler only leaves tries opened inside the loop on break/continue and inlines their finally bodies; guard tests tests/control_flow/test_break_in_try_body.al and test_continue_in_try_last_iter.al pass)
- **严重度**: 高
- **类别**: 编译器/VM 正确性（loop jump × 异常 handler 生命周期）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-2

## 现象

`break`/`continue` 位于 **try 保护区域内**时，jump 前发射的 `Inst_TryExit` 会把该 try
的 handler 弹掉，而 jump 目标（循环出口/循环头后的代码）在词法上**仍处于同一 try
区域内**。此后同 try 区域内的 `throw` 不再被捕获：

```
try {
    while (true) { break }
    throw "boom"
} catch e { ... }
# 实测：boom 未捕获，rc=1（RuntimeError: boom 直接致命）

try {
    for x : [1,2,3] { if (x == 3) { continue } }
    throw "after-loop"
} catch e { ... }
# 实测：continue 发生在最后一轮时，after-loop 同样逃逸（rc=1）
```

注：`continue` 在「try 每轮重进」的循环形态下侥幸无害（下一轮 `Inst_TryEnter` 重新
注册 handler，`total=33` 探针正常），但**最后一轮 continue** 与**一切 break** 都会
留下无 handler 的 try 尾部区域。

## 根因

- `lang/c/compiler/compiler.cc:3762-3766`（CompileBreak）/ `:3796-3800`
  （CompileContinue）：按 Compiler 级全局计数 `tryDepth_` 发射 `Inst_TryExit`——该
  计数包含**包裹循环的 try**，而不仅是循环体内自己开的 try；
- `lang/c/vm/vm.cc:14816-14821` 附近：`Inst_TryExit` 无条件
  `exceptionHandlers_.pop_back()`，无归属校验；
- 循环出口 patch 目标在 try 体内（compiler.cc:3258-3262 等）。

## SPEC 引用

- §5.3.1/§5.3.2：break/continue 终止/跳过的是**循环**，语义上不应影响循环体外
  （但同 try 体内）代码的异常保护；§20 try/catch（catch 覆盖 try 体内全部语句）。
- 对照：catch 体内的 break/continue 已有专门处理与测试（tests/exception/
  test_catch_body_control_flow.al），try **体内**的形态无人覆盖。

## 复现测试用例

- `tests/control_flow/test_break_in_try_body.al`（当前 FAIL：throw 逃逸 catch）
- `tests/control_flow/test_continue_in_try_last_iter.al`（当前 FAIL：同族，continue 末轮）

## 风险等级与危害

高。异常保护静默失效：错误处理代码在「循环 + break」这一极常见组合下变成
「有时能捕获、有时致命」，且依赖循环是否走到 break/continue——典型的隐蔽生产
缺陷形态。

## 修复方案建议（蓝军仅建议，不合入）

循环编译入口记录 `loopEntryTryDepth_ = tryDepth_`；CompileBreak/Continue 只发射
`tryDepth_ - loopEntryTryDepth_` 个 `Inst_TryExit`（即只弹**循环体内部**自开的
try）。与 catch 体控制的既有处理（compiler.cc:4524 附近注释描述的机制）对齐。
