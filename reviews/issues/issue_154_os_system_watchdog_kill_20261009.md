# Issue #154 — [runtime/watchdog/高] `os.system("sleep 60")` 阻塞超 30s 触发 watchdog 误杀（线程池等待形态无豁免）

- **分类**: 运行时（watchdog quiescent-pump 检测 × BlockingWorkQueue 等待形态盲区）
- **风险**: **高**（合法程序被 SIGABRT：任何运行 >AL_VM_WATCHDOG_TIMEOUT 秒子进程的
  `os.system/os.sleep`（协程上下文）都会杀死父 VM；对比同语义 `time.sleep(35)` 存活——
  同一语义两种结局，且 SPEC §12.3.9/§12.3.10 无此限制的记载）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（watchdog 守卫 .env 固定 2s 超时 ×2 轮绿 + SPEC §24.3.1 同步）；原记录 2026-10-09 方向 (a)：池在飞任务的完成探测定时器）

## 修复记录

采用根因方向 (a)（事件环可观测的武装源），实现于 `CoroCompletionHub`（modules/common/coro_completion.cc）：

- `NotePoolWorkSubmitted`/`NotePoolWorkFinished` 由 `BlockingWorkQueue::Submit`（入队成功路径）与 `WorkerLoop`（任务完全排干后）配对调用，统一覆盖 fs/os/pty/time/http 全部池用户；`modules/http/http_hv.cc` 的池入口补上此前缺失的 hub `Initialize`（探测仅在事件环模式下武装）。
- 池中有在飞任务期间，hub 在事件环上维持一个 500ms 自续期一次性探测定时器（`ArmPoolProbeLocked`/`PoolProbeFired`）：泵入口 `HasWatchers` 因此为真 → `PumpEntry` 非静默；每次触发停止阻塞泵促使调度器重评估。最后一个任务完成后探测链自然停止续期（无 DelTimer、无拆除竞态）；`IsVmShuttingDown` 拆除闩保护拆除期。
- 语义判别保持：无池任务的应用层死锁（通道死锁守卫）仍静默 abort；`time.sleep` 定时器形态不受影响。

验证：`tests/watchdog/test_watchdog_pool_wait_kill` 由 RED 转 GREEN（`--only watchdog` 6/6，双轮）；`--only coroutine,os,fs,http,pty,time` 258×2 + 压力轮 204 全绿。SPEC §24.3.1 已补记完成探测契约与守卫测试名。

## 现象

协程上下文中 `os.system`（或 `os.sleep`）park 后，若后台线程上的子进程运行超过
watchdog 超时（默认 30s），父 VM 被 quiescent-pump 检测 dump+abort（rc=134）：

| 用例 | 事件环武装 | 实测（30s 超时） |
|---|---|---|
| `time.sleep(35)` | 唤醒 timer 已装 | ✓ rc=0 存活 |
| `os.sleep(35)`（co 上下文） | 无（线程池完成后再投递） | **SIGABRT rc=134** |
| `os.system("sleep 60")`（co 上下文） | 无（同上） | **SIGABRT rc=134**（30s 处杀，子进程本应 60s 完成并唤醒） |
| `AL_VM_WATCHDOG_TIMEOUT=120` 下 `os.system("sleep 60")` | 无 | ✓ rc=0（确认超时参数与形态直接因果） |

本单最初由变异 fuzzer 宿主脚本撞上（fuzzer 以 `os.system` 逐个运行变异子进程，
watchdog 诊断显示主协程 `blocked in native module`、worker 5 phase -1 在执行子进程、
事件环仅剩 25ms kick timer），最小化后不依赖 fuzzer。

## 复现测试用例

`tests/watchdog/test_watchdog_pool_wait_kill.al`（已入库，RED 守卫：`.env` 固定
`AL_VM_WATCHDOG_TIMEOUT=2`、子进程 `sleep 3` 超限；`.expected` 固定「两段全部完成
rc=0」；当前 rc=134 abort，`--only watchdog` 下 FAIL 记账；对照段 `time.sleep(3)`
存活证明形态判别而非负载）。守卫与既有 5 个 watchdog 测试同跑全绿/红分明。

## 复现

```bash
cat > /tmp/os_block_repro.al <<'EOF'
import os
print("start")
rc = os.system("sleep 60")
print(%"rc={rc}")
EOF
output/bin/al /tmp/os_block_repro.al
# start 后 ~30s: quiescent blocking pump abort rc=134
# 对照 1: 同文件 AL_VM_WATCHDOG_TIMEOUT=120 → rc=0
# 对照 2: import time + time.sleep(35) → rc=0 存活
# 对照 3: import os + os.sleep(35) → rc=134 abort
```

watchdog dump 关键行（决定性证据，完整 dump 不入仓库）：

```
Reason: quiescent blocking pump: no coroutine progress for 30s and nothing armed on the event loop
Coroutine #0: State: WAITING  coroNativeContext: 0x... (blocked in native module)
  Call stack: [0] os_block_repro.al line=3
-- worker 5: phase -1 (other)          ← 正在跑 sleep 60 的后台线程
=== Event Loop State ===
  Watchers: 0  Timers: 1 (25ms kick timer)  Posted callbacks pending: 0
```

## 根因方向

`OsSystem`/`OsSleep` 协程路径（modules/os/os_adapter.cc:227-262/915-932）经
`BlockingWorkQueue::Submit` + `CoroBlockWithCleanup` park——完成回调由后台线程通过
`PostCompletion` **事后**投递，park 期间事件环上无任何武装（对比 `time.sleep` 在 park
前武装唤醒 timer，sysmon.cc:228-233 因此不视为 quiescent）。quiescent-pump 检测
（lang/c/vm/sysmon.cc:311-332）的判定签名是「泵入口无可武装唤醒 + 协程零进度」，
恰好命中线程池等待形态；但该等待**有外部驱动**（后台线程终将投递完成），不是它设计
针对的「丢失的一次性唤醒/应用层死锁」类。fs 异步读（fs_adapter.cc:1213 等 4 处）、
`os.popen/popenBytes`（os_adapter.cc:444/586）同形态——只要底层操作（大文件读、慢子进程）
超过 30s，宿主必被误杀。

## 期望（任一方向 + SPEC 决策）

(a) park 前武装一个有界「完成探测」timer（如 500ms 周期检查 BlockingWorkQueue 完成位），
使泵入口非 quiescent；(b) quiescent 判定加入「有后台 BlockingWorkQueue in-flight 任务」
豁免（需暴露队列深度给 sysmon）；(c) SPEC §12.3.9/§24.3.1 明文记载该限制并给
env 逃生口（当前 AL_VM_WATCHDOG=off 可绕过但关闭全部三类检测，粒度过粗）。
长期看线程池完成应以事件环可观测的武装源存在，否则所有 BlockingWorkQueue 用户
（fs/os/pty/http）与 watchdog 的契约都靠「操作 < 30s」的偶然性维系。

## 下游影响

脚本/宿主调用 shell 命令（构建、压缩、批处理普遍 >30s）在协程中一律 30s 被杀；
变异 fuzzer 等批处理驱动不可用；用户无从得知限制存在（SPEC 无记载，abort 消息
面向「卡死」措辞，实为合法等待）。
