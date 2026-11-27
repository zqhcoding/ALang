# tofix_issue_275: 类体属性空初始化器静默接受 → 解析期拒绝

- **对应 issue**: `issue_275_class_attr_empty_initializer_silent_20261107.md`
- **状态**: resolved（2026-11-11 审计方验收通过）
- **修复提交**: `21f1ddc1` fix(parser): reject an empty right-hand side after assignment operators
- **日期**: 2026-11-08

## 根因

`ParseAssign` 消费 `=` 后，`ParseExpr` 失败时只 `return nullptr`（不回退、不诊断）：
类体语句流的位置已越过 `=`，`}` 交给外层块闭合。于是 `x = }` 整体被静默丢弃，
属性从 ClassInfo 消失，运行期在远离出错位置的地方报 AttributeError。模块级
`x =`（EOF）同样以 rc=0 静默结束。同族缺陷：multi-assign 空 RHS 静默回退
重解析、aug-assign 空 RHS 静默丢弃。

## 修复内容（lang/c/parser/parser.cc/.h）

越过提交点后，空 RHS 是硬语法错误：单目标、多目标、增强赋值三种形态统一走
`RejectEmptyAssignRhs()`，报 "expected expression after '='"，caret 指向阻断
token，含以换行闭合块部的形态 `x = \n}`。已有专属下游诊断的形态不并入本错误
（避免劫持既有的定位契约）：`>:`/`<:` 语句形态（§4.8.2 文档化的赋值前缀
静默丢弃）、前导 `.`（float 专属消息）、`(`/`[`/`{` 开括号（回退路径的
"can not handle token" 定位报告）。换行续行保持合法：值在下一行照常解析。

## 验证

- RED 守卫转绿：`tests/class/test_class_attr_empty_initializer_reject.al`
  rc=1 + 引导诊断（单行形态 + 换行闭合形态）；
- 定点回归：unclosed-paren / mismatched-bracket / dot-float / `x = >:int`
  四形态诊断不变（`test_malformed_double_assign` 按新消息同步）；
- eval 路径：`eval("x =")` 抛可捕获 RuntimeError（errorRecovery 消化 fatal）；
- 聚焦回归六轮全绿（618×3 + 175 + 57 + 57）。

## 审计方验收（2026-11-11）

- RED 守卫直跑 rc=1 + caret 指阻断 `}`（换行闭合形态），与 `.expected` 声明的
  EXIT_CODE=1 一致；
- 定点探针四形态诊断不回退：`x = (1 + 2`（回退路径定位报告）、`x = 5.`
  （float 专属消息）、`x = >:int`（typed-read 既有诊断）、`x = = 5`（新消息）
  逐一实测符合；
- 换行续行合法保持：`a = [1,2]` 跨行 RHS 正常解析；
- `lastRecoveryStop_` 去重审读：fatal 诊断已在 sink、同 token 不二次上报，
  新 token 诊断不受抑制；
- 聚焦回归（parser 26×2 + lexer 40×2 + error 67×2 + class 54×2 等双轮缓存
  创建/加载）全绿，无既有诊断形态回归。
