# Issue #331: [mn/Windows·中] Windows worker 线程仍是 std::thread 默认栈：wait-chain 栈下限守卫在该平台为死码，且与提交说明/代码注释直接矛盾

- **分类**: M:N 调度 / `a8bab69e8`（栈下限推导）的平台前提失效
- **风险**: **中**。`RecordNativeStackFloor` Windows 分支按「runtime 已在
  处处配备 8MB 栈（main 走 /STACK，workers 显式）」推导 `bindSp - 7MB` 下限；
  实际 `SpawnMnWorkers` Windows 分支是裸 `std::thread`（默认 1MB，同文件
  另一处注释自证「Windows keeps std::thread (1MB default covers the budget)」）。
  后果：Windows worker 上下限比真实栈底低 6MB，守卫永不触发，wait-chain 深链
  只剩 64 级封顶保护。64 级 × MSVC 实际帧尺寸若超 1MB，即回到 de8ceca3c 要修的
  SIGSEGV 原形态（gcc 大帧教训在 MSVC 帧上无对应实测）。提交说明与代码注释
  的"workers explicit"与实现不符。
- **日期**: 2026-11-25（审计方审计 a8bab69e8/de8ceca3c/b20922f55 批次）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_331_resolved.md`）。原状态记录：**tofix（2026-11-27，待审计方验收；Windows 实机守卫通过）**

## 复现测试用例

无独立入库守卫：平台前提缺陷静态可判。深链溢出形态需要 Windows 实机 +
构造性 wait 链（#165 守卫族 `AL_CO_WAIT_CHAIN_DEPTH` 场景在 Windows worker
上即验证载体）。开发方修复后以 Windows 实机 wait-chain 守卫族 + 下限触发
debug 观测为验收。

## 源码证据

- `lang/c/vm/core/mn/scheduler.cc:242-246`：`#else` 分支
  `mnThreads_.emplace_back(...)`，无任何栈尺寸设置。
- `lang/c/vm/core/mn/scheduler.cc:224-226`：「Windows keeps std::thread
  (1 MiB default covers the budget)」，与 `:266-271` 的
  「the runtime provisions 8MB stacks everywhere (main via /STACK, workers
  explicit)」在同文件内互相矛盾；后者即 a8bab69e8 提交说明的复述。
- `:269-271` 下限 = `bindSp - (8MB-1MB)`：1MB 栈上 bindSp 附近即栈顶，下限
  深入未映射区下方 6MB → `NativeStackFloorBreached` 永假。
- 另一个低危问题（一并记录）：Darwin 分支 `pthread_get_stacksize_np` 若回报偏小
  （`ulimit -s` 变更/注环境的长期怪癖），选窗下限可高于当前 sp → 任意深度
  即报 "wait chain too deep"（守卫误触发，无回退分支）。

## 修复方向建议

三选一结论：(a) Windows worker 改 `CreateThread` 显式 8MB 栈，兑现注释前提
（POSIX 已有同型先例）；(b) Windows 分支按 `QueryThreadStackLimit`/TEB
栈基真值推下限；(c) 明确判定「Windows worker 仅受 64 级封顶」，修正注释与
提交叙事，并把 MSVC 帧尺寸实测结果记入文档（`sizeof(RunCoroSlice)`
帧 × 64 < 1MB 的
证明）。审计方倾向 (b)（与 Linux `pthread_getattr_np` 分支同构），(a) 需
重开 #264 家族回归面。

**验收标准**：Windows 实机下限触发可达性证据（深链构造在触发前不崩、触发后
抛可捕获 RuntimeError）。注释与实现矛盾消除。
