# Issue #116 — [下游报告/结论] FreeAccess 交接案复核：无现行缺陷，"冻结"均为测量伪影，SIGSEGV 属旧构建 GC（已修）

- **分类**: 下游交接复核（VM 调度活性 / GC safepoint / 观测方法学）
- **风险**: 无现行缺陷；残留为方法学规范（活性判据）与旧构建升级确认
- **日期**: 2026-09-30 立案，2026-10-01 复核定论
- **状态**: resolved（非缺陷定论，另有探针改正与构建升级确认两项收尾。交接探针修正原先位于
  `tests/handover/atui_liveness/`，2026-10-05 随测试卫生批次移除；活性判据转正为
  `tests/pty/test_pty_liveness_key_response.al`。缓存旁路写入缺陷在复核中发现并修复，见下）
- **来源**: FreeAccess 下游报告"帧循环饿死 livelock（活锁：持续运转但无进展）+ 两份 GC safepoint SIGSEGV"，
  交接件 `tests/handover/atui_liveness/`（原 `repro_frame_loop_starve/`）

## 下游声明逐条复核（当前构建 c25c3d10 + 本批复议）

| # | 下游现象 | 复核结论 | 证据 |
|---|---|---|---|
| 1 | 静置 ~2s 冻结（3/3） | 测量伪影：空闲的文件管理器 UI 没有重绘，也就没有输出增长，这是健康状态 | 宣告"冻结"后注入按键，app 正常渲染响应（+817B；`probe_idle_response.al`） |
| 2 | 交互后 frozen=true（~95% CPU） | 流控伪影：driver 睡 1s 不读，pty 积压；响应在管道中排队，并非丢失 | 判决后继续排流 3 秒，3/3 到达 12331B（patient driver） |
| 3 | vm:debug 日志在冻结瞬间停增 | 日志洪流伪影：逐指令日志（snprintf+fwrite+localtime）自身吃满一核，且日志按大小轮转（rename）：被观察的 tail 文件停写时，轮转出的文件仍在快速增长 | fa_vm.log 轮转现场；测量期严禁 vm:debug |
| 4 | 两份 DrainMarkStack SIGSEGV（MnEnterSafepointIfRequested←RunCoroUntilDone←Run） | 旧构建 GC 缺陷：下游用自己的 ALang checkout（早于 GC 修复批次）做现场排查 | 同型崩溃复现 `tests/gc/test_gc_coro_cancel_frame_churn.al` 当前构建 8/8 干净（修复 3dc4f44b + 59036c70）；停泊取消 safepoint 采样正常 |
| 5 | "删 .alc 恢复" | 下游自己判断为 flaky（不稳定复现），该判断成立 | 内容哈希本就拦截陈旧内容 |

## 复核发现的真实缺陷（随本单修复）

- `SaveStandalone` 漏写构建指纹（`93189e56` 只改了 `Save`/`IsValid`/`Load`）：bundle/pack
  流程写出的 standalone .alc 仍是旧布局头，子进程加载时把 moduleName 的前 8 字节当作指纹，
  因此必然失配，导致全部 bundle/自解包流程损坏（`tests/ut/cli` 的 TestEndToEndPackAndRun
  稳定 FAIL）。修复：SaveStandalone 补写指纹，ut/cli 恢复全过。

## 方法学规范（本次复核确立）

1. 活性判据是对输入的响应，不是输出增长：pty 有流控，app 按读者节奏渲染，健康 app
   在读者停读时必然"零输出"。
2. 测量期禁止 vm:debug：逐指令日志既是 CPU 消耗源，又会按大小轮转。
3. trace 与转储写入文件，不写 pty-stderr：stderr 背压会阻塞被观测线程本身
   （阻塞写冻结的正是被测的 VM 线程，观测装置本身变成了被观测到的故障）。
4. 交接探针用相对导入引用 sibling checkout（`../../../../atui/...`），app 路径
   env 化（`FA_APP_DIR`），二进制用 `AL_BIN` 显式指定。

## 复现/验证

- 树内守卫（2026-10-05 整改后移入）：`tests/pty/test_pty_liveness_key_response.al` +
  fixture `tests/pty/app_liveness.al`，验证空闲静默后按键必须渲染响应、交互每步在
  bounded 窗口内渲染响应（断言），不依赖外部 checkout。
- 原探针（已移除）：`tests/handover/atui_liveness/probe_idle_response.al`（空闲静默后
  按键必须响应）/ `probe_interactive.al`（导航+点击每步必须渲染响应）；依赖
  `FA_APP_DIR`/`AL_BIN` 与 `<atui-checkout>` sibling checkout。
- `tests/gc/test_gc_coro_cancel_frame_churn.al`（8 连跑）+ 全量套件 3 轮全绿（1055+1041+209）。

## 建议下游动作

- 升级到含 GC 修复批次（3dc4f44b/59036c70）与 93189e56+本修复的构建，重验两份 SIGSEGV 现场。
- 日常诊断如需 vm:debug，输出到文件（`AL_LOG_FILE`）且不计入活性判断。
