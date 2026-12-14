# Issue #398: [pty·中] read 超时截断到 int（2^32 变 0/负）；wait 弃管 HUP 忽略子进程；rows/cols 不校验；UTF-8 跨块拆断

- **分类**: pty 模块（参数校验与生命周期）
- **风险**: 中（超时值翻转语义——立即返回或无限等；忽略 HUP 的子进程永久泄漏；非法尺寸进内核；非法 UTF-8 上抛）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03 修复 POSIX 臂 + Windows 臂；fix 见下）

## 现象

1. `read/readBytes` 超时 `static_cast<int>(int64)`：4294967296 → 0（立即返回空）、4294967295/2^31 → 负值（按 -1 无限等）——SPEC 承诺非负超时永不无限等。
2. `wait()` 对忽略 HUP 的子进程：15s 排水 + 3s 挂起等待后把 `__childPid` 置 -1 返回 -1（与"已回收"同值），kill/close/finalizer 全部因 pid<=0 早退——子进程永久存活且句柄失去处置能力。
3. rows/cols 不校验直接 cast unsigned short：0/负/70000 进 TIOCSWINSZ（子进程 stty 看到 0 0 / 65535 65535 / 4464 80）；spawn 的非 int 行列静默跳过而 setSize 抛 TypeError（不一致）。
4. read 分块直通 `strdup(buf)`：多字节字符跨块拆断返回非法 UTF-8（os.spawn 同场景做 U+FFFD 替换，不一致）。

## 修复方向

超时先范围校验（>INT32_MAX 或非法类型 → TypeError/ValueError；负 = 无限按 SPEC 明文化）；wait 弃管前升级 SIGKILL 后备并保留 pid 或显式弃管状态区分；rows/cols 范围校验（spawn 与 setSize 一致）；read 出口按字符串长度做 UTF-8 边界处理（残尾留缓冲）。守卫：超时三值、HUP 忽略子进程被收割、尺寸负向、跨块 UTF-8 完整性。

## 修复记录（2026-12-03）

- **超时范围**：`pty.read`/`pty.readBytes`（POSIX 与 Windows 两臂）在截断 cast 前校验 `> 2147483647 → ValueError`；负值保持无限等待（SPEC 已明文化）；非 int 保持 TypeError（Windows read 原先静默忽略非 int，改为显式 TypeError）。
- **尺寸校验**：`modules/pty/pty_util.h` 新增共享 `PtyValidateSizeRange`（1..65535 → 否则 ValueError）。spawn 的非 int 行列由静默跳过改为 TypeError，范围越界 ValueError；setSize 同范围。Windows 臂 spawn/setSize 同构。
- **wait 升级**（POSIX `PtyWaitApplyResult`）：3 秒挂断窗后子进程仍存活 → SIGKILL + 2 秒回收窗 → 回收成功按信号死亡解码（128+SIGKILL）；仍存活（内核不可中断态）则**保留 pid**，kill/close/finalizer 保留处置能力，wait 返回 -1（与已回收的 -1 用 poll() 区分）。旧代码此处直接清 pid 返回 -1，子进程永久泄漏。
- **wait 双模式（Windows 臂补齐）**：原实现 `WaitForSingleObject(INFINITE)` 无界阻塞且不支持协程挂起——新实现 `PtyWaitWorkerWin`：15 秒排水窗内轮询进程 + 排空 ConPTY 输出管道（防满管卡死子进程，排水输出照 POSIX 契约落到 `__drainedOutput`）→ 超时 TerminateProcess + 2 秒窗 → 回收取码（`waitStatus`），未收则保留 pid 返回 -1；协程路径 Submit + CoroBlockWithCleanup 挂起（`pty_context.h` 增 `winProcessHandle`）。
- **UTF-8 残尾**：`pty_util.h` 新增 `PtyLenientUtf8Decode` + `PtyGetPendingBytes/SetPendingBytes` + `PtyMakeReadString/PtyMakeReadBytes`：read 的字符串出口统一经"pending + 本块 → NUL 校验 → 宽松解码（无效字节 U+FFFD、不完整尾字节留 pending）"重组，`readBytes` 先交付 pending 原始字节再清空。POSIX 与 Windows 两臂全部出口（resume/同步/drained）同构接入。
- 守卫 `tests/pty/test_pty_timeout_size_utf8.al`：超时三值（2^32/2^31 ValueError、-1 无限、非 int TypeError）、尺寸负向矩阵（spawn/setSize 各形态）、跨块 UTF-8（cat 回显：残尾 held → 补齐成"中"；readBytes 原始交付 pending）、HUP 忽略子进程（`trap '' HUP; exec sleep 30` → wait 返回 137 且 pid 清零，全程约 20 秒）。连跑 3 次稳定；`--only pty` 全绿。
- Windows 臂修改（spawn/setSize 校验、超时、UTF-8 重组、wait 双模式重写）本机无 Windows 工具链不编译，随 Windows 实机验证批次确认；POSIX 臂全套验证在本机完成。
