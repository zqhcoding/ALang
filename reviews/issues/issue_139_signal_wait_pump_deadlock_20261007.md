# 139 — [runtime/M:N 调度] signal.waitSignal 在无 UI 泵的 M:N 进程中死锁，且基础 watchdog 30 秒 stale-timer 检查未触发

- **分类**: VM 运行时（M:N 调度 × signal 模块事件循环 × watchdog 覆盖面）
- **风险**: **高**（必现死锁 + 看门狗对该形态沉默，进程只能外部强杀）
- **日期**: 2026-10-07
- **状态**: tofix（watchdog 失明已修复并实测闭环——quiescent blocking pump 检查命中本形态，
  30 秒 dump + abort；死锁本体（模块侧事件循环泵归属）仍未动，修复后进程从
  "无声挂死"变为"30 秒可观测 abort"，见文末验证记录）

## 现象（实测，Windows 11，修剪版最小负载）

`tests/gc/test_gc_slab_refill_churn.al`（修剪版：20 轮、`waitSignal("SIGWINCH", 1)`、100 文件 fixture）直跑必现卡死：

- `tmp/direct.log`：`START 21:33:54.48` 后无 `ENDTIME`/`EXITCODE`——进程未退出。
- 进程实测（tasklist /v + PowerShell）：al.exe 启动于 21:33:54，CPU 累计 **10.3 秒后不再增长**，状态 Unknown——所有线程 park，纯死锁（非活锁/非慢）。
- 正常预期：20 轮 × 1ms 信号停车 + fs 负载，应在 ~1 分钟内 PASS 退出。
- 观察窗 30 分钟以上仍存活，只能外部终止。

## 死锁链（静态定位，基于 modules/signal/signal_module.cc + sysmon.cc）

1. 测试形态：主协程在 `outW.recv()` 等第 6 个 worker 的回传；SignalWaiter 协程在
   `signal.waitSignal("SIGWINCH", 1)` 内 park。
2. `SigWaitSignal`（signal_module.cc:499-606）协程路径（`heapFrame != nullptr`）：
   `Hub().AddTimer(timeoutMs, OnWaitTimer, w)` 注册超时定时器后
   `api->CoroBlockWithCleanup2(...)` park，注释明确"回调与定时器都在 **VM thread** 事件循环上"。
3. 该进程无 UI 主循环：主协程 park 在 channel recv 上，executor 线程空转——
   **若没有任何线程泵 Hub 事件循环，1ms 超时定时器永不触发** → waitSignal 永不返回 →
   SignalWaiter 永不 `out.send` → 主协程永远 `outW.recv()` → 全进程死锁。
4. 注意：`timeoutMs` 单位是**毫秒**（:22 注释），此前会话中"5s/1s 停车"的推断有误，
   停车时长本身与死锁无关——任何正超时值都会踩同一条链。

## 第二缺陷：watchdog 沉默（本应 30 秒兜底）

sysmon.cc:260-267：基础 watchdog（默认开，`AL_VM_WATCHDOG=off` 才关）每 500ms 执行
`HasStaleTimer(vm_->eventLoop_, timeoutMs_, ...)`，命中即 `DumpAndAbort("stale timer ...")`，
默认阈值 30 秒（sysmon.h `WatchdogTimeoutSec`）。本死锁恰好是"定时器已注册、事件循环
无人泵、deadline 已过期"的标准 stale-timer 形态，**理应 30 秒内 dump + abort**，
实测 30+ 分钟无 `al_watchdog_dump.log`、无 abort。

首要嫌疑（待蓝军复验）：**sysmon 检查的是 `vm_->eventLoop_`（VM 主事件循环），
而 signal 模块 park 的是 `Hub()`（模块侧事件循环单例）——若两者不是同一实例，
watchdog 的 stale-timer 扫描查错了对象，对该死锁天然失明**。次要嫌疑：
M:N 模式下 `vm_->eventLoop_` 为 null 或未接线，检查被 `!= nullptr` 守卫跳过。

另注：full watchdog（heartbeat stall → preempt → DumpAndAbort，`AL_VM_WATCHDOG=on`）
默认关闭；本例即使开启也未必命中——所有协程 park 在 native 等待上，
`RunCoroUntilDone` 是否仍在迭代取决于实现。

## 影响

- 任何"无 UI 泵的 M:N 进程 + signal.waitSignal + channel 混用"形态必死，
  下游 FreeAccess/守护类脚本只要碰到即挂死。
- 看门狗对该形态失明，挂死进程只能人工发现并强杀——运维面完全不可观测。

## 根因方向（修复建议）

1. **事件循环泵归属**：M:N 模式必须有确定的泵（专用 pump 线程，或 executor
   空闲轮询时泵事件循环）；signal/timer 类 native park 不得依赖"恰好有人在泵"。
2. **watchdog 接线统一**：sysmon 的 stale-timer 扫描必须覆盖模块侧 `Hub()`
   的事件循环（或全局唯一事件循环注册表），消除"查错 loop"盲区。
3. 复验 `CoroBlockWithCleanup2` 唤醒路径：定时器回调触发后 CoroUnblock 的
   投递是否要求泵线程与调度器同线程。

## 复现

```powershell
# Windows, 仓库根目录；修剪版用例 + sidecar .env (AL_GC_THRESHOLD=1, AL_CO_SCHED_STRESS=on, AL_CO_MAXPROCS=4)
$env:AL_GC_THRESHOLD="1"; $env:AL_CO_SCHED_STRESS="on"; $env:AL_CO_MAXPROCS="4"
output\bin\al.exe tests\gc\test_gc_slab_refill_churn.al
# 预期（缺陷态）：~1 分钟内不退出；另开终端 tasklist /v | findstr al.exe
# 可见 CPU 时间冻结在 ~10s；30 秒后应出现 al_watchdog_dump.log（缺陷态：不出现）
```

最小化方向（供蓝军收敛）：Scanner/Reader/BytesReader/Churner/HandleChurner
五个 worker 全部可摘，只留 SignalWaiter + 主协程 `outW.recv()` 即应复现
（若成立，死锁与 GC 无关，纯 signal×channel 交叉 park）。

## 关联

- 用例 `tests/gc/test_gc_slab_refill_churn.al`（含 .env）保持未提交，作为本单复现载体；
  修复落地后经 `tests/run.ps1 --test gc/test_gc_slab_refill_churn.al -fresh` 验证入库。
- 同会话曾观察：SIGWINCH 合成信号（Windows resize hook）路径的单测此前通过，
  说明"信号到达"路径可用，断的是"纯超时路径 + 无人泵"组合。

## 修复验证记录（Windows 11 实测，2026-10-08）

**watchdog 失明修复（sysmon quiescent blocking pump 检查）已闭环**：

1. **直接复现命中**：worker 模式 env（AL_GC_THRESHOLD=1 + AL_CO_SCHED_STRESS=on +
   AL_CO_MAXPROCS=4）直跑复现载体，进程不再无声挂死——30 秒整点
   `al_watchdog_dump.log` 落盘，报告
   `No coroutine progress for 30 seconds (quiescent blocking pump)`，随后 abort
   （退出码 -1073740791 = 0xC0000409）。dump 关键帧与静态定位一致：
   VM 线程停在 WSAPoll/NtWaitForSingleObject，事件循环 **0 watcher、仅 1 个
   kick timer**（泵自馈定时器），SignalWaiter 协程 park 在 waitSignal 的
   os.sleep 定时器等待上、主协程 park 在 channel recv、各 worker 空闲——
   **模块侧（CoroCompletionHub/time 模块）的定时器确实不在 VM 事件循环上**，
   印证"泵归属分裂"根因。
2. **watchdog 专项测试 4/4**：`tests/watchdog/` 四例（custom_timeout=5s 命中、
   default_no_false_alarm 有界 sleep 不误报、hang_channel_deadlock 纯死锁命中、
   normal_completes 正常完成不误报）在 Worker Round 与 Single-Worker Round 均 PASS。
3. **三轮全套无新增误报**：Worker Round 1097/1101、Single-Worker Round 1082/1085、
   Stress Round 245/245。除本单复现载体按预期被 watchdog abort 外，无任何测试因
   watchdog 误杀（4 项失败中：mem_suite 为 ASan 既有 FAIL_LEAK 两条、
   ut/safepoint_pool 为 Windows 下 setenv 不可用的既有编译缺口（已补
   `_putenv_s` 移植封装）、其余两项为调度序敏感的既有用例缺陷，与本修复无关，
   另立追踪）。
4. **Stress Round 形态旁证**：AL_CO_SCHED_STRESS=on（100us 抢占风暴）下复现载体
   PASS（死锁形态不出现）——抢占迫使调度持续轮转，侧证该死锁依赖
   "executor 空闲、无人泵模块侧 Hub"的静止窗口；静止窗口正由新检查兜底。

**遗留（死锁本体）**：模块侧事件循环泵归属未改——无 UI 泵的 M:N 进程里
CoroCompletionHub 的定时器仍无人泵，waitSignal 超时路径依旧不会自醒；当前兜底是
watchdog 30 秒可观测 abort。彻底修复需统一事件循环泵归属（专用 pump 线程或
executor 空闲泵轮），单独立项。
