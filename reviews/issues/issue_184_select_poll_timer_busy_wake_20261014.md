# 184 — [vm/coroutine] channelSelect 轮询式 park 使闲置协程以 ~200 次/秒空转（select rendezvous 未实现）

- **问题编号**: 184
- **问题分类**: VM 通道核心 × 协程调度（select park 轮询自旋）
- **风险等级**: 低（实测修正：5ms 轮询唤醒发生在 select 内部（重 park，不返回 ALang 层），ALang 层可观测的返回速率为 deadline 节奏；其成本为内部重扫的 CPU 开销，独立场景实测占比小。曾被误判为下游 TUI 空闲 CPU 100% 满载的根因。该满载实际是三层因素叠加：#182 修复前的帧重建、测量窗口混入下游事件洪水场景、ASan 构建争用。见"修正记录"）
- **日期**: 2026-10-14
- **状态**: resolved-downgraded（2026-10-14 实测修正：最小复现（`tests/coroutine/test_co_channel_select_poll_cadence.al`）实测 tick 速率为 deadline 节奏（20/s），轮询唤醒为 intrinsic 内部行为；下游 TUI 最终空闲 CPU 实测 ~1.6%（帧跳过 + rendezvous park 落地后），轮询的内部重扫成本包含其中、可接受。保留单据作为 select rendezvous（"Direct rendezvous participation ... not implemented yet"）的设计债记录与测量方法论（事件普查 + 分窗 CPU-time）的参考）
- **发现路径**: 下游 TUI 图片预览冻结修复（#182）后的空闲 CPU 复测：帧构建跳过已生效（插桩 203 skip vs 2 build）、主协程改 rendezvous recv park 后仍 ~100% CPU；渲染循环计数 2032 次 / 8.5s ≈ 240/s ≈ `kSelectPollMs = 5` 的轮询节奏

## 现象（实测证据）

1. 下游 TUI 空闲态（图片预览显示、无输入）：进程 CPU ~100%（`ps -M` 主线程 R 态 99.3%）。
2. 渲染循环（`_RenderFrame` → `BuildFrame` 空闲跳过）仍以 ~240 次/秒被调用。每次唤醒对应一次完整 RunOnce（定时器清扫 + 总线扫描 + 脏标记查询 + 重新 park）。
3. 唤醒源：ATUI TimerLoop 以 `channelSelect([wakeCh], 50ms)` park。它自身也被 select 的 5ms 轮询 timer 每 ~5ms 唤醒一次，且每次唤醒都无条件 post 一个 timer-tick（设计如此：每次醒来都可能需要清扫定时器）。大量 tick 事件灌入总线，主循环因此以 tick 速率空转。
4. `channel.cc` 自述（park 路径注释）："Direct rendezvous participation (a parked select completing a parked sender directly) is not implemented yet - the scan consumes buffered values and parked senders, which covers producer/consumer flows."。也就是说，轮询 timer 是 rendezvous 尚未实现时的替代手段。

## 根因

`IntrinsicChannelSelect` 的 park 路径在无 case 就绪时注册 5ms 轮询 timer（`kSelectPollMs`）并 `CoroBlock`：park 的协程不注册进任何通道的 waiter 列表，sender/close 无法直接唤醒它，只能靠轮询重扫发现状态变化。单路 recv/send 的 park 走 `recvWaiters`/`sendWaiters` 注册 + 完成唤醒（rendezvous，已测试的核心路径），而 select 恰好绕开了这套机制。

## 影响（修正后）

- 轮询唤醒发生在 select intrinsic 内部（唤醒、重扫、再 park，不返回 ALang 层），ALang 层可观测的返回速率为 deadline 节奏。最小复现实测 20 ticks/s（50ms deadline）。
- 内部重扫的 CPU 成本与 park 的 select 数量、扫描复杂度成正比；下游 TUI 最终形态实测空闲 CPU ~1.6%（含此成本），可接受。
- 正确性无损害。设计债：select rendezvous（注册进 case 通道 waiter 列表 + 完成握手唤醒）可消除内部轮询并使无 deadline 的 select 精确睡眠。

## 修正记录

初版单据误判本缺陷为下游 TUI 空闲 CPU 100% 满载的根因（即"240/s 的 tick 灌满总线"）。逐层排查后修正：
1. 240/s 的"渲染循环"实为下游测量脚本窗口内混入的事件洪水场景（2000 个 motion 事件）正在被消化。剔除洪水事件后，真实的空闲事件率 ≈ 51/s，空帧 ≈ 16/s。
2. tick 速率实测为 deadline 节奏（20/s），不是 5ms 轮询节奏。轮询唤醒在 intrinsic 内部重 park，不产生 ALang 层返回。
3. ASan 构建与并发会话的构建树争用进一步污染了 CPU-time 测量。
最终空闲 CPU 实测 ~1.6%（帧跳过 + rendezvous park 落地后，release 构建、安静窗口）。

## 根因方向（修复设计）

select park 时把协程注册进每个 case 通道的 waiter 机制（recv case 注册到 `recvWaiters`、send case 注册到 `sendWaiters`，条目携带 select 握手指针）。sender/receiver/close 沿用既有完成路径，但按握手路由：先检查 dead，再记录 case 序号与值，最后调用 `CoroUnblock`。唤醒后的 select 先消费自身条目的完成，再回退到重扫（容忍虚假唤醒）。deadline timer 保留，作为超时的保底手段；清理路径从所有注册通道摘除条目。无 deadline 的 select 因此不再需要轮询 timer。

## 复现命令

```
bash tests/run.sh --test coroutine/test_co_channel_select_rendezvous_resume.al
# 修复前：select park 协程在安静窗口内以 ~5ms 节奏被轮询唤醒（重扫计数 ~40/200ms）
# 修复后：零轮询唤醒，仅 sender 投递唤醒一次（绿）
```
