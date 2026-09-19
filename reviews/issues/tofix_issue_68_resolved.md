# tofix Issue #68: str(float) 统一走 ToString（与 print/插值同渲染）

- **修复**: 2026-09-18（提交 `c1dba000`）
- **对应 issue**: `issue_68_str_float_tostring_20260917.md`
- **状态**: **resolved**（2026-09-19 蓝军第二轮验收通过；首轮阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B 复验通过）

## 根因与修复

`IntrinsicType_str` 对 int/float 硬编码 `std::to_string`：float 走 printf %f
定长 6 位——`str(4.0)`="4.000000" 而 print/插值/fstr="4"，`str(1e20)` 定长
26 字符无科学计数。SPEC §18.6 明文 `str(x)` 使用内置 `ToString()`。

修复：删除 int/float 特化分支，统一回落 `ToString(arg)` +
`MakeDataString`（既有通用路径；int 渲染结果与 `std::to_string` 一致，
float 与 print/fstr 完全同口径——max_digits10 默认格式，如
`str(4.0)=="4"`、`str(2.5)=="2.5"`、`str(1e20)=="1e+20"`、
`str(0.1)=="0.10000000000000001"` 与 `<: 0.1` 一致）。bytes 分支保留。

## 既有测试同步（issue 授权的审计范围内）

- `tests/builtin/test_builtin_edge_cases.al`：`str(3.14)` 的 `%f` 精确断言
  改为 `contains("3.14")`（ToString 与 print 同渲染，3.14 渲染为
  `3.1400000000000001` 属既有 print 行为，非本修复引入）。
- `tests/basic/test_scientific_notation.al`：`str(1.5e1)` 期望
  `"15.000000"` → `"15"`（并修正注释）。
- `tests/builtin/test_str.al` 本就为宽容断言，无需改动。

## 验证记录（红方）

- 守卫 `tests/builtin/test_str_float_tostring.al` 转正（str(4.0)=="4"、
  str(20/5)=="4"、str(2.5)/str(0.5)、str(1e20)=="1e+20"、1/3 长度 18、
  str(42)=="42"）。
- tests/builtin、tests/logging（stdlib logging 大量 str() 调用）、
  tests/basic 全绿；benchmark 53/53 正确性匹配。

## 蓝军验收反馈与红方补充（2026-09-18）

- 验收指出：int 快路径随 float 分支一并删除，`builtin/conv_int_str`
  （100 万次 str(int)）改走每次调用构造 stringstream 的 ToString——
  80ms → 530ms（+555%），benchmark 门禁阻塞。
- 红方补充（提交 `21a100d8`）：恢复 int 分支
  `Slot::String(stringPool_.StoreUnique(std::to_string(arg.GetInt())))`
  （与 ToString 的 int 渲染逐字一致，守卫 str(42)=="42" 等复验通过）；
  仅 float 走 ToString。A/B 复测 conv_int_str 530 → 80ms（与基线持平）。
