#201 — [vm/teardown] 重负载 tty 输入消化后进程退出在 teardown 阶段挂起或段错误

- **类别**：VM 退出路径（teardown）/ native 模块引用计数
- **风险**：中（应用可正常完成全部工作并打印 quit 请求，进程却在 VM teardown 阶段挂起或 SEGV；宿主侧 pty 会话将其观测为 SIGHUP(129)/SIGSEGV(139)；普通短会话未复现，需重负载输入形态）
- **日期**：2026-10-25
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_201_resolved.md`）。原状态记录：open（登记待修；未最小化）

## 观测行为（实测）

下游 FreeAccess 的 pty e2e 场景 `tests/e2e/image_preview_freeze.al`（ASAN 部署构建，
`AL_MODULE_PATH=../atui/native/lib`，120x30 pty）在完成全部断言后，退出阶段出现两种形态的失败：

- **形态 A**（`AL_MEM_DEBUG` 部署默认开）：应用日志确认 `app quit code=0` 已请求、
  `[REFREC] unref node=... rc=4 → rc=3 ...` 序列开始后进程死于 SIGSEGV，harness 侧
  `pty.wait()` reaps 139。
- **形态 B**（`AL_MEM_DEBUG=0`）：进程停在 exiting 态超过 23s 不退（ps STAT `?Es+`），
  harness 侧 pty wait 的 hangup fallback 将其转为 129。

排除项（均已实测排除）：
- 非 ATUI App 层的挂起点：`App.Run()` 退出序列全部有界（service 协程 wait 2s、
  App.Go join 2s、restore 幂等），且应用自身已打印 quit 请求。
- 非 pty 窗口自身问题：pty.wait 中用于清空排队的窗口期已改为单调 deadline + EINTR 重试
  （本仓库 `modules/pty` 近期修复），同一场景无图片负载的最小形态
  （boot → 显示图片 → 直接 quit）**9/9 全部 code=0**；只有追加 2000 条
  SGR 鼠标事件、flood（洪泛式事件注入）消化后立即 quit 的形态才触发。
- 非 ATUI harness 注键竞态：`Quit(quitSeq="")`（场景自带退出键、不发第二和弦）
  下仍复现；quit 前静置 2s 无效（排除输入积压未消化）。

采样证据：挂起窗口内对存活进程 `sample` 的主线程栈处于
`VM::RunCoroUntilDone → RunEventLoop → kevent`（正常事件循环，959/1497 采样点），
另 537 点处于 `VM::MnEnterSafepointIfRequested → condition_variable::wait_for`
（GC 屏障等待），与"App.Run() 已返回、卡在 VM teardown"一致；崩溃形态无 .ips
（ASAN 环境下未写入文件），仅有 stderr 的 REFREC 尾部。决定性证据（原始附件已按
现场排查材料的处置要求删除，关键行在此内联）：

```
FA-IMGFRZ exit code=139 ps=[]
FA-IMGFRZ accTail=90/0x00103209c40 code=0 pc=0 t=36476318ms
[REFREC] unref node=0x113312d10 slot=0x6110000cad40 rc=4 path/frame=native site=0
FAIL: FA-IMGFRZ exit code=139
[fa_img_freeze] passed=14 failed=1
```

（形态 A 完整输出：quit 请求后 REFREC unref 序列 `rc=4 → rc=3` 于 native
路径中途截断，进程 SIGSEGV，harness 记 14/15 断言通过、退出码 139。）

## 影响

- 下游任何"高吞吐 tty 输入之后的会话"（编辑器大量输入、终端面板输出泵）在退出时
  都可能挂起或崩溃，宿主进程管理器（pty/终端复用器）观测为非零信号退出。
- pty.wait 的 hangup fallback 会把挂起形态转成 SIGHUP(129)，使下游无法区分
  "应用自身崩溃"与"teardown 挂起被外部终止"。

## 根因方向

teardown 阶段（RunCoroUntilDone 返回后）对残留协程/native slot 的清理存在
竞态或未定义次序：REFREC 显示 unref 序列中途停止；AL_MEM_DEBUG=0 下同点变为
无限等待。建议从两个方向排查：teardown 对仍有未消化 tty 输入的 readRaw 协程的
取消时序；native 模块 Finalize 与 heap slot unref 的先后关系（flood 期间
pty/asni native slot 的引用密度显著高于常态）。

## 复现命令

```
# <checkout>（下游 FreeAccess 应用仓，路径经环境变量注入）：
AL_BIN=<alang checkout>/output/bin/al FA_APP_DIR=<freeaccess checkout> \
  <repro driver> tests/e2e/image_preview_freeze.al   # 形态 A: 139（默认 AL_MEM_DEBUG）
AL_MEM_DEBUG=0 <同上>                                  # 形态 B: 129（挂起 → SIGHUP）
```

非确定性：约 2/3 概率复现（129/139 混合）；普通短会话与无 flood 的图片会话
未复现。上游同族背景：下游 ATUI 仓库 `reviews/issues/` 的 shutdown fault
flake 工单记录了同负载形态的协程取消竞态。
