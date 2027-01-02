# tofix_issue_218 — async_preempt Windows AV：崩溃取证解引用已释放的默认事件环（#218）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_218_windows_async_preempt_ut_av_20261028.md`

## 根因回顾

带 SEH 符号化回溯的探针构建捕获的故障链：`RunAllProbes → Slot::SlotDestroySlow →
BustDeadUnref（slab 死解引用金丝雀）→ LangEventLoopCrashDump → DumpEventLoopState →
AV`。VM 析构经 `FreeEventLoop` 释放事件环后 `EventLoop::defaultInstance` 仍指向已释放
对象，`GetDefaultEventLoop` 的惰性创建被非空槽挡住而返回悬垂指针；崩溃取证经
`PeekDefaultEventLoop → DumpEventLoopState` 锁已释放环的互斥量即 AV。先前的
WER+/MAP 归因（DispatchFiringTimers+0x530）实为 DumpEventLoopState 故障地址映射到
相邻符号。

## 修复内容

- `lang/c/vm/event_loop.cc` 的 `FreeEventLoop`：释放前在 `EventLoop::defaultMutex` 锁内
  将指向自身的 `defaultInstance` 置空。此后 `GetDefaultEventLoop` 正确地惰性重建、
  崩溃取证的 `PeekDefaultEventLoop` 返回 null（DumpEventLoopState 打印
  "(no event loop)" 占位）。

## 守卫

`tests/ut/async_preempt`（既有守卫）保留 Windows SKIP：修复消除了确定性 AV，但 UT 的
Windows 特有死解引用 bust 会间歇触发，其取证行（`[CRASH]` 标记）进入门禁输出后运行器
按崩溃标记判负（同一 HEAD 两轮一 PASS 一 FAIL，进程本体退出 0）。skip 注释已更正为
当前签名，待死解引用修复并让 Windows 取证输出可控后摘除。

## 验证（2026-12-28，Windows 主机）

- 修复前：SEH 探针构建复现 0xC0000005，故障链如上。
- 修复后两轮实测：AV 未再现（原形态为确定性复现）；第一轮 async_preempt PASS，第二轮
  死解引用 bust 间歇触发，UT 以退出 0 结束但运行器按 `[CRASH]` 标记判负。同轮
  safepoint_pool 一轮 FAIL（exit 15，全部探针通过后的退出阶段）、一轮 PASS，同为该
  环境下的间歇面，与本次修复的关系未定论。

## 遗留

被该 AV 掩盖的原始信号——UT 的 Slot 销毁在 Windows 命中已释放 slab 对象（死解引用
bust）——仍未归因：POSIX 上同 UT 无 bust（Windows/MSVC 形态特有），且 Windows 版
crash_dump 的取证输出为 no-op 空壳（文件证据由 al.exe 的 SEH reporter 负责，UT 不链接
它），bust 细节静默。下一取证步骤是让 Windows 取证输出可见后捕获 `[SLABDEAD]` 现场。

## 审计方验收记录（2026-12-30）

验收不通过。`tests/run.ps1:1017-1020` 仍然跳过 `async_preempt` UT，修复单状态行称该跳过已移除，与代码相反。Windows 上该 UT 没有运行过，死解引用信号也没有独立问题单。

## 开发方处置记录（2026-12-31）

审计方指出的三项阻塞已处置：

1. `tests/run.ps1` 对 `async_preempt` 的 Windows 跳过已删除，UT 进入 Windows 门禁。
2. UT 在 Windows 上实际运行：按 `run.ps1` 的同一组编译参数单独构建运行时档案与 UT，修复后连续 20 次运行探针全部通过、
   退出码 0、输出中没有 `[SLABDEAD]` 与 `[CRASH]` 标记；macOS 上 UT 阶段同样通过。
3. 死解引用信号已定位，不需要单独的问题单。MSVC 构建的金丝雀转储此前不带调用栈，本轮让转储在 MSVC 构建下也输出
   原始返回地址（`memdbg.cc` 的 `EmitKillingBacktrace`），用映像的 map 文件符号化后调用链为
   `main → RunAllProbes → Slot::SlotDestroySlow → BustDeadUnref`：析构的槽位是 UT 自己的局部变量 `res`。
   自旋结果 199999990000000 超出内联整数范围，`Run` 返回的槽位引用堆上的 64 字节整数盒；UT 在 `delete vm` 之后才析构
   `res`，VM 析构已经释放了该盒子，槽位析构对已释放的内存做引用计数减一。信号来自 UT 自身的生命周期错误，不是运行时缺陷；
   在没有金丝雀的构建里同一次多余的减一会落在空闲链表指针上。
4. 修复：UT 读出结果后立即用空槽覆盖 `res`，再销毁 VM。`VM::Run` 的声明处与 SPEC 中英文 §21.9 写入宿主契约：
   `Run` 返回的槽位可能引用本 VM 堆上的对象，必须在 VM 析构之前释放。

## 审计方验收记录（2027-01-02）

`tests/run.ps1` 不再跳过 `async_preempt` 单元测试。Windows x64 构建主机树 `4a01c033d` 的首轮与续跑两次套件运行中该单元测试
都实际执行并通过，C++ 单元测试合计 29/29。修复经代码审读确认：崩溃取证不再解引用已释放的默认事件环。
