# Issue #331 — [mn/Windows·中] Windows worker 线程仍是 std::thread 默认栈——wait-chain 地板守卫在该平台为死码，且与提交说明/代码注释直接矛盾

- **分类**: M:N 调度 / `a8bab69e8`（栈地板推导）的平台前提失效
- **风险**: **中** —— `RecordNativeStackFloor` Windows 分支按「runtime 已在
  处处配备 8MB 栈（main 走 /STACK，workers 显式）」推导 `bindSp - 7MB` 地板；
  实际 `SpawnMnWorkers` Windows 分支为**裸 `std::thread`**（默认 1MB，同文件
  另一处注释自证「Windows keeps std::thread (1MB default covers the budget)」）。
  后果：Windows worker 上地板比真实栈底低 6MB——**永不触发**，wait-chain 深链
  仅剩 64 级封顶保护；64 级 × MSVC 实际帧尺寸若超 1MB 即回到 de8ceca3c 要修的
  SIGSEGV 原形态（gcc 大帧教训在 MSVC 帧上无对应实测）。提交说明与代码注释
  的"workers explicit"与实现不符。
- **日期**: 2026-11-25（蓝军审计 a8bab69e8/de8ceca3c/b20922f55 批次）
- **状态**: **open**

## 复现测试用例

无独立落盘守卫：平台前提缺陷静态可判；深链溢出形态需要 Windows 实机 +
构造性 wait 链（#165 守卫族 `AL_CO_WAIT_CHAIN_DEPTH` 场景在 Windows worker
上即验证载体）。红方修复后以 Windows 实机 wait-chain 守卫族 + 地板触发
debug 观测为验收。

## 源码证据

- `lang/c/vm/core/mn/scheduler.cc:242-246`：`#else` 分支
  `mnThreads_.emplace_back(...)`，无任何栈尺寸设置。
- `lang/c/vm/core/mn/scheduler.cc:224-226`：「Windows keeps std::thread
  (1 MiB default covers the budget)」——与 `:266-271` 的
  「the runtime provisions 8MB stacks everywhere (main via /STACK, workers
  explicit)」同文件互斥；后者即 a8bab69e8 提交说明的复述。
- `:269-271` 地板 = `bindSp - (8MB-1MB)`：1MB 栈上 bindSp 附近即栈顶，地板
  深入未映射区下方 6MB → `NativeStackFloorBreached` 永假。
- 另面（低, 一并记录）：Darwin 分支 `pthread_get_stacksize_np` 若回报偏小
  （`ulimit -s` 变更/注环境的长期怪癖），选窗地板可高于当前 sp → 任意深度
  即报 "wait chain too deep"（守卫误触发无回退分支）。

## 修复方向建议

三选一定案：(a) Windows worker 改 `CreateThread` 显式 8MB 栈兑现注释前提
（POSIX 已有同型先例）；(b) Windows 分支按 `QueryThreadStackLimit`/TEB
栈基真值推地板；(c) 明确判定「Windows worker 仅受 64 级封顶」并修正注释/
提交叙事 + MSVC 帧尺寸实测入档（`sizeof(RunCoroSlice)` 帧 × 64 < 1MB 的
证明）。蓝军倾向 (b)（与 Linux `pthread_getattr_np` 分支同构），(a) 需
重开 #264 家族回归面。

**验收标准**：Windows 实机地板触发可达性证据（深链构造在触发前不崩、触发后
抛可捕获 RuntimeError）；注释与实现矛盾消除。
