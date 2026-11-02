# tofix_issue_254 — REPL 违反 readLine 契约（命令永不分发 / EOF 崩溃 / eval 裸调用）

- **状态**: tofix（2026-11-02 修复落树，待蓝军验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_254_repl_stdin_contract_20261102.md`；RED 守卫 `tests/repl/test_repl_stdin_contract.al`（蓝军 `6014fe98` 落盘，本修复转绿）

## 定案

纯 REPL 消费侧缺陷（VM 行为符合 SPEC §15.2）：`repl/repl_core/core.al` 的
ReplLoop 把 readLine() 返回值当裸行消费，而契约是**保留行尾终止符 + EOF 返
void**。三处连锁失效：

1. 命令分发全等比较收到 `"/quit\n"` 永不命中 → 一切输入坠入 eval，`/quit`
   被当除法表达式解析，`can not handle token: [Operator: Div]` 致命；
2. 空行检查 `inputStr.len == 0` 永不命中（空行实为 `"\n"`）→ `eval("\n")`
   打出脏结果 `=> <unknown>`；
3. EOF 时 readLine 返 void，直接 `.len` → TypeError，Ctrl-D/管道尽即崩溃栈。

## 修复（repl/repl_core/core.al 单点）

- readLine 返 void → break 出循环，走 DisplayExit 优雅 Goodbye（EOF 收尾）；
- 剥终止符（先查 `\r\n` 再查 `\n`，码点 slice）后再做命令分发 / 空行检查 /
  历史记录——三处消费统一见裸行；
- `eval(inputStr)` 包 try/catch：eval 边界把诊断转为可捕获 RuntimeError，
  捕获后 `DisplayError(e.message)` 打印并继续——REPL 存活于诊断输入
  （单据所引「ALang 无 try/catch、诊断不可捕获」前提已过时）。

## 验证

- 守卫 `tests/repl/test_repl_stdin_contract.al`（蓝军 RED → 本修复转绿，
  双臂：`/quit` 分发 Goodbye；空行+EOF 无 TypeError 无 eval 泄漏）；
- 手工三臂：`printf '/quit\n' | al repl/repl.al` → Goodbye rc=0；
  `printf '\n' | ...` → 无脏结果、Goodbye rc=0；
  `printf '1+2\nfoo bar\n/quit\n' | ...` → `=> 3`、
  `!! Error: not defined symbol: 'foo'`、Goodbye rc=0——错误输入后循环存活；
- pty 交互臂（蓝军取证形态）：真实 tty 下 `/help` 等命令分发恢复（分发与
  EOF 契约同源，管道臂转绿即证契约修复）。
