# 218 — [vm/UT/Windows] async_preempt UT 在 Windows 的单函数 VM 生命周期命中事件环定时器派发 AV（DispatchFiringTimers 域）

- **类别**: VM / 事件环（Windows）/ C++ UT
- **风险**: 中（新 UT 首次在 Windows 驱动"codes-vector ctor + Run(args) 单函数模式 + 观测者线程"生命周期即确定性 AV；同域嫌疑 = #214 的 Windows 定时器/抢占脆弱面；阻塞该 UT 的 Windows 覆盖臂）
- **日期**: 2026-10-28
- **状态**: open（红方立案：UT Windows 臂 SKIP，POSIX 门禁承载通道契约；Windows 面待专项）

## 观测行为（实测，w2 i7-1260P，MSVC /O2 /Zi，树含抢占旗标/完成语义/stdin 门控批次）

- UT 三探针（消费/广播/活性）在 macOS（clang -O2 本地重档 + 全档案链接）3/3 全绿；
- Windows 手动编译（apbuild.ps1，cl.exe 完整语言档案）运行 → `exit=-1073741819`
  （0xC0000005 AV，确定性 3/3），崩溃取证头输出
  `[CRASH] dispatching timer: none since start`（事件环崩溃取证入口，无在途定时器）；
- WER 全堆 dump（52MB，未入树）经 lldb minidump 解析：崩溃线程 = 主线程，
  异常地址模块内偏移 0x1FB830，对照 /MAP 文件（image base 0x140000000）→
  **`DispatchFiringTimers`（event_loop.cc，+0x530 域内）**——本批未触碰的文件；
  其余线程 = ntdll 等待态（sysmon/worker/event loop 空闲）。

## 根因方向

UT 生命周期 = codes-vector ctor + `Run(args)` 单函数自动调用 + 20M 迭代自旋 +
观测者线程旗标探测。事件环定时器派发路径在该形态下的 Windows 执行先于本 UT
从未被覆盖（safepoint_pool UT 覆盖的是池线程形态）。两个候选面：
1. DispatchFiringTimers 的定时器表在 Windows 特有回调序列下的悬挂/重入；
2. 单函数模式 Run 与事件环 drive 泵的交互（与 #214 的 safepoint/timer 域相邻）。
需要 WinDbg + 符号化专项会话（与 #176 同类）。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后：
powershell -File tests\run.ps1 -single -only fs -withSuites   # ut/async_preempt FAIL
# 或手动编译 tests/ut/async_preempt/test_async_preempt_flag.cc（全语言档案）直跑
```

## 已落处置

- run.ps1 对 async_preempt 增加 Windows SKIP（POSIX 门禁承载旗标通道契约）；
- #214 的 Windows 验收面由 w2 套件矩阵（stress/chaos/pty 全绿）承载，UT 臂
  待本单专项后恢复。
