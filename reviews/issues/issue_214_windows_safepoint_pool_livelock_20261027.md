# 214: [vm/UT/Windows] ut/safepoint_pool 在 Windows 主机 livelock：GC safepoint 永不达成，sysmon preempt 广播无效

- 类别：C++ UT / M:N 调度（safepoint 池）/ 平台（Windows）
- 风险：高。UT 层出现确定性 livelock（所有线程都在运行但没有进展）：967s 无进展后被人工终止。同一个 UT 在 Linux/macOS 上秒级通过；Windows 全量验证被这一个 UT 无限阻塞。
- 日期：2026-10-27
- 状态: resolved。2026-11-03 审计方验收通过并记录：per-executor 原子标志抢占通道，以及 livelock 的证据链。状态行 2026-11-16 审计对齐。

## 观测行为（实测，Windows 实机，i7-1260P，HEAD bece1a11 + 审计方可移植补丁，Release build.ps1 rc=0）

`tests/run.ps1` 全量三模式矩阵 UT 段：

```
Building safepoint_pool ...
（967s 无裁决——进程存活、单核满转 CPU 908s+）
sysmon.cc:741 SysmonPoll 重复告警：
  GC safepoint unreached for 28420 ms -> preempt broadcast
  GC safepoint unreached for 29432 ms -> preempt broadcast
（审计方 taskkill /PID 10660 外科终止；矩阵记 FAIL 续跑）
```

- 最慢用例：`967s ut/safepoint_pool`。第二名 mem_suite 1056s，那是完整套件的正常时长。
- 同一个 UT 在 Linux（9800X3D）单轮验证 PASS，只需几秒；macOS 验证同样 PASS。
- 矩阵内没有单个 UT 的超时保底（run.ps1 的 UT 段未设 per-UT 预算）。一个 UT 进入
  livelock 就会阻塞整个验证流水线，16 分钟以上才被发现。

## 根因方向

UT 构造的多线程 safepoint 压测形态，在 Windows 的调度与原子操作可见性组合下，可能有
线程一直停留在原生代码段，或者屏障计数出现错配。sysmon 的 preempt 广播（POSIX 下用
SIGURG，Windows 没有对应的抢占通道？）对这样的线程不起作用。这与 #198（POSIX 侧原生
等待点包装批次）属于同一范围，怀疑方向是 Windows 的抢占通道缺口：`5924e064`/`1f625c78`
的阻塞站点包装清单和 `7127d04b` 的 suspend 捕获都以 POSIX 为主路径，Windows 侧的
preempt 是否有等效实现，需要开发方逐项盘点。

## 连带流程缺陷

- run.ps1 的 UT 段缺少 per-UT 超时（run.sh 有 `ut_timeout=10/60`）：Windows
  验证可以被单个 UT 无限期阻塞。修复方向是套用 run.sh 的预算语义。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后：
powershell -File tests\run.ps1 -single -only gc -withSuites
# 间歇型：全量矩阵后段高负载下命中（2026-10-27 实测 1 次）；聚焦轮可干净通过
# 观察标志：alang_ut_safepoint_pool 进程 CPU 持续增长 + sysmon "safepoint unreached" 告警连发
```

## 附：checkpoint 污染说明

审计方单独终止挂死的 UT 之后，run.ps1 把 FAIL 写入 `tests/.run_state`。后续聚焦运行
如果没有加 `-fresh`，这条陈旧判定会被并入 Final Summary，于是实际运行 6s 就 PASS 的
测试出现在失败清单里。run.ps1 跨运行合并 checkpoint 的方式需要重新审视。候选修法
有两个：聚焦运行时默认重新验证非 PASS 项，或者最终统计只采信本次运行内的判定结果。
