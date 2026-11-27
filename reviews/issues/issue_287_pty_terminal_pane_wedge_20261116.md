# 287: [pty/vm] 终端 pane 的关闭序列把 VM 卡死（wedge）：release 构建阻塞在等待子进程退出上，触发 SysMon abort；ASan 构建重放协程栈时报 BUS

## Category

pty 模块 teardown 与 VM 原生停车唤醒协议 / 内存安全

## Risk

高。下游终端应用（freeaccess/aui）关闭 pane 就会崩溃或挂死：release 构建的协调者线程
永久停摆，SysMon 看门狗 abort；ASan 构建报 `AddressSanitizer: BUS`（协程切换栈的
FP 链断裂，栈展开结果为空）。触发序列接近确定性：ASan 单 tab 3/3，release 双 tab
约 3/5，另有挂起变体。把 pty 从同一序列里去掉就完全稳定。

## Date

2026-11-16（发现于 2026-11-15，开发方修复 `68a33f5e` + `c7ba7cc9`，当天关单）

## Status

resolved（2026-11-16 审计方复核后关单；修复验收记录见 `tofix_issue_287_resolved.md`）

## 现象（实测）

同一个触发序列（终端 pane 的 pty 泵协程处于停车期间关闭 pane），在两种构建下表现为两种故障：

1. release：SysMon 走 `DumpAndAbort`（SIGABRT）。watchdog dump 里 11/11 份的 VM 线程栈
   形态相同——`PtyClose → TerminateChild` 阻塞在 `waitpid` 的 EINTR 重试环上
   （用反汇编确认落在 TerminateChild+600）。child 收到 SIGKILL 之后，在内核的退出路径上写
   tty 处于不可中断状态；master 挂断要等池上仍在执行的 poll/read 释放它持有的 open file
   description，于是等待子进程退出这一步一直不返回，SIGURG 升级后也只是对同一个调用做
   EINTR 重试。
2. ASan：报 `BUS on unknown address`，READ 用的是高位野指针，栈展开为空——暂存
   (frame, ctx) 的唤醒项在 `PtyAsyncContextFree` 之后仍然留在表里，地址被复用之后重放
   把已释放的内存当成 resumeContext。

## 复现测试用例

- 契约守卫（已提交进仓库，随修复一起转为通过）：`tests/pty/test_pty_close_inflight_read.al`
  （停车的 readBytes 在 close 之后有界唤醒、不会投递无关 fd 的数据、close 后 readBytes
  快速报错、泵读数据、close 与等待子进程退出三者交错时存活，共 6 条断言）；
- 修复新增的守卫：`tests/pty/test_pty_close_stuck_writer_bounded.al`（子进程卡在写时
  等待其退出也有界）；
- 负控探针（不被套件收集）：`tests/probe_stage.al`、`tests/probe_stage_b.al`、
  `tests/probe_wedge_w1..w4.al`——10 个只用 stdlib 的变体在修复后全部有界
  （close 耗时 52ms–2.1s）；
- 完整的 standalone 复现（在 stdlib 内复现卡死本身）10 个变体都没有做到，这一项仍然是待办。
  应用上下文的 fixture（aui shell 里的 `NewShellFixture() → term.NewTab(true) →
  Spin(600) → CloseActive()`）已经不在本仓库中，实机复验要等下游会话。

## SPEC 引用

SPEC §12.3.11 pty 模块（close/terminate 语义：close 返回后对象资源必须确定性
释放、停车中的 readBytes 必须有界返回）；§13 协程原生停车唤醒协议（staged wake
不得指向已释放的模块等待上下文）。

## 源码证据

- `modules/pty/pty_adapter.cc` 的 `TerminateChild`：阻塞在 `waitpid(childPid, &status, 0)`
  的 EINTR 重试环上（反汇编得到的 `TerminateChild+600` 与 11/11 份 watchdog dump 的落点一致）；
  `PtyClose`/`PtyFinalize` 只取消写侧（`PtyCancelInFlightWrite`），读侧 ctx 没有登记；
- `lang/c/vm/core/mn/scheduler.cc`：staged wake 注册表在交付模块 ctx 时不校验新鲜度
  （与 socket 模块 issue_286 的 recvArmed 单次交付闸门不对称）；
- `FinishCoro` 的 finish-unref trace 输出行在 `GcUnref` 释放帧之后才读 `hf->logCoroId`
  （trace 门控下的 use-after-poison，作为独立的小修随本批一起改）。

## 修复（开发方，2026-11-16）

1. `TerminateChild` 里等待子进程退出的阻塞调用改为有界的 WNOHANG 截止环（SIGKILL 后 3s），
   并在等待之前先 `DrainMasterQuiet`（清空 slave 的输出队列，让退出路径不再卡在写上）；
2. 读侧 ctx 登记为 `__readCtx`（与 `__writeCtx` 对称），close/kill/terminate 置取消位，
   池上的 poll/read 按分片检查取消位并快速返回（`PtyPollCancellable` 的 50ms 切片）；
3. `PtyAsyncContextFree` 统一先调用 `CancelStagedNativeWake`（与 http 协议一致）；
4. VM 侧再加一道保护：`CoroBlockWithCleanup(2)/CoroBlock` 安装模块等待槽时，吊销
   `earlyWakes_` 里 ctx 不匹配的陈旧模块暂存项（`RevokeStaleModuleWakes`，内部
   null-ctx 暂存项保留）；
5. finish-unref 的 trace 输出行改成在 unref 之前取好值。

## 验证（审计方复核）

- 聚焦套件 `--only pty,coroutine,socket` 四种模式的轮次全部通过；契约守卫
  `test_pty_close_inflight_read.al` 6/6、`test_pty_close_stuck_writer_bounded.al`
  PASS（本机 ASan 构建复跑 rc=0）；
- http 类用例因为 ASan 预载库没有穿透 runner 而出现环境性 abort，直接运行 8/8 个代表用例
  复核后确认没有回归；
- signal/time/os/fs 模块中 park 的使用者直跑抽查 PASS。
