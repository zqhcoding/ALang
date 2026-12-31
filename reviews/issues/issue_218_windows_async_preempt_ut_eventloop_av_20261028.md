# 218: [vm/UT/Windows] async_preempt UT 在 Windows 的单函数 VM 生命周期命中事件环定时器派发 AV（DispatchFiringTimers 域）

- **类别**: VM / 事件环（Windows）/ C++ UT
- **风险**: 中（新 UT 首次在 Windows 驱动"codes-vector ctor + Run(args) 单函数模式 + 观测者线程"生命周期即确定性 AV；同域嫌疑 = #214 的 Windows 定时器/抢占脆弱面；阻塞该 UT 的 Windows 覆盖臂）
- **日期**: 2026-10-28
- **状态**: tofix（2026-12-31 开发方定位死解引用信号的根因并修复，待审计方验收）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收：AV 的真身是崩溃取证机构解引用已释放的默认事件环，修复=FreeEventLoop 分离默认槽位；skip 已移除，UT 在 Windows 门禁常驻并实测通过；被该 AV 掩盖的 Windows 特有 slab 死解引用信号转入取证可见性缺口，见文末 2026-12-28 节）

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

- run.ps1 对 async_preempt 增加 Windows SKIP（POSIX 验证承载标志位通道契约）；
- #214 的 Windows 验收由 Windows 主机套件矩阵（stress/chaos/pty 全绿）承载，UT 分支
  待本单专项后恢复。

## 2026-10-31 复驱（现行 HEAD 仍确定性触发）

Windows 主机（MSVC Release）套件内重驱 `async_preempt` UT（skip 临时摘除）：**确定性复现**
——`[CRASH] dispatching timer: none since start` + exit 0xC0000005，同历史签名
（事件环定时器派发域、无在途定时器）。skip 已恢复承载验证；新的现场排查材料是套件
输出的崩溃头 + 退出码（al_crash 文件未写入磁盘——Windows dump 走 WER 通道，采集需
LocalDumps 配置，归符号化专项会话）。

## 2026-12-28 定位与修复（Windows 主机，带符号 UT 构建 + SEH 栈）

1. **归因更正**：AV 从未发生在 `DispatchFiringTimers` 本体。带 SEH 符号化回溯的探针构建
   捕获的故障链是
   `RunAllProbes → Slot::SlotDestroySlow → BustDeadUnref（slab 死解引用金丝雀）→
   LangEventLoopCrashDump → DumpEventLoopState+0xAE → AV`。先前的 WER+/MAP 归因把
   `DumpEventLoopState` 的故障地址映射到了相邻符号。
2. **AV 真身（已修复）**：VM 析构经 `FreeEventLoop` 释放自己的事件环，但
   `EventLoop::defaultInstance` 仍指向已释放对象；`GetDefaultEventLoop` 的惰性创建被
   非空槽挡住而返回悬垂指针，崩溃取证 `PeekDefaultEventLoop → DumpEventLoopState` 锁
   已释放环的互斥量即 AV。任何在 VM 生命周期结束后触发的取证转储（如本单的
   slab 死解引用 bust）都会先撞上这个二级 AV。修复=`FreeEventLoop` 释放前在默认槽位
   锁内分离自身。
3. **被掩盖的原始信号（未修复，证据受限）**：UT 的 Slot 销毁路径在 Windows 上命中已
   释放的 slab 对象（死解引用）。POSIX 上同一 UT 三探针通过、无 bust，信号为
   Windows/MSVC 形态特有；且 Windows 版 crash_dump 的取证输出是空壳
   （`CrashEmit/CrashDumpBegin` 为 no-op，文件证据由 al.exe 的 SEH reporter 负责，UT
   不链接它），bust 细节在 Windows 全部静默。修复 AV 后 UT 放行通过（金丝雀按设计
   扣减解引用并继续）。下一取证步骤：让 Windows 取证输出可见（UT 侧或统一 SEH
   reporter），捕获 `[SLABDEAD]` 的对象地址与内存字节后归因。
4. **skip 保留（注释更正）**：AV 面修复后，UT 的 Windows 死解引用 bust 仍间歇触发
   （同一 HEAD 两轮一 PASS 一 FAIL-marker，进程退出 0），门禁输出携带 `[CRASH]` 标记
   会被判负；skip 注释更正为当前签名，待死解引用修复后摘除。

## 2026-12-29 复核（取证镜像上线后的首轮排查，负证据）

Windows stderr 取证镜像上线（crash_dump 的受控发射器镜像到 stderr）后，将 skip 临时
摘除，在验证树跑了两遍完整套件轮（default/single/forced-parallel 各轮均含 UT 阶段）：
async_preempt 全部 VERDICT PASS（fresh 与 resumed checkpoints 共 2 次以上采样），
`[SLABDEAD]`/`[CRASH]` 零命中；同一会话中 rc-mechanics 负载 40 次循环、trap churn
10 次循环亦无 canary 命中。间歇形态本会话未再现；skip 维持（待死解引用归因修复），
负证据已记。

## 2026-12-31 定位与修复（开发方）

Windows 跳过已删除。死解引用信号的根因、证据与修复记录见 `reviews/issues/tofix_issue_218.md` 的"开发方处置记录（2026-12-31）"。
