# #173 — [tests 可移植性] win-host W2 门禁三处测试面缺口（sleep 命令 / 反压守卫未定标 / stress flake）

- **分类**: 测试可移植性（测试缺陷，非解释器缺陷）
- **风险**: 低-中（失真 Windows 门禁判定；两个测试体可移植性缺口 + 一个 flake 看护项）
- **日期**: 2026-10-10
- **状态**: open（win-host W2 全量门禁发现）

## (a) watchdog/test_watchdog_pool_wait_kill.al——POSIX `sleep` 命令

- main + single-worker 轮 FAIL，stress 轮 PASS（跨轮不一致由此而来）。
- 现场：`'sleep' is not recognized as an internal or external command` →
  `os.system` rc=1 → `assert(rc == 0, "os.system must survive the watchdog, rc=1")`。
- 测试用 `os.system("sleep 60")` 制造长任务；Windows 无 `sleep` 命令。与阶段 6
  "5 项 os.popen POSIX 写法缺口"同族（测试可移植性而非解释器缺陷）。
- 修向：改平台化命令（Windows `timeout`/`ping -n`）或按平台 SKIP；#154 修复本体
  （池完成探测定时器）不受影响。

## (b) io/test_stdout_backpressure_pty_reader.al——macOS 定标守卫未做 Windows 面

- main + single-worker 轮 FAIL（两轮一致）。
- 守卫按 macOS pty 内核 outq 语义定标（stall 3×4MB、throttle 2×768KB@25ms、
  60KB/5s 地板）；Windows ConPTY 输出管道语义完全不同。stdout-park 家族历史上
  在 Windows SKIP（`6f75ca61`），2026-10-09 守卫迁入 tests/io 重定标时未随迁平台门。
- 修向：恢复 Windows SKIP 或按 ConPTY outq 上限重新定标（#162 缺陷本体为 macOS
  内核 pty 行为，Windows 无此面）。

## (c) coroutine/test_co_state_pins.al——stress 轮偶发

- W2 stress 轮 FAIL 一次（跨轮不一致：main/single PASS）；直接复跑
  `AL_CO_SCHED_STRESS=1` PASS。时序敏感 flake，无现场快照（harness 只记判行）。
- 修向：看护复跑确认频率；若复现，按 co_mn_debugging 流程带 stress 抓现场。

## 复现

```
ssh <windows-host>
cd /d <checkout>
output\bin\al.exe tests\watchdog\test_watchdog_pool_wait_kill.al   # 无 env：sleep 命令缺失路径
output\bin\al.exe tests\io\test_stdout_backpressure_pty_reader.al
```
