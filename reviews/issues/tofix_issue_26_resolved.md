# tofix Issue #26: 非常规文件字符设备 stdin（`< /dev/null` 类）四读路径 EOF 挂起

- **开发方修复**：2026-09-11
- **来源**：`issue_26_devnull_stdin_eof_hang_20260911.md`（#24 验收过程中审计方探针发现）
- **状态**：tofix（待审计方验收）

## 根因

#24 的修复系列用 `StdinIsRegularFile()`（`fstat S_ISREG`）把常规文件 stdin
引到同步读。`/dev/null` 是字符设备，`S_ISREG` 为假，四条读路径
（readRaw/readLine/input/`>:` 类型槽）仍走事件路径。macOS kqueue 接受 char
设备注册，但此类描述符永远不会出现 EOF 边沿，协程在
kevent() 中停车（四探针 rc=124）。同步读对 /dev/null 立即返回 0 字节，即 EOF（`78cdcb41` 的
非协程阻塞尾已证明），但协程路径此前没有复用这一做法。

## 修复内容（lang/c/vm/vm.cc、vm.h）

| 变更 | 说明 |
|---|---|
| `StdinIsRegularFile()` → `StdinReadsSync()` | 推广为「同步安全描述符」判定：`S_ISREG \|\| (S_ISCHR && !isatty(STDIN_FILENO))`。常规文件与**非 tty 字符设备**（/dev/null、/dev/zero 等）走同步读（立即 EOF/数据，语义同 cat）；tty（S_ISCHR + isatty）保留事件路径以支持逐键交互与 `setRawMode`。结果进程生命周期内缓存 |
| 四读路径调用点 | readRaw/readLine/input/InstStdCin 的同步分支改用新判定（分支结构与 `#if !defined(_WIN32)` 边界不变）；注释同步更新 |
| Windows | 不动——`PollStdinOnce` 已声明覆盖 disk/console/pipe（含 NUL 设备），本缺口为 POSIX kqueue/epoll 侧 |

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **issue 单四条复现探针全部转正**：readRaw/input/readLine → `void=true` rc=0；
   `x >: int` → 可捕获 `EOFError`（退出码 1，符合 #24 统一的 EOF 三态契约）。
2. **常规文件不回归**：`< file` 重定向同步路径照常（`readLine` 返回行内容）。
3. **新守卫**：`tests/io/test_stdin_devnull_eof.al`——自含式（os.popen 拉起 ALANG_BIN 子进程
   + `< /dev/null` shell 重定向，Windows 经 uname 自 SKIP），断言四读路径 EOF 三态
   （A/B/C=true、D=throws）；修复前该子进程停车 → 套件 30s 超时后备失败。
4. **全量**：主套件 774/774（0 失败，含全部 .input 重定向/FIFO 混合钉）、SPEC 全过。

## 边界澄清

- 管道/套接字：仍走事件路径（kqueue 对其 EOF 边沿正常，#24 验收已覆盖）。
- tty 交互：不受影响（isatty 排除）。
- `/dev/zero`：同步读将持续供数（cat 语义）——挂起形态消失，属预期行为。
- Linux epoll 对 char 设备的行为未实测；同步判定在两平台同样安全（同步读必然到达 EOF）。
