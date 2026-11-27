# Issue #68: str(float) 未按 SPEC 使用 ToString，与 print/插值渲染分叉

- **分类**: VM / 内置函数
- **日期**: 2026-09-17
- **状态**: resolved（2026-09-18 开发方修复合入 c1dba000；首轮验收因 conv_int_str 性能回归受阻，21a100d8 恢复 int 快路径后，2026-09-19 审计方验收通过，见 tofix_issue_68_resolved.md）
- **风险等级**: 中

## 现象

float 存在三套渲染，其中 str() 与 SPEC 规定不符：

| 表达式 | 输出 | 路径 |
|---|---|---|
| `<: 4.0` / `%"{4.0}"` / `fstr(4.0)` | `4` / `4` / `4` | ToString（ostream, max_digits10）|
| `str(4.0)` | `4.000000` | `std::to_string`（printf %f 定长 6 位）|
| `str(1e20)` | `100000000000000000000.000000` | 同上（26 位定长，无科学计数）|

同一值在 print、f-string 插值、fstr 与 str() 下渲染不一致；
`str(1e20)` 定长展开 26 字符，日志/序列化场景不可用。

## 复现测试用例

- `tests/builtin/test_str_float_tostring.al`（当前 RED，预期失败守卫）
  断言 `str(4.0) == "4"`、`str(1e20) == "1e+20"`（ToString 口径），实测 %f6。

## SPEC 引用

- §18.6（12781）：`str(x)` | `(any) -> str` | 内置 `ToString()`；
- §18.6（12713）同义。

## 源码证据

- `lang/c/vm/vm.cc:8868–8871`（`IntrinsicType_str`）：int/float 分支硬编码
  `std::to_string(...)`，float 走 `std::to_string(double)` = %f 定长 6 位；
- 对照 ToString 实现 `lang/c/vm/vm.cc:1135–1139`
  （`setprecision(max_digits10)` 默认格式）与 fstr/插值的 AppendSlotStr 紧凑格式。

## 危害

违反 SPEC 明文（str = ToString）；字符串拼接结果与打印/插值不一致；
大数量级浮点转成的字符串长度急剧膨胀。int 分支 `std::to_string(int)` 与 ToString 一致，无影响。

## 修复方案建议

删除 `IntrinsicType_str` 的 int/float 特化分支，统一回落到 `ToString(arg)`
（8879–8881 现有通用路径）。注意核对既有依赖 %f 渲染的测试/stdlib
（`rg 'str\(' tests/ stdlib/` 抽查浮点用例）后合入。
