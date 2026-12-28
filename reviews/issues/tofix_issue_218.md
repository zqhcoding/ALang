# tofix_issue_218 — async_preempt Windows AV：崩溃取证解引用已释放的默认事件环（#218）

- **状态**: tofix（2026-12-28 开发方修复完成，待审计方验收）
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

`tests/ut/async_preempt`（既有守卫）：`tests/run.ps1` 的 async_preempt Windows SKIP 已
删除，UT 在 Windows 门禁常驻。修复后套件实测（语言档案随 event_loop.cc 重建）该 UT
在 Windows PASS。

## 验证（2026-12-28，Windows 主机）

- 修复前：SEH 探针构建复现 0xC0000005，故障链如上。
- 修复后：`tests\run.ps1 -Only fs -WithSuites -single -fresh` 全量含 UT 段，
  async_preempt PASS（与其他 UT 一同），无 AV。

## 遗留

被该 AV 掩盖的原始信号——UT 的 Slot 销毁在 Windows 命中已释放 slab 对象（死解引用
bust）——仍未归因：POSIX 上同 UT 无 bust（Windows/MSVC 形态特有），且 Windows 版
crash_dump 的取证输出为 no-op 空壳（文件证据由 al.exe 的 SEH reporter 负责，UT 不链接
它），bust 细节静默。下一取证步骤是让 Windows 取证输出可见后捕获 `[SLABDEAD]` 现场。
