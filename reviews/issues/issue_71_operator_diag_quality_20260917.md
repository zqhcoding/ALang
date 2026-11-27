# Issue #71: 运算符诊断质量四项：切片赋值拒绝无位置诊断 + 融合指令文案分叉 + 误导性目标描述 + `.len()` 提示缺失

- **分类**: 编译器/VM 诊断质量
- **日期**: 2026-09-17
- **状态**: **resolved**（2026-09-18 开发方修复合入 45280d1b；2026-09-19 审计方验收通过，双守卫转正，见 tofix_issue_71_resolved.md）
- **风险等级**: 低

## 现象与证据

### (a) 切片赋值的拒绝经由内部日志输出，没有源位置诊断

```al
lst[1:3] = [9, 9]
```
实际输出（rc=1）：
```
2026-09-17 20:34:04.139 P6165 T3028dd90 ERROR [compiler.cc:1343 CompileAssign] Not a Name, Attribute or Subscript, but Slice
```
无 `file:line:col`、无 caret（^ 指示行）、非编译诊断格式。拒绝本身正确（SPEC §9.7:4226
「未支持」），但用户拿到的是内部日志而非可定位错误。
- 源码：`lang/c/compiler/compiler.cc:1343–1344`
  （`LOG_E << ...; exit(EXIT_FAILURE);`，该处应使用 ReportError 并携带 target 位置）。

### (b) 融合常量二元指令错误文案与普通路径分叉

- `true + true` → `binary add const with unsupported type`
  （vm.cc:18886 区，BinaryConstFusion 产物 InstBinaryAddConst 族）；
- 普通路径 → `only support int, float or string binary operation[+], but got {...}`
  （vm.h BINARY_OP / InstBinaryAdd）。
- 同形态的指令也受影响：`[1,2] * 2`（binary mul const）、Sub/Div/Mod const 族。
- 源码：`lang/c/vm/vm.cc:18815–19140` 融合指令族错误文案。

### (c) 字符串下标写报「list subscript」

- `s = "abc"; s[0] = "x"` → `TypeError: expected object slot for list subscript, got: str`。
  目标是字符串（不可变），消息却指向 list，误导排障方向。
- 源码：`lang/c/vm/vm.cc` InstStoreSubscript 前置类型检查（13768 区 Load 与
  14061 区 Store 共用的 object-slot 断言文案）。

### (d) 字符串 `.len()` 缺引导提示

- `"abc".len()` → `AttributeError: unknown string method 'len'`；
- 数组同形态在早期修复（阶段 1 issue #4）后已给出
  `'len' is a property, not a method -- use '.len' without parentheses`
  （`tests/error/test_list_method_len_call.expected`）。字符串应对齐。

## 复现测试用例

- `tests/error/test_slice_assign_diagnostic.al` + `.expected`（当前 RED：
  期望 `.al:5:` 源位置格式诊断，现为日志行）
- `tests/error/test_operator_msg_quality.al`（当前 RED：(b) 期望与普通路径
  一致的 `only support ...` 文案；(c) 期望消息含 string 目标描述；
  (d) 期望含 property 引导提示）

## SPEC 引用

- §9.7（4226）切片赋值未支持 → 拒绝是对的，缺陷在诊断格式；
- §18.6 尾注（13046–13048）snake_case 及方法误用给引导性错误的项目惯例。

## 危害

低危：不影响语义正确性，但 (a) 使合法排障路径失效（CI 中只看到 rc=1），
(b)(c)(d) 直接误导用户修复方向。

## 修复方案建议

(a) CompileAssign 的 fall-through 改 ReportError（带 target 表达式行列）；
(b) 融合指令族复用普通路径文案（或统一抽错误消息构造函数）；
(c) Store 路径按实体类型分派文案（string → 「string is immutable / 不支持下标赋值」）；
(d) 字符串方法查找失败时对 `len` 补与数组一致的 property 提示。
