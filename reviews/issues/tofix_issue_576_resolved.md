# tofix_issue_576 — readLine 按写入边界拆行：输入队列条目按来源区分（#576）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-27 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_576_stdin_readline_write_boundary_split_20261227.md`

## 根因回顾

`ConsumeInputQueueLineLocked` 以条目长度区分来源：单字符条目累积到 CR/LF，多字符条目
一律视为完整行。该规则只对 `feedInput()` 成立，而管道、伪终端与控制台交付路径入队的是
任意长度的字节流分块，Windows 控制台层还把导航键合成为多字节的转义序列条目。

## 修复内容

- `lang/c/vm/vm.h`：输入队列元素由 `std::string` 改为 `InputChunk{data, kind}`，`kind`
  取 `Stream`（stdin 字节流）、`Record`（一次 `feedInput` 调用）、`KeySequence`
  （Windows 控制台合成的导航键序列）；新增 `PushInputKeySequence`。
- `lang/c/vm/core/io/stdio.cc`：
  - `ConsumeInputQueueLineLocked` 改为按种类判定：流条目累积到行终止符，未遇终止符且流
    未结束时恢复条目并返回 `kBlock`；多于一个字符的记录条目结束当前行，单字符记录条目
    保持键击片段语义（随后的输入继续同一行）；按键序列条目被行读取器丢弃；流结束（EOF
    哨兵或 `inputClosed_`）时未终止的残片作为最后一行返回。多行条目的剩余部分回队时
    保留原种类。
  - `SyncReadLineKeepTerminator` 的队列出队阶段采用同一规则（多字符记录结束一行、单字符
    记录续行、按键序列跳过）。
  - `DrainInputQueueBytesLocked` 与 `DrainConsoleRecords` 适配新元素类型，后者把导航键
    序列标记为 `KeySequence`。
- `lang/c/vm/core/intrinsics.cc`：`feedInput` 入队为 `Record`；`readRaw` 的部分进度回队
  保持为 `Stream`。
- `SPEC_zh.md` / `SPEC_en.md` §15.2：`readLine` 行写明“行只在行终止符处结束、写入边界不
  拆行、流末残片原样返回、Windows 导航键不计入行文本”；`feedInput` 行写明“多于一个字符
  的一次调用是一条完整输入记录，只有一个字符的一次调用是键击片段”。

## 守卫

- `tests/io/test_stdin_readline_split_writes.al`：`os.spawn` 管道子进程循环 `readLine()`，
  父进程分多次写入一行、逐键写入、一次写入两行、流末写入无终止符残片后 `closeStdin()`；
  断言各行字节内容、残片为最后一行、随后的 `readLine()` 为 void、子进程退出码 0。
- `tests/io/test_stdin_readline_key_sequence.al`（Windows）：伪终端子进程在 `he` 与 `llo`
  之间收到 Up 与 Delete 的转义序列，行读回 `hello`；随后的 `readRaw(3)` 读到 Down 的
  序列 `1b5b42`。

## 验证（2026-12-27）

- macOS（本机）：`test_stdin_readline_split_writes.al` 在修复前的二进制上于首条断言判负
  （现场含 `L0=3:68656c`），修复后通过。首版修复把单字符 feed 也当作完整记录，聚焦套件
  的 `tests/io/test_readline_queue_file_mix.al` 随之判负（`l1=a`）；按既有契约修正后该
  用例、`tests/io/test_feedInput.al` 与 `tests/io/test_readraw_feedinput_path.al` 通过；
  `tests/repl/test_repl_lineedit.al` 的 Up 键召回输出与修复前一致。
- Windows 主机（树 6e62f5fe2 + 本修复）：三个 stdin 守卫中属于本单的两个通过；
  `tests/io/test_feedInput.al`、`tests/io/test_readraw_feedinput_path.al`、
  `tests/coroutine/test_co_intrinsic_direct.al` 通过；REPL 字节流探针在写入 Up 键序列后
  输出 0 字节（修复前输出续行提示符 `  ...> `）。

## 审计方验收记录（2026-12-30）

守卫 `tests/io/test_stdin_readline_split_writes.al` 在四种调度模式下通过（需设置 AL_TEST_BIN 直跑）。
