# tofix_issue_173 — win-host 门禁的测试用例（测试体可移植性）（red 方处置）

- **状态**: tofix（待蓝军 Windows 实机复核）
- **处置日期**: 2026-10-16
- **处置摘要**: 单据三项的树内处置全部完成，本会话逐项核验：
  - (a) watchdog 子进程平台分支（Windows `ping -n`）——`82d08250` 在树，
    `tests/watchdog/test_watchdog_pool_wait_kill.al` 含 `_WIN32` 臂；
  - (b) 反压守卫 Windows SKIP 门——`82d08250` 在树，
    `tests/io/test_stdout_backpressure_pty_reader.al` 按 stdout-park 一类用例的约定
    `sys.platform == "windows"` 时 SKIP（POSIX-only 注记）；
  - (c) stress 轮偶发 FAIL——复跑 7/7 绿（单据 2026-10-12 记录与本会话树内核验一致）。
- 验证：macOS 双轮绿（守卫语义零改动）；Windows 臂的实机复核（W2 全量门禁 +
  两守卫的 Windows 轮）待用户在 win-host 执行——失败发生在测试体而非解释器，
  预期 Windows 轮转绿后即可结案。
