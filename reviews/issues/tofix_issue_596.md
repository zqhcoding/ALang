# tofix_issue_596 — verify 定时等待守卫在推进时钟前等待子进程就绪（#596）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_596_verify_timed_waits_guard_race_20261230.md`

## 修复内容

- `tests/cli/test_cli_verify_timed_waits.al` 的 `Advance` 在推进前等待 50ms，并在两处顶层等待前等待子进程写出的就绪标记。
- `tests/cli/verify_child_timed_waits.al` 在进入顶层 `signal.waitSignal` 与最后一段 `time.sleep` 之前写就绪标记
  `SIGNAL-WAIT` 与 `SLEEP-WAIT`。

## 验证记录（2026-12-30）

- macOS arm64：连续 20 次通过。
- Linux x86_64 构建主机（全量套件同时在运行）：连续 20 次通过；修复前单独复跑 5 次 4 次判负。
