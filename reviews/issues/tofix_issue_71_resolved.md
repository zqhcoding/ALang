# tofix Issue #71: 运算符诊断质量四项（位置诊断 + 文案统一 + 目标指认 + 提示）

- **修复**: 2026-09-18（提交 `45280d1b`）
- **对应 issue**: `issue_71_operator_diag_quality_20260917.md`
- **状态**: resolved（2026-09-19 审计方第二轮验收通过。首轮的阻塞项 conv_int_str 性能回归与
  微漂移已由 21a100d8 消除，A/B 对照（修复前后两次构建对比复测）通过）

## 修复内容（四项）

1. (a) 切片赋值被拒绝时没有位置诊断：`CompileAssign` 落空路径原来是
   `LOG_E << ...; exit(...)`，只输出内部日志，没有 file:line:col，也不是编译诊断
   格式。改为 `ReportError(..., "unsupported assignment target " +
   ToString(target) + ": slice assignment is not supported (SPEC 9.7)")`，
   携带 target 行列与 caret。拒绝本身是正确的，这里只修正诊断通道。
2. (b) 融合常量二元指令的文案分叉：`InstBinary{Add,Sub,Mul,Div}Const`
   后备分支原来报内部文案 "binary {add,sub,mul,div} const with unsupported
   type"。统一为普通路径的引导式文案
   `only support ... binary operation[op], but got {lhs, rhs}.`
   （Add 与普通 InstBinaryAdd 逐字一致；rhs 由 `ConvertConstType` 还原后
   ToString 渲染）。
3. (c) 字符串下标写误报「list subscript」：`InstStoreSubscript` 前置
   检查对字符串实体增设分支，改报
   `string does not support subscript assignment (strings are immutable); build a new string instead`。目标指认由此准确；其余非对象实体维持原文案。
4. (d) 字符串 `.len()` 缺少引导提示：`HandleStringMethod` 在未知方法后备
   前，对 `len`/`length` 补上与数组一致的提示
   `'len' is a property, not a method -- use '.len' without parentheses`。

## 守卫同步（在案）

- `tests/error/test_slice_assign_diagnostic.expected` 的位置模式
  `.al:5:` 同步为 `.al:6:`。守卫文件当前版式中切片赋值语句位于第 6 行
  （原期望按旧版式第 5 行书写）；该模式的本意是验证「源位置格式的
  诊断」，不是具体行号本身。匹配方式是固定串子串匹配（run.sh `grep -qF`）。
  按 tofix 流程同步并记录于此。

## 验证记录（开发方）

- `tests/error/test_operator_msg_quality.al` 转正：(b) true+true 与
  `lst*2` 均含 "only support" 且无 "const with unsupported type"；(c)
  消息含 string 目标；(d) 消息含 property 提示。
- `tests/error/test_slice_assign_diagnostic.al` 转正（rc=1，输出含
  `test_slice_assign_diagnostic.al:6:4:` 与 caret 行、消息含 "Slice"）。

## 审计方验收反馈与开发方补充（2026-09-18）

- 验收指出：四项中文案项 (b) 把 `ConvertConstType` 加两次 `ToString`
  注入四个 `always_inline` BinConst 处理器的冷 throw 尾部，这段代码随指令体
  内联进 dispatcher 的大函数。vm.cc 的 __TEXT 由 2375680 涨至 2392064
  （+16KB），微基准出现同向漂移 +2~10%，这是微漂移归因的一部分。
- 开发方补充（提交 `21a100d8`）：文案保持逐字不变，把消息组装抽成
  `VM::BuildBinopConstTypeMessage`（`__attribute__((noinline))`，vm.h
  私有成员），四个处理器里只留一次普通调用。A/B 复测：binop_int +10.1%
  → 0%，漂移进入 ±2.6% 的噪声区间，且符号跨轮翻转（归因于布局噪声）。
  `test_operator_msg_quality` / `test_slice_assign_diagnostic` 复验通过。
