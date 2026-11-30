# Issue #398: [pty·中] read 超时截断到 int（2^32 变 0/负）；wait 弃管 HUP 忽略子进程；rows/cols 不校验；UTF-8 跨块拆断

- **分类**: pty 模块（参数校验与生命周期）
- **风险**: 中（超时值翻转语义——立即返回或无限等；忽略 HUP 的子进程永久泄漏；非法尺寸进内核；非法 UTF-8 上抛）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P3 批次）

## 现象

1. `read/readBytes` 超时 `static_cast<int>(int64)`：4294967296 → 0（立即返回空）、4294967295/2^31 → 负值（按 -1 无限等）——SPEC 承诺非负超时永不无限等。
2. `wait()` 对忽略 HUP 的子进程：15s 排水 + 3s 挂起等待后把 `__childPid` 置 -1 返回 -1（与"已回收"同值），kill/close/finalizer 全部因 pid<=0 早退——子进程永久存活且句柄失去处置能力。
3. rows/cols 不校验直接 cast unsigned short：0/负/70000 进 TIOCSWINSZ（子进程 stty 看到 0 0 / 65535 65535 / 4464 80）；spawn 的非 int 行列静默跳过而 setSize 抛 TypeError（不一致）。
4. read 分块直通 `strdup(buf)`：多字节字符跨块拆断返回非法 UTF-8（os.spawn 同场景做 U+FFFD 替换，不一致）。

## 修复方向

超时先范围校验（>INT32_MAX 或非法类型 → TypeError/ValueError；负 = 无限按 SPEC 明文化）；wait 弃管前升级 SIGKILL 兜底并保留 pid 或显式弃管状态区分；rows/cols 范围校验（spawn 与 setSize 一致）；read 出口按字符串长度做 UTF-8 边界处理（残尾留缓冲）。守卫：超时三值、HUP 忽略子进程被收割、尺寸负向、跨块 UTF-8 完整性。
