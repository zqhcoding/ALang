# tofix Issue #84: eval() 编译失败静默返回 void

- **修复**: 2026-09-24
- **对应 issue**: `issue_84_eval_compile_fail_silent_void_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

真根因在**解析器**而非 eval 本身：悬尾二元运算符（`1 +` 后到达 EOF）在
rhs 解析失败时，各优先级层静默 `return nullptr`——token 已被消费无法
回溯，语句被整体丢弃，得到空 AST。eval 编译空模块返回 void，全链路
无任何诊断；`--code` 与文件入口同样受影响。

修复：

1. **解析器**（`lang/c/parser/parser.h/.cc`）：新增
   `[[noreturn]] RejectDanglingOperator(op)`——已消费运算符的 rhs 解析
   失败为硬语法错误（带 caret 定位诊断 `expected expression after '+'`；
   正常编译 exit，`SetExitOnParseError(false)` 路径 throw）。十个层级
   全部接线：logical or/and、bitwise or/xor/and、comparison、shift、
   additive、multiplicative、unary（`-`/`!`/`~`/`not`）。
2. **eval/exec**（`lang/c/vm/vm.cc` EvalOrExec）：解析错误经既有
   catch 转 `RuntimeError` 抛出（catchable），消息前缀按调用者区分
   （`eval: syntax error:` / `exec: syntax error:`——此前 exec 也误标
   eval）。采用 issue 修复建议的方案 (b)：可捕获诊断，不 exit。
3. **SPEC §18.6**（两表 + 注记行）：eval 行从「致命编译诊断不可捕获」
   修订为「编译失败抛可捕获 RuntimeError（前缀 eval:/exec: syntax
   error:），运行期错误照常抛出」，并明文「动态代码的语法笔误不会
   静默降级为 void」。

## 定案说明

SPEC 原文（致命不可捕获）与实现既有设计（EvalOrExec 注释明言
"never exit() the whole VM"，运行期错误本就可捕获）相悖；选择可捕获
方案与 eval 的运行期错误形态一致，且避免从 intrinsic 深处 exit。
SPEC 已同步（issue 授权二选一）。

## 守卫同步（tofix 流程内）

`tests/builtin/test_eval_syntax_error_silent.al` 按单内「任一形态可
接受」授权重写为 GREEN：eval/exec 编译失败断言可捕获 RuntimeError +
消息前缀；eval 运行期错误保持可捕获。

## 验证记录（红方）

- 守卫全绿；`eval("1 +")` 未捕获时 rc=1 且报告定位到调用点（不再
  静默 void 后继续执行）。
- `al --code "1 +"` 得到 `expected expression after '+'` 带 caret 的
  编译期错误（此前为空 AST 静默通过）。
