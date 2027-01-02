# tofix_issue_596 — verify 定时等待守卫在推进时钟前等待子进程就绪（#596）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_596_verify_timed_waits_guard_race_20261230.md`

## 修复内容

- `tests/cli/test_cli_verify_timed_waits.al` 的 `Advance` 在推进前等待 50ms，并在两处顶层等待前等待子进程写出的就绪标记。
- `tests/cli/verify_child_timed_waits.al` 在进入顶层 `signal.waitSignal` 与最后一段 `time.sleep` 之前写就绪标记
  `SIGNAL-WAIT` 与 `SLEEP-WAIT`。

## 验证记录（2026-12-30）

- macOS arm64：连续 20 次通过。
- Linux x86_64 构建主机（全量套件同时在运行）：连续 20 次通过；修复前单独复跑 5 次 4 次判负。

## 补充（2026-12-30）

守卫的慢服务端与 TLS 验证用例的服务端夹具共用端口 18443，快速轮次里两个服务端争用端口，守卫在绑定时报
`Address already in use`。守卫的服务端改用端口 18455。

Windows 构建主机上子进程的首次 `pty.read` 读到的是终端宿主输出的两段终端初始化序列，不是空串，守卫判
`PTY-EMPTY false`。该步的判据改为"读取结果里没有子进程的数据"，语义不变，两个平台一致。http 超时一步在 Windows
上的结果见本单末尾的验证记录。

## Windows 构建主机上的三处差异（2026-12-30）

- 终端宿主的初始化序列让计时读取立即返回：子进程在 Windows 分支先把初始化序列读掉，再做计时读取。
- 驱动在 Windows 上没有信号等待这一步，http 请求提前一步开始，它的超时与应答落在虚拟时间 2900 而不是 3200；
  驱动的期望时间按平台写出。
- 修复后 Windows 构建主机上连续 5 次通过，macOS 构建主机上连续 3 次通过。

## 审计方验收记录（2027-01-02）

守卫 `tests/cli/test_cli_verify_timed_waits.al` 在三平台套件运行的每一轮通过（Windows x64 上四轮）。修复经代码审读确认：定时
等待守卫在推进时钟之前等待子进程就绪。
