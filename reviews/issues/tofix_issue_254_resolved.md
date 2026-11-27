# tofix_issue_254: REPL 违反 readLine 契约（命令永远分发不到 / EOF 时崩溃 / eval 没有防护）

- **状态**: tofix（2026-11-02 修复已提交进仓库，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_254_repl_stdin_contract_20261102.md`；回归守卫 `tests/repl/test_repl_stdin_contract.al`（审计方在 `6014fe98` 提交进仓库，本次修复让它转为通过）

## 定案

问题完全在 REPL 这一侧的消费代码，VM 的行为符合 SPEC §15.2。`repl/repl_core/core.al` 的
ReplLoop 把 readLine() 的返回值当成不带行尾的一行来用，而契约规定 readLine 会
保留行尾终止符，并且 EOF 时返回 void。由此连锁出现三处失效：

1. 命令分发做的是全等比较，拿到的却是 `"/quit\n"`，永远不相等。结果所有输入都落进 eval：
   `/quit` 被当成除法表达式解析，报 `can not handle token: [Operator: Div]` 并致命退出；
2. 空行检查写的是 `inputStr.len == 0`，而空行实际上是 `"\n"`，因此永远不成立，
   `eval("\n")` 会打出没有意义的结果 `=> <unknown>`；
3. EOF 时 readLine 返回 void，代码直接对它取 `.len`，于是 TypeError。用 Ctrl-D 结束输入
   或者管道输入读完时，进程就崩在这里。

## 修复（repl/repl_core/core.al 单点）

- readLine 返回 void 时 break 跳出循环，走 DisplayExit 正常输出 Goodbye，EOF 由此正常收尾；
- 先剥掉行尾终止符（先看 `\r\n`，再看 `\n`，按码点用 slice 处理），之后才做命令分发、
  空行检查历史记录。这三处消费看到的都是不带行尾的一行；
- `eval(inputStr)` 包上 try/catch：eval 边界把诊断变成可捕获的 RuntimeError，
  捕获之后调用 `DisplayError(e.message)` 打印并继续循环。这样 REPL 遇到有诊断的输入
  也不会退出。（单据里引用的「ALang 无 try/catch、诊断不可捕获」这个前提已经过时。）

## 验证

- 守卫 `tests/repl/test_repl_stdin_contract.al`：审计方提交时是预期失败，本次修复之后转为通过。
  两个分支分别检查 `/quit` 分发到 Goodbye，以及空行加 EOF 时没有 TypeError、eval 也没有
  漏出错误；
- 手工三个分支：`printf '/quit\n' | al repl/repl.al` 输出 Goodbye，rc=0；
  `printf '\n' | ...` 没有多余输出，输出 Goodbye，rc=0；
  `printf '1+2\nfoo bar\n/quit\n' | ...` 依次输出 `=> 3`、
  `!! Error: not defined symbol: 'foo'`、Goodbye，rc=0，说明输入出错之后循环还在；
- pty 交互分支（审计方采集现场时用的形态）：真实 tty 下 `/help` 等命令的分发恢复正常。
  命令分发和 EOF 处理依据的是同一条契约，管道分支转为通过就说明契约修复生效。
