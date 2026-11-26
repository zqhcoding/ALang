# 218 — [vm/UT/Windows] async_preempt UT 在 Windows 的单函数 VM 生命周期命中事件环定时器派发 AV（DispatchFiringTimers 域）

- **类别**: VM / 事件环（Windows）/ C++ UT
- **风险**: 中（新 UT 首次在 Windows 驱动"codes-vector ctor + Run(args) 单函数模式 + 观测者线程"生命周期即确定性 AV；同域嫌疑 = #214 的 Windows 定时器/抢占脆弱面；阻塞该 UT 的 Windows 覆盖臂）
- **日期**: 2026-10-28
- **状态**: open（2026-10-31 在 Windows 主机现行 HEAD 复驱：仍确定性复现（同签名：现场排查头 + 无在途定时器 + 0xC0000005）。已恢复 skip 承载门禁；WinDbg 符号化专项待排期；见文末当日节）

## 观测行为（实测于 Windows 真机：i7-1260P，MSVC /O2 /Zi，树内含抢占标志位/完成语义/stdin 门控批次）

- UT 三探针（消费/广播/活性）在 macOS（clang -O2 本地重档 + 全档案链接）3/3 全绿；
- Windows 手动编译（apbuild.ps1，cl.exe 完整语言档案）运行 → `exit=-1073741819`
  （0xC0000005 AV，确定性 3/3），崩溃现场排查头输出
  `[CRASH] dispatching timer: none since start`（事件环崩溃现场排查入口，无在途定时器）；
- WER 全堆 dump（52MB，未入树）经 lldb minidump 解析：崩溃线程 = 主线程，
  异常地址模块内偏移 0x1FB830，对照 /MAP 文件（image base 0x140000000）→
  **`DispatchFiringTimers`（event_loop.cc，+0x530 域内）**——本批未触碰的文件；
  其余线程 = ntdll 等待态（sysmon/worker/event loop 空闲）。

## 根因方向

UT 生命周期 = codes-vector ctor + `Run(args)` 单函数自动调用 + 20M 迭代自旋 +
观测者线程的标志位探测。事件环定时器派发路径在该形态下的 Windows 执行从未被本 UT
覆盖（safepoint_pool UT 覆盖的是池线程形态）。两个候选方向：
1. DispatchFiringTimers 的定时器表在 Windows 特有回调序列下的悬挂/重入；
2. 单函数模式 Run 与事件环 drive 泵的交互（与 #214 的 safepoint/timer 域相邻）。
需要 WinDbg + 符号化专项会话（与 #176 同类）。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后：
powershell -File tests\run.ps1 -single -only fs -withSuites   # ut/async_preempt FAIL
# 或手动编译 tests/ut/async_preempt/test_async_preempt_flag.cc（全语言档案）直跑
```

## 已实施处置

- run.ps1 对 async_preempt 增加 Windows SKIP（POSIX 门禁承载标志位通道契约）；
- #214 的 Windows 验收由 Windows 主机套件矩阵（stress/chaos/pty 全绿）承载，UT 分支
  待本单专项后恢复。

## 2026-10-31 复驱（现行 HEAD 仍确定性触发）

Windows 主机（MSVC Release）套件内重驱 `async_preempt` UT（skip 临时摘除）：**确定性复现**
——`[CRASH] dispatching timer: none since start` + exit 0xC0000005，同历史签名
（事件环定时器派发域、无在途定时器）。skip 已恢复承载门禁；新的现场排查材料是套件
输出的崩溃头 + 退出码（al_crash 文件未写入磁盘——Windows dump 走 WER 通道，采集需
LocalDumps 配置，归符号化专项会话）。
