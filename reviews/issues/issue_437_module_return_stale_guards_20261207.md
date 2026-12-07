# 437 — [测试维护/中] 两张模块级 return 守卫与现行"顶层 return 编译拒绝"语义相悖

分类：测试维护（守卫与规范相悖）。风险：中。日期：2026-12-07。状态：resolved（2026-12-07 审计方处置：两张守卫删除，骨架语义已被规范废除；拒绝面由既有 module return reject 守卫覆盖；module/control_flow 类聚焦回归 78/78 三轮全绿）。

## 现象

- `tests/control_flow/test_module_return_local.al` 第 6 行模块级 `return total`
  触发编译诊断 `'return' is not allowed at module top level`，守卫 RED（期望
  EXIT_CODE=0）。
- `tests/control_flow/test_if_return_try_body_execution.al` 第 21 行 if 跳过分支
  的模块级 `return` 触发同一诊断，守卫 RED（期望 BODY-EXECUTED）。

## 契约与定界

规范已显式规定模块顶层不能使用 `return`（编译拒绝，见 SPEC"模块顶层代码不能使用
return"条目），实现一致：`CompileReturn` 在 CodeModule 作用域无条件报编译错误
（`lang/c/compiler/stmt_assign.cc`）。该拒绝由 5256df633（2026-12-06，注解严格化
批次，提交说明含 "top-level return are compile errors. Seven guards; SPEC synced;
green"）引入，提交时漏改这两张旧守卫——两张守卫守护的"模块级 return 作为停机
语句"语义已被规范废除。

A/B 定界：将 #435 修复树的工作区改动 stash 后重建复跑，两守卫同样失败——预存在，
与 #435 修复无关。

## 影响

聚焦套件常红两张，门禁噪音。`test_if_return_try_body_execution.al` 还承载顶层早退
守卫的历史叙事，其骨架（模块级 return）已不合法，守卫意图随之失效。

## 处置方向

按现行规范处置两张守卫：`test_module_return_local.al` 的契约（模块级 return 停机
且后续语句不执行）已无合法表达形态，删除或改写为"模块级 return 触发编译错误"的
拒绝形态（`tests/module/test_module_return_reject.al` 已覆盖拒绝面）；
`test_if_return_try_body_execution.al` 的守卫意图（顶层早退守卫的跳转回填不落到
后续语句）需在无 return 的合法骨架上重写，或随该历史单据一并归档。守卫改写后聚焦
回归对齐。

## 复现

macOS arm64；AL_BIN 指向 output/bin/al：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/control_flow/test_module_return_local.al
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/control_flow/test_if_return_try_body_execution.al
```

实际退出码均为 1，诊断正文见"现象"。
