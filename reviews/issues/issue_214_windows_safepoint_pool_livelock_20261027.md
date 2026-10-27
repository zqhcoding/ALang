# 214 — [vm/UT/Windows] ut/safepoint_pool 在 Windows 主机 livelock：GC safepoint 永不达成，sysmon preempt 广播无效

- **类别**：C++ UT / M:N 调度（safepoint 池）/ 平台（Windows）
- **风险**：**高**（UT 层确定性 livelock——967s 无进展被人工终止；同 UT 在 Linux/macOS 秒级过；Windows 全量门禁被单 UT 无限阻塞）
- **日期**：2026-10-27
- **状态**：open（蓝军 w2 全量矩阵发现；**间歇型**——2026-10-27 后续聚焦复验（-single -only gc -withSuites）同 UT 6s PASS，livelock 与负载/时序相关：131 分钟全量矩阵（后段高负载）命中 1 次，聚焦轮未现。风险不变：命中即 16 分钟+ 门禁阻塞且无 per-UT 超时兜底）

## 观测行为（实测，w2 i7-1260P，HEAD bece1a11 + 蓝军可移植补丁，Release build.ps1 rc=0）

`tests/run.ps1` 全量三模式矩阵 UT 段：

```
Building safepoint_pool ...
（967s 无裁决——进程存活、单核满转 CPU 908s+）
sysmon.cc:741 SysmonPoll 重复告警：
  GC safepoint unreached for 28420 ms -> preempt broadcast
  GC safepoint unreached for 29432 ms -> preempt broadcast
（蓝军 taskkill /PID 10660 外科终止；矩阵记 FAIL 续跑）
```

- 慢例榜：`967s ut/safepoint_pool`（第二名 mem_suite 1056s 为正常全家桶时长）。
- 同 UT Linux（9800X3D）单轮门禁 PASS（秒级）；macOS 门禁 PASS。
- 矩阵内无 UT 级超时兜底（run.ps1 UT 段未设 per-UT 预算）——单 UT livelock
  阻塞整个门禁流水线 16 分钟以上才被发现。

## 根因方向

UT 构造的多线程 safepoint 压测形态在 Windows 调度/原子可见性组合下，某线程
永驻原生段或屏障计数错配：sysmon 的 preempt 广播（SIGURG 在 POSIX /
Windows 无对应抢占通道？）对该线程结构性无效——与 #198（POSIX 侧原生等待点
包装批次）同域的 **Windows 抢占通道缺口**嫌疑：`5924e064`/`1f625c78` 的
阻塞站点包装清单与 `7127d04b` 的 suspend 捕获均以 POSIX 为主路径，Windows
侧 preempt 是否有等效实现需红方盘点。

## 连带流程缺陷

- **run.ps1 UT 段缺 per-UT 超时**（run.sh 有 `ut_timeout=10/60`）：Windows
  门禁可被单 UT 无限期阻塞。修复方向：对齐 run.sh 的预算语义。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后：
powershell -File tests\run.ps1 -single -only gc -withSuites
# 间歇型：全量矩阵后段高负载下命中（2026-10-27 实测 1 次）；聚焦轮可干净通过
# 观察标志：alang_ut_safepoint_pool 进程 CPU 持续增长 + sysmon "safepoint unreached" 告警连发
```

## 附：checkpoint 污染注记

蓝军外科终止挂死 UT 后，run.ps1 将 FAIL 写入 `tests/.run_state`；后续聚焦跑
未加 `-fresh` 时该陈旧判定被并入 Final Summary（实际运行 6s PASS 的测试在
失败清单中出现）——**run.ps1 的跨运行 checkpoint 合并语义需审视**（候选修法：
聚焦跑默认重验非 PASS 项、或 final tally 只采信本次运行内的 verdict）。
