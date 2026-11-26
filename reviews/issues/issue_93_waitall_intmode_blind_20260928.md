# Issue #93 — [协程/中] waitAll/waitAny 对纯 int 列表跳过句柄校验（intMode 盲区）

- **分类**: 协程组合子 / 类型校验
- **风险**: **中**（SPEC 明文的 TypeError 不抛；waitAll 静默返回空列表、waitAny 误报 ValueError）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 蓝军验收通过，证据见 stage75_coro_report.md §9）

## 现象（实测）

| 输入 | SPEC 13.2.5/13.2.6 要求 | 实际行为 |
|---|---|---|
| `waitAll([1, 2])` | TypeError（元素须全为协程句柄） | **静默返回 `[]`** |
| `waitAll([1])` | TypeError | 静默返回 `[]` |
| `waitAny([1])` | TypeError | **ValueError "requires a non-empty list"**（误导） |
| `waitAll(["x"])` / `waitAll([true])` | TypeError | TypeError ✓ |
| `waitAll([handle, 1])`（混合） | TypeError | TypeError ✓ |
| `waitAll(1)`（非 list） | TypeError | TypeError ✓ |

## 根因

`List::intMode` 优化把纯 int 列表存进 `intElements`，`elements` 向量为空
（`vm.h:1312-1332`）。`IntrinsicWaitAll` 与 `IntrinsicWaitAny` 直接迭代
`arr->elements`（`vm.cc:21174-21182`、`vm.cc:21227+`）。纯 int 列表的循环体
一次都不执行，句柄校验整体被跳过；waitAll 返回空结果列表，waitAny 走空列表
分支误报 ValueError。

## 修复方向

迭代前先调用 `arr->FlushIntElements()`（`vm.h:1318` 已有规范入口，channel 等路径均如此），
或者校验循环改用 `Len()` 加按模式取元素。附带建议：对"直接迭代 elements"这一类调用点
做一次全仓排查。本审计只发现 waitAll/waitAny 两处（`grep -n "arr->elements" lang/c/vm/vm.cc`）。

## 复现测试

`/tmp/opencode/probe_wh_min2.al`、`/tmp/opencode/probe_wa_min.al`（探针，未入套件。
SPEC 行为断言在修复前会失败（挂红）；套件内 `test_audit_wait_combinators.al` 已登记
str/bool 元素的合规 TypeError 守卫）。
