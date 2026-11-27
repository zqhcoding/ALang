# Issue #84: eval() 编译失败静默返回 void（SPEC 明文为致命编译诊断）

- 分类: 内置函数（eval）/ SPEC 与实现不一致
- 风险: 中。静默失败会让错误向下传播。
- 日期: 2026-09-23
- 状态: resolved。2026-09-27 审计方验收通过，守卫转为通过；修复提交见 git log。

## 复现测试用例

- `tests/builtin/test_eval_syntax_error_silent.al` —— RED 守卫：断言 eval 遇到语法错误时不得静默返回 void。

## 现象

`eval("1 +")` 返回 void，没有任何错误消息，进程正常退出 0。SPEC 的行为声明与之相反，而且两条路都不符合：

| 声明/实际 | 行为 |
|---|---|
| SPEC §18.6 eval 行 | 代码编译失败是致命编译诊断，不可捕获 |
| 实际 | 静默返回 void：既不是致命诊断，也不是可捕获异常 |

对照：`eval("undefined_sym + 1")`（运行期错误）会正确抛出可捕获的 NameError。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.6 控制流行 eval：`(str[, dict[, dict]]) -> any`（「代码编译失败为致命编译诊断，不可捕获」）。

## 源码证据

- `lang/c/vm/vm.cc:10197` 附近（IntrinsicType_eval/exec 分派）：编译失败路径丢弃诊断信息，直接返回 void。行号见 VM eval/exec 处理段；与 exec 共用该路径，`exec` 同样受影响。

## 危害

- 动态代码里的笔误（最常见的错误形态）完全静默。调用方拿到 void 继续运行，错误在数据流下游以莫名其妙的形态爆发，排查成本很高。
- SPEC 写「不可捕获」是为了阻止用户丢弃编译错误，实现却变成 VM 代替用户丢弃了它。

## 修复建议

编译失败按 SPEC 改为致命编译诊断（ReportError + exit），或者定案为可捕获的 CompileError/ParseError 异常并同步 SPEC，二选一；`exec` 同步。守卫按定案重写。
