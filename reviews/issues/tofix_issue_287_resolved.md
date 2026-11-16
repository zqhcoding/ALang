# tofix_issue_287 — 终端 pane 关闭序列楔死 VM（SysMon abort / 协程栈 BUS）

- **状态**: **resolved（2026-11-16）**。两个失败面均已定位并修复：
  1. **release 楔死面（决定性证据）**：watchdog dump 的 VM 线程栈全部落点
     `PtyClose → TerminateChild` 的**阻塞 waitpid EINTR 重试环**（反汇编钉定
     TerminateChild+600），11/11 份 dump 同一形态——child 收 SIGKILL 后在内核
     退出路径的 tty 写上不可中断，而 master 的挂断被 pool 上 in-flight 的
     poll/read 持有的 open file description 推迟，阻塞收尸永等；SIGURG 升级
     只会 EINTR 重试同一调用，协调者心跳永久停摆 → SysMon abort。
  2. **ASan BUS 面**：暂存 (frame, ctx) 唤醒项跨越 `PtyAsyncContextFree`
     存活，复用地址重放把已释放内存当 resumeContext。
- **修复提交**: `68a33f5e` fix(pty): bound teardown reap, cancel pool reads,
  drop staged wakes on free；`c7ba7cc9` fix(vm): revoke stale staged wakes at
  park install
- **修复内容**：
  1. `TerminateChild` 阻塞收尸改为有界 WNOHANG 截止环（SIGKILL 后 3s）+ 收尸
     前 `DrainMasterQuiet`（清空 slave 输出队列，解除退出路径卡写）——楔死面
     在结构上不可能存活；
  2. 读侧 ctx 登记 `__readCtx`（对称 `__writeCtx`），close/kill/terminate 置
     取消位，池上 poll/read 分片检查取消位快速返回——及时释放 fd description，
     挂断不再被推迟；
  3. `PtyAsyncContextFree` 统一先 `CancelStagedNativeWake`（http 协议对齐）；
  4. VM 侧双保险：`CoroBlockWithCleanup(2)/CoroBlock` 安装模块等待槽时吊销
     `earlyWakes_` 中 ctx 不匹配的陈旧模块暂存项（`RevokeStaleModuleWakes`，
     内部 null-ctx 暂存保留）；
  5. finish-unref trace 行改在 unref 前取值（trace 门控的自由后读，ASan
     use-after-poison，独立小修随本批）。
- **验证**：聚焦套件 `--only pty,coroutine,socket` 四轮（默认/单 worker/强制
  并行/压力）全绿；http 类套件内因 ASan 预载未穿透 runner 而环境性 abort，
  直跑（正确 runtime 预载）8/8 代表用例 PASS 复核无回归；契约测试
  `test_pty_close_inflight_read.al` 6/6 绿；新守卫
  `test_pty_close_stuck_writer_bounded.al` PASS；standalone 负控探针
  probe_stage/probe_stage_b/probe_wedge_w1-w4 全有界（close 52ms–2.1s）；
  signal/time/os/fs 模块 park 用户直跑抽查 PASS。应用上下文 fixture 已不在
  树中，ASan 双 tab 序列的实机复验待实机。
- **日期**: 2026-11-16
- **环境**: macOS build host，arm64；release 与 ASan 两种构建均复现（ASan 更易触发）

## 现象

同一触发序列（终端 pane 的 pty 泵协程停车期间关闭 pane）在两种构建下表现为两种失败模式：

1. **release 构建**：进程 SIGABRT。VM 自有崩溃 handler 落 dump，abort 栈指向
   `lang::vm::SysMon::DumpAndAbort` ← `SysMon::SysmonLoop`——**SysMon 看门狗线程判定异常主动
   abort**。dump 中同期 GC 全为 drain 空 round（freed=0、slab 无 bust、recent frees 空），
   `vm frame: (none - thread has not run a coroutine slice)`（崩溃时 SysMon 所见主线程未在
   协程切片内）。另一变体主协程停在 `ansi_lexer` Feed 字节循环（`code type=4 idx=399 pc=79`）
   且伴随 `slab trap: 0 page(s) currently mprotect-read-only`。另有挂起变体（进程不退，
   外部 timeout 击杀）。
2. **ASan 构建**：`AddressSanitizer: BUS on unknown address`，**READ 一个高位野指针**，
   栈展开为空（协程切换栈上 FP 链断裂，无法回溯）。触发率接近确定（见触发序列）。

## 触发序列（应用上下文，aui 仓 shell fixture）

```
# fixture：真 BuildApp 装配 over TerminalBackend double，RunOnce 步进帧循环
f.cfg.termShell = "/bin/sh"
term.NewTab(true)        # 建 pane 并聚焦 → EnsureSpawn → pty.spawn(["/bin/sh"]) → app.Go(PumpLoop)
f.Spin(600)              # 主循环连续 RunOnce（帧渲染 + 事件泵）≈60 帧，泵协程反复 park/unpark
term.CloseActive()       # p.Close()：pty.close() + app.Go(wait() 收尸) → RemoveChild(widget) → SyncAll
```

- ASan 构建：单 tab 即崩，3/3。
- release 构建：需双 tab（`NewTab(true)` ×2）+ `Step(-1)` 切离活 pane + `CloseActive()` ×2，
  约 3/5 崩 + 挂起变体；单 tab + close 在 release 下 5/5 干净。
- **去掉 pty（`NewTab(false)` 不 spawn）同一序列完全稳定**——pty 是必要条件。

## 诊断证据（摘录，路径已脱敏）

release（双 tab 序列）：

```
[CRASH] ========== TERMINATE ==========
[CRASH] why: SIGABRT
[CRASH] thread: 0x16bb57000
[CRASH] vm frame: (none - thread has not run a coroutine slice)
[CRASH] slab trap: 0 page(s) currently mprotect-read-only
[CRASH] gc rounds: seq=1..4 kind=drain freed=0 rc0=0 rc>0=0 graced=0 kept=0 ambig=0
[ABORT] --- backtrace (10 frames) ---
5   al  _ZN4lang2vm6SysMon12DumpAndAbortEPKcyyy + 644
6   al  _ZN4lang2vm6SysMon10SysmonLoopEv + 10660
```

早期一次 release dump 的另一变体：

```
[CRASH] gc rounds: (none collected yet)
[CRASH] slab trap: 0 page(s) currently mprotect-read-only
[CRASH] vm frame: coro=1 hf=0x105780010 state=2 fn=<repo>/aui/aui/event/ansi_lexer.al
        (code type=4 idx=399 pc=79) stack=5/32
```

ASan（单 tab 序列，`verify_interceptors=0` 预载 runtime）：

```
==pid==ERROR: AddressSanitizer: BUS on unknown address (pc ... bp ... sp ... T-1)
==pid==The signal is caused by a READ memory access.
==pid==Hint: this fault was caused by a dereference of a high value address ...
    <empty stack>
SUMMARY: AddressSanitizer: BUS
```

## 已排除的 standalone 面（10 个纯 stdlib 变体，全部干净）

1. 单 pty：停车 readBytes(50) 循环 + 主协程 close —— 读端以 OSError 干净退出
2. 双 pty 双停车读取 + 顺序 close —— 干净
3. PumpLoop 形态（readBytes → poll → wait 尾排）+ close —— poll fault / 正常 reap，干净
4. 3 + 主协程重分配压力（3k 次字符串 churn）—— 干净
5. 3 + channel 投递 + 主循环 tryRecv 泵 —— 干净
6. 3 + **并发 wait() 收尸协程**（FA Close 的三面竞争形状）—— 干净
7. 泵协程自身停车间隙做重分配（Feed 工作负载形状）+ 主协程帧渲染 churn —— 干净
8. 流式数据中途 close，12 轮 spawn/close 循环 —— 干净
9. 完整 teardown 交错（close → EIO 唤醒 → 出口投递 → 主协程 placeholder churn ∥ wait() 收尸）—— 干净
10. 主循环以 **channelSelect+deadline** 停车（RunOnce 等待原语）替代 sleep，泵协程热轮询 + close —— 干净

另：`close` 后 fd 复用窗口经分析不可达——`PtyClose` 先 `TerminateChild`，子进程死亡使 master
立即 EIO 可读，唤醒先于任何 reopen；wrong-fd 交付在实测中未出现。

## 代码层嫌疑面（pty 模块，pty_adapter.cc）

1. **`PtyClose`/`PtyFinalize` 不取消 in-flight read**：只调用 `PtyCancelInFlightWrite`
   （读 `__writeCtx` 置取消位）；readBytes 的 `PtyAsyncContext`（持有 `masterFd` 裸整数、
   `langCoro`、`langApi`）在 close 后继续在 worker 线程上对已关闭/复用编号的 fd 执行
   poll+read。与 socket 模块 issue_100 修复（recvArmed 单次交付闸门）不对称。
2. **停车协程跨 close 的 resume 面**：`CoroBlockWithCleanup(ctx)` 停车 → worker onComplete
   `CoroUnblock(api2, pc->langCoro, pc)`。应用上下文中 close 的同时主协程在 tearing down
   widget 树（RemoveChild + 全量 SyncAll 重分配）；ASan 的空栈 BUS 与 SysMon abort 都指向
   Unblock/resume 路径上的协程栈或 ctx 生命周期竞争，而非 fd 混淆。
3. 崩溃时主协程位于 `ansi_lexer` Feed（跨协程投递的 bytes 消费方）与 `SysMon` watchdog
   abort，两象限一致指向 GC/协程栈扫描 × 原生停车协程唤醒的交互。

## 随附测试

`tests/pty/test_pty_close_inflight_read.al`：standalone 契约半边（当前语义下 6/6 绿）——
停车 readBytes 被 close 后有界唤醒、不投递无关 fd 数据、close 后 readBytes 快速报错、
热泵 × close × 收尸交错存活。修复落地后该文件必须保持绿；完整 standalone 复现（在 stdlib
内复现楔死本身）仍为待办——10 个已尝试变体见上，欢迎按嫌疑面 2 的方向补充。

## 复现脚本（应用上下文版，自包含于 aui 仓 shell fixture 之上）

```al
# tests/probe/ 下 30 行：NewShellFixture() -> cfg.termShell="/bin/sh"
# -> term.NewTab(true) -> Spin(600) -> CloseActive()  （ASan 构建下 3/3 崩）
```
