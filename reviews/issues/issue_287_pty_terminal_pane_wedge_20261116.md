# 287 — [pty/vm] 终端 pane 关闭序列楔死 VM：release 阻塞收尸 SysMon abort，ASan 暂存唤醒重放协程栈 BUS

## Category

pty 模块 teardown × VM 原生停车唤醒协议 / 内存安全

## Risk

高 —— 下游终端应用（freeaccess/aui）关 pane 即崩或挂死：release 构建协调者线程
永久停摆触发 SysMon 看门狗 abort；ASan 构建 `AddressSanitizer: BUS`（协程切换栈
FP 链断裂、栈展开为空）。触发序列接近确定性（ASan 单 tab 3/3，release 双 tab
~3/5 + 挂起变体）。去掉 pty 同序列完全稳定。

## Date

2026-11-16（发现 2026-11-15，红方修复 `68a33f5e` + `c7ba7cc9`，当日关单）

## Status

resolved（2026-11-16 蓝军复核关单；修复验收记录见 `tofix_issue_287_resolved.md`）

## 现象（实测）

同一触发序列（终端 pane 的 pty 泵协程停车期间关闭 pane）在两种构建下两种失败面：

1. **release**：SysMon `DumpAndAbort`（SIGABRT），watchdog dump 的 VM 线程栈
   11/11 份同一形态——`PtyClose → TerminateChild` 阻塞 `waitpid` 的 EINTR 重试环
   （反汇编钉定 TerminateChild+600）；child 收 SIGKILL 后在内核退出路径的 tty 写上
   不可中断，master 挂断被池上 in-flight poll/read 持有的 open file description
   推迟，阻塞收尸永等，SIGURG 升级只会 EINTR 重试同一调用。
2. **ASan**：`BUS on unknown address`，READ 高位野指针，栈展开为空——暂存
   (frame, ctx) 唤醒项跨越 `PtyAsyncContextFree` 存活，复用地址重放把已释放内存
   当 resumeContext。

## 复现测试用例

- 契约守卫（已落盘，随修复转绿）：`tests/pty/test_pty_close_inflight_read.al`
  （停车 readBytes 被 close 后有界唤醒、不投递无关 fd 数据、close 后 readBytes
  快速报错、热泵 × close × 收尸交错存活，6 断言）；
- 修复新增守卫：`tests/pty/test_pty_close_stuck_writer_bounded.al`（卡写子进程
  收尸有界）；
- 负控探针（套件不收集）：`tests/probe_stage.al`、`tests/probe_stage_b.al`、
  `tests/probe_wedge_w1..w4.al`——10 个纯 stdlib 变体修复后全有界
  （close 52ms–2.1s）；
- 完整 standalone 复现（stdlib 内复现楔死本身）10 变体均未触达，维持待办——
  应用上下文（aui shell fixture `NewShellFixture() → term.NewTab(true) →
  Spin(600) → CloseActive()`）已不在树中，实机复验待下游会话。

## SPEC 引用

SPEC §12.3.11 pty 模块（close/terminate 语义：close 返回后对象资源必须确定性
释放、停车中的 readBytes 必须有界返回）；§13 协程原生停车唤醒协议（staged wake
不得指向已释放的模块等待上下文）。

## 源码证据

- `modules/pty/pty_adapter.cc` `TerminateChild`：阻塞 `waitpid(childPid, &status, 0)`
  EINTR 重试环（反汇编 `TerminateChild+600` 与 11/11 份 watchdog dump 落点一致）；
  `PtyClose`/`PtyFinalize` 只取消写侧（`PtyCancelInFlightWrite`），读侧 ctx 无登记；
- `lang/c/vm/core/mn/scheduler.cc`：staged wake 注册表对模块 ctx 交付无新鲜度
  校验（与 socket 模块 issue_286 recvArmed 单次交付闸门不对称）；
- `FinishCoro` finish-unref trace 行在 `GcUnref` 释放帧之后读 `hf->logCoroId`
  （trace 门控 use-after-poison，独立小修随本批）。

## 修复（红方，2026-11-16）

1. `TerminateChild` 阻塞收尸改有界 WNOHANG 截止环（SIGKILL 后 3s）+ 收尸前
   `DrainMasterQuiet`（清空 slave 输出队列，解除退出路径卡写）；
2. 读侧 ctx 登记 `__readCtx`（对称 `__writeCtx`），close/kill/terminate 置取消位，
   池上 poll/read 分片检查取消位快速返回（`PtyPollCancellable` 50ms 切片）；
3. `PtyAsyncContextFree` 统一先 `CancelStagedNativeWake`（http 协议对齐）；
4. VM 侧双保险：`CoroBlockWithCleanup(2)/CoroBlock` 安装模块等待槽时吊销
   `earlyWakes_` 中 ctx 不匹配的陈旧模块暂存项（`RevokeStaleModuleWakes`，内部
   null-ctx 暂存保留）；
5. finish-unref trace 行改在 unref 前取值。

## 验证（蓝军复核）

- 聚焦套件 `--only pty,coroutine,socket` 四模式轮全绿；契约守卫
  `test_pty_close_inflight_read.al` 6/6、`test_pty_close_stuck_writer_bounded.al`
  PASS（本机 ASan 构建复跑 rc=0）；
- http 类因 ASan 预载未穿透 runner 的环境性 abort 经直跑 8/8 代表用例复核无回归；
- signal/time/os/fs 模块 park 用户直跑抽查 PASS。
