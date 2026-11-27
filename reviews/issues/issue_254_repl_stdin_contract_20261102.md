# Issue #254: [repl/中] REPL 违反 readLine keep-terminator 与 EOF void 契约：命令分发永不匹配，空行/EOF/错误输入均致崩溃或脏输出

- **类目**：repl / 应用层对 VM stdin 契约的误用（VM 行为本身符合 SPEC 契约，缺陷纯在 repl 消费侧）
- **风险**：中（REPL v0.1.0 交互功能整体不可用：命令永不分发、首个错误输入即杀死进程、EOF 崩溃退出；但隔离在 repl 模块，不涉及 VM/编译器）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 审计方验收通过：test_repl_stdin_contract.al 直接运行通过，双轮套件通过；状态行 2026-11-16 审计对齐）
- **复验**：2026-11-02 品牌名归一改动（`"AL > "` 提示符）的 REPL 验证环节发现，管道/pty 双臂当场探测确认。

## 现象（实测）

SPEC §15.2（SPEC_zh.md:7159，双语一致）明文规定 readLine 契约：结果**保留行尾
终止符**（`\n` 或 `\r\n`，与 Python `sys.stdin.readline()` 一致；无终止符的末尾
片段原样返回）；**EOF 返 void**。C++ 实现同款表述：
`lang/c/vm/core/intrinsics.cc:1175-1177`（"a '\n'-terminated line keeps it"）、
`intrinsics.cc:1155-1159`（EOF 统一返 void）、`stdio.cc:706`
（"consumers strip it themselves"）。

而 REPL 消费侧（`repl/repl_core/core.al`）把 readLine 结果当裸行使用，三处违反：

1. 命令分发精确匹配裸命令（`repl/repl_core/commands.al:7-11` IsReplCommand →
   ArrayContains 全等比较 `"/quit"` 等），带终止符的 `"/quit\n"` 永不命中；
2. 空行检查 `inputStr.len == 0`（core.al:72）永不命中（空行实为 `"\n"`，len=1）；
3. EOF 时 readLine 返回 void，直接参与 `.len` 取属性，抛出 TypeError 崩溃。

实测三臂：

- **管道臂（直接验证契约）**：`printf 'abc\ndef' | al probe.al` →
  `len=4 content=[abc
  ]`（保留 `\n`），无终止符尾行 `len=3`（裸返回）。VM 行为与 SPEC 一致。
- **命令分发（管道 + pty 双证）**：
  - `printf '/quit\n' | output/bin/al repl/repl.al` →
    `can not handle token: [Operator: Div]`，由 core.al:84 `eval(inputStr)` 抛出，
    进程随即终止，无 Goodbye；
  - pty 探针（ALang `pty.spawn` 拉起 `output/bin/al repl/repl.al`，喂 `/help\n`）→
    同样落入 eval（`can not handle token`）。真实 tty 下分发同样失效，且首个
    eval RuntimeError 未被捕获，进程当场死亡（退出无 Goodbye）。
- **EOF/空行臂**：`printf '\n' | output/bin/al repl/repl.al` →
  空行打出 `=> <unknown>` 脏结果；下一次 readLine 返 void，并报出下面的崩溃：
  `core.al:72:12: TypeError: expected object slot for LoadAttr, got: void`
  即 REPL 无法在 EOF 优雅退出（Ctrl-D 即崩溃栈）。

## 影响

REPL 作为交互式 Shell 不可用：任何命令（/help、/quit、…）永不分发；首个非表达
式输入即杀死整个进程；EOF（Ctrl-D/管道读到末尾）崩溃退出而非 Goodbye。品牌归一提交
`85fb54a3` 的提示符验证正是被此问题掩盖（/quit 无法优雅退出）。无数据破坏，
不涉及 VM/编译器行为。

## 根因方向

`repl/repl_core/core.al:41-88` ReplLoop 对 readLine 返回值的消费全面违反契约：
未剥终止符（分发与空行检查失配）、未处理 EOF void（`.len` 崩溃）、
`eval(inputStr)`（core.al:84）是裸调用、无错误恢复（REPL 打印诊断后应存活并继续）。
另 `repl/REPL_IMPLEMENTATION_PLAN.md:43,52`「ALang 无 try/catch、eval 诊断不可
捕获」的前提已过时——现行语言两者皆备（try/catch 见 SPEC §8.1；eval 边界把诊断
转为可捕获 RuntimeError，`lang/c/compiler/compiler.cc:70`），修复无语言层障碍。

## 修复方向

ReplLoop 单点修复：

1. readLine 结果按契约剥离行尾 CR/LF（注意保留无终止符尾行的裸返回语义，勿用
   无差别 rstrip 丢弃行尾合法空白）；
2. EOF（void）→ 走 DisplayExit 优雅退出；
3. `eval` 包 try/catch，诊断打印后继续循环；
4. 空行（剥终止符后 `len == 0`）→ continue，不再落入 eval。

守卫：`tests/repl/test_repl_stdin_contract.al`（先以失败用例提交，两个断言分别锁定「/quit 优雅
退出」与「空行 + EOF 不崩溃、不落入 eval」），修复后转为通过。
