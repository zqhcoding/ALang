# #173: [tests 可移植性] win-host W2 验证暴露的三项测试缺口（sleep 命令 / 反压守卫未定标 / stress flake）

- **分类**: 测试可移植性（测试缺陷，非解释器缺陷）
- **风险**: 低-中（失真 Windows 验证判定；两个测试体可移植性缺口 + 一个 flake 看护项）
- **日期**: 2026-10-10
- **状态**: resolved（2026-11-07 审计方验收：(a)(b)(c) 树内处置核验成立，macOS 守卫（test_stdout_backpressure_pty_reader / test_watchdog_pool_wait_kill）本轮直跑绿；Windows 实机复核按平台受限裁定以代码审阅验收）


## (a) watchdog/test_watchdog_pool_wait_kill.al——POSIX `sleep` 命令

- main + single-worker 轮 FAIL，stress 轮 PASS（跨轮不一致由此而来）。
- 现场：`'sleep' is not recognized as an internal or external command` →
  `os.system` rc=1 → `assert(rc == 0, "os.system must survive the watchdog, rc=1")`。
- 测试用 `os.system("sleep 60")` 制造长任务；Windows 无 `sleep` 命令。与阶段 6
  "5 项 os.popen POSIX 写法缺口"同族（测试可移植性而非解释器缺陷）。
- **修复（已合入代码树）**：按平台分支制造长任务子进程——POSIX `sleep 3`，Windows
  `ping -n 4 127.0.0.1 > nul`（cmd 下无头、约 3s，与守卫时长匹配）；macOS 双轮
  + stress 轮全绿。

## (b) io/test_stdout_backpressure_pty_reader.al——macOS 定标守卫未适配 Windows 分支

- main + single-worker 轮 FAIL（两轮一致）。
- 守卫按 macOS pty 内核 outq 语义定标（stall 3×4MB、throttle 2×768KB@25ms、
  60KB/5s 下限）；Windows ConPTY 输出管道语义完全不同。stdout-park 家族历史上
  在 Windows SKIP（`6f75ca61`），2026-10-09 守卫迁入 tests/io 重定标时未随迁平台门。
- **修复（已合入代码树）**：恢复历史 Windows SKIP 门（`SKIP (POSIX-only)` + exit 0，
  与其他 POSIX-only io 套件同约定）；macOS 复跑全绿（守卫行为不变）。

## (c) coroutine/test_co_state_pins.al——stress 轮偶发

- W2 stress 轮 FAIL 一次（跨轮不一致：main/single PASS）；直接复跑
  `AL_CO_SCHED_STRESS=1` PASS。时序敏感 flake，无现场快照（harness 只记判行）。
- **复跑确认（2026-10-12）**：套件三模式轮（含 stress）绿 + 直接 stress 复跑
  7/7 绿——本机未复现；维持看护观察，若再现按 co_mn_debugging 流程带 stress 抓现场。

## 复现

```
<Windows 实机>
cd /d <checkout>
output\bin\al.exe tests\watchdog\test_watchdog_pool_wait_kill.al   # 修复后应 rc=0
output\bin\al.exe tests\io\test_stdout_backpressure_pty_reader.al  # 修复后应 SKIP (POSIX-only)
```
