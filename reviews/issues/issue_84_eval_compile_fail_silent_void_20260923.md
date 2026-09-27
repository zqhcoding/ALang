# Issue #84 — eval() 编译失败静默返回 void（SPEC 明文为致命编译诊断）

- **分类**: 内置函数（eval）/ SPEC-实现不一致
- **风险**: 中（静默失败 → 错误向下传播）
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/builtin/test_eval_syntax_error_silent.al` — **RED 守卫**：断言 eval 语法错误不得静默返回 void。

## 现象

`eval("1 +")` → **返回 void，无任何错误消息，进程正常退出 0**。SPEC 行为声明与之相反且两条路都不符合：

| 声明/实际 | 行为 |
|---|---|
| SPEC §18.6 eval 行 | 「代码编译失败为**致命编译诊断，不可捕获**」 |
| 实际 | 静默 void（既非致命诊断，也非可捕获异常）|

对照：`eval("undefined_sym + 1")`（运行期错误）正确抛出可捕获 NameError ✓。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.6 控制流行 eval：`(str[, dict[, dict]]) -> any`（「代码编译失败为致命编译诊断，不可捕获」）。

## 源码证据

- `lang/c/vm/vm.cc:10197` 附近（IntrinsicType_eval/exec 分派）：编译失败路径吞掉诊断返回 void（行号见 VM eval/exec 处理段；与 exec 共用该路径，`exec` 同样受影响）。

## 危害

- 动态代码笔误（最常见的错误形态）完全静默——调用方拿到 void 继续运行，错误在数据流下游以莫名形态爆发，排查成本极高。
- SPEC「不可捕获」的意图是阻止用户吞掉编译错误，实现却让 VM 替用户吞了。

## 修复建议

编译失败按 SPEC 改为致命编译诊断（ReportError + exit），或定案为可捕获的 CompileError/ParseError 异常并同步 SPEC 二选一；`exec` 同步。守卫按定案重写。
