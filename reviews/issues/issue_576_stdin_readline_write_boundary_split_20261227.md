# 576 — [VM io/中] readLine 按写入边界拆行：管道分块与 Windows 控制台方向键被当作完整的一行

- **分类**: VM io（stdin 行读取：`readLine`/`input`/类型槽 `>:x`）
- **风险**: 中（正确性缺陷：写入方分几次写入一行时，`readLine()` 把每个无终止符的分块
  当作一行返回，行内容被截断；Windows 控制台下按一次方向键即令 `readLine()` 返回一个
  只含转义序列的“行”，REPL 因此进入续行模式且 Ctrl-C/Ctrl-D 失效）
- **日期**: 2026-12-27
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-27 开发方修复完成，待审计方验收）

## 现象（实测）

macOS，管道 stdin，子进程循环调用 `readLine()` 并打印每行的字节十六进制：

```
(printf 'hel'; sleep 0.4; printf 'lo\n'; sleep 0.4; printf 'ab'; sleep 0.4; printf 'cd\n') | al child.al
```

修复前输出 `line[0] len=3 hex=68656c`（`hel`）与 `line[1] len=2 hex=6c6f`（`lo`），即一个
逻辑行被拆成两行；`ab`/`cd` 同样被拆。修复后输出 `line[0] len=5 hex=68656c6c6f`
（`hello`）与 `line[1] len=4 hex=61626364`（`abcd`）。

Windows 主机，树 6e62f5fe2，ConPTY 驱动 REPL 的字节流探针（每次写入后读取 0.8 秒并输出
十六进制）：`x + 1\r` 求值得 `=> 8` 之后写入 Up 键序列 `ESC [ A`，REPL 随即输出续行提示符
（7 字节 `20202e2e2e3e20`，即 `  ...> `）；此后写入 `0x03`（Ctrl-C）、`0x04`（Ctrl-D）
输出均为 0 字节，会话只能靠关闭伪终端结束。同一探针在 macOS 输出
`0d1b5b324b0d414c203e2078202b20310d1b5b313043`（重绘为 `AL > x + 1`），行为正确。

套件侧表现：Windows 全量轮主轮（树 6e62f5fe2）`repl/test_repl_lineedit.al` 判负，现场
`FAIL: Up must recall the newest entry and echo it:   ...> `。

## 关键鉴别事实

- 伪终端在 POSIX cooked 模式下不复现：行由 tty 行规程组装，读侧一次拿到整行；真实管道
  没有行规程，每次写入各成一个分块，稳定复现。
- `feedInput()` 的既有契约有两面，均由测试钉住，修复必须保留：多于一个字符的一次调用是
  一条完整输入记录（`tests/io/test_feedInput.al` 以 `feedInput("first")`、
  `feedInput("second")`、`feedInput("third")` 后连续三次 `readLine()` 断言三行各自返回）；
  只有一个字符的一次调用是键击片段，与随后的输入拼在同一行
  （`tests/io/test_readline_queue_file_mix.al`：`feedInput("a")` 后重定向文件的首行读回
  `axyz`）。该契约与缺陷同源于一条以条目长度判定来源的规则。
- SPEC 对 `readLine` 的表述是“无终止符的**末尾**片段原样返回”：只有流结束时的残片才
  构成一行，写入边界拆行与 SPEC 相悖。
- Windows 控制台方向键的序列不是键入的字符：`DrainConsoleRecords` 把无字符的导航键记录
  翻译成终端转义序列（供 `readRaw` 这类按键读取器使用）后作为一个多字节条目入队。

## 根因

`lang/c/vm/core/io/stdio.cc` 的 `ConsumeInputQueueLineLocked` 用条目长度区分两种来源：
单字符条目累积到出现 CR/LF，多字符条目一律视为完整行并立即返回。该规则本意只服务
`feedInput()`，而 stdin 交付路径入队的是任意长度的字节流分块（管道与伪终端读取、
Windows 控制台按键记录及其合成的方向键序列），于是 `hel` 这样的分块被当作一行返回，
`ESC [ A` 也成为一行。行读取因此与写入方的分块方式耦合。非协程回退路径
`SyncReadLineKeepTerminator` 一直按终止符累积，行为正确，两条路径不一致。

## 复现命令

```
cd <checkout>
# macOS / Linux：管道分块
(printf 'hel'; sleep 0.4; printf 'lo\n') | output/bin/al <child>
# Windows：tests\run.ps1 全量轮主轮 repl/test_repl_lineedit.al 判负；
# 或以 pty 驱动 output\bin\al.exe 的 REPL，求值一行后写入 ESC [ A，观察续行提示符
```

守卫：`tests/io/test_stdin_readline_split_writes.al`（三平台，管道分块、逐键写入、单次
写入两行、流末无终止符残片；修复前在首条断言判负）、
`tests/io/test_stdin_readline_key_sequence.al`（Windows：方向键不入行文本，`readRaw` 仍
读到序列）。

## 修复方向

输入队列条目携带来源种类：流字节累积到行终止符；多于一个字符的 `feedInput` 记录保持一次
一条，单字符记录保持键击片段语义；合成的按键序列对行读取器不可见、对字节读取器照常
交付。非协程回退路径对记录条目采用同一规则。

## 验收标准

1. 两个守卫在各自平台通过，`tests/io/test_feedInput.al`、`tests/io/test_readraw_feedinput_path.al`
   与 `tests/io/test_readline_queue_file_mix.al` 保持通过。
2. Windows 全量轮主轮 `repl` 类别全绿。
