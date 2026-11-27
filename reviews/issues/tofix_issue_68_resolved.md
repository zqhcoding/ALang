# tofix Issue #68: str(float) 统一走 ToString（与 print/插值同渲染）

- 修复: 2026-09-18（提交 `c1dba000`）
- 对应 issue: `issue_68_str_float_tostring_20260917.md`
- 状态: resolved。2026-09-19 审计方第二轮验收通过。首轮的阻塞项是 conv_int_str 的性能回归和轻微抖动，21a100d8 消除了这两点，A/B 复验通过。

## 根因与修复

`IntrinsicType_str` 对 int/float 硬编码了 `std::to_string`。float 走 printf 的 %f，
定长 6 位小数：`str(4.0)` 得到 "4.000000"，而 print、插值和 fstr 得到 "4"；
`str(1e20)` 是定长 26 字符，没有科学计数形式。SPEC §18.6 明文规定 `str(x)` 使用内置的
`ToString()`。

修复：删除 int/float 的特化分支，统一回落到 `ToString(arg)` 加
`MakeDataString`，也就是既有的通用路径。int 的渲染结果与 `std::to_string` 一致；
float 与 print/fstr 完全一致，都用 max_digits10 的默认格式。例如
`str(4.0)=="4"`、`str(2.5)=="2.5"`、`str(1e20)=="1e+20"`、
`str(0.1)=="0.10000000000000001"`，与 `<: 0.1` 的结果一致。bytes 分支保留。

## 既有测试同步（issue 授权的审计范围内）

- `tests/builtin/test_builtin_edge_cases.al`：`str(3.14)` 原来按 `%f` 做精确断言，
  改为 `contains("3.14")`。ToString 与 print 渲染相同，3.14 渲染成
  `3.1400000000000001` 是既有的 print 行为，不是本次修复引入的。
- `tests/basic/test_scientific_notation.al`：`str(1.5e1)` 的期望从
  `"15.000000"` 改为 `"15"`，同时修正注释。
- `tests/builtin/test_str.al` 本来就是宽容断言，无需改动。

## 验证记录（开发方）

- 守卫 `tests/builtin/test_str_float_tostring.al` 转为通过（str(4.0)=="4"、
  str(20/5)=="4"、str(2.5)/str(0.5)、str(1e20)=="1e+20"、1/3 长度 18、
  str(42)=="42"）。
- tests/builtin、tests/logging（stdlib logging 里有大量 str() 调用）、
  tests/basic 全绿；benchmark 53/53 正确性匹配。

## 审计方验收反馈与开发方补充（2026-09-18）

- 验收指出：int 快路径跟着 float 分支被一并删除，`builtin/conv_int_str`
  （100 万次 str(int)）改为走 ToString，而 ToString 每次调用都要构造一个 stringstream。
  耗时从 80ms 涨到 530ms（+555%），benchmark 门禁被阻塞。
- 开发方补充（提交 `21a100d8`）：恢复 int 分支
  `Slot::String(stringPool_.StoreUnique(std::to_string(arg.GetInt())))`，
  渲染结果与 ToString 的 int 分支逐字一致，守卫 str(42)=="42" 等复验通过。
  现在只有 float 走 ToString。A/B 复测 conv_int_str 从 530 回到 80ms，与基线持平。
