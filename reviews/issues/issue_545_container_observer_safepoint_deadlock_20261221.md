# Issue #545: [VM/GC-严重] 持容器锁调起观察器回调，回调线程带锁进入 GC 安全点屏障，与其余执行者互相等待（SysMon DumpAndAbort）

- **分类**: 虚拟机（VM，Virtual Machine）运行时——垃圾回收（GC，Garbage Collection）安全点（safepoint）屏障、容器观察器回调与容器全局锁三者的交互
- **风险**: **严重**。独立复现用例 5 次运行 5 次进程中止。任何在多协程下高频读写"挂了观察器的容器"的程序，都可能整进程停摆，最后被系统监控线程中止
- **日期**: 2026-12-21
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收，见 `reviews/issues/tofix_issue_545_resolved.md`）

## 现象（实测）

1. **复现用例**：`tests/dict/test_safepoint_deadlock_observer_callback.al`，只使用语言自带能力，不依赖其它代码。
   用例启动 16 个协程，每个协程对一个挂了读观察器和写观察器的 dict 执行 6000 次读写，并持续分配字典和字符串。
   - 运行命令：`timeout 90 output/bin/al tests/dict/test_safepoint_deadlock_observer_callback.al`
   - 结果：5 次运行 5 次被系统监控线程 SysMon 以 `SIGABRT` 中止，退出码 134。
   - 中止前的输出：SysMon 约每秒打印一条 `sysmon: GC safepoint unreached for N ms -> preempt broadcast`，
     N 从约 1000 递增到约 20000；随后 SysMon 输出现场转储并中止进程。
2. **对照实验**（同一用例，只改变是否挂观察器）：

   | 变体 | 结果 |
   |---|---|
   | 不挂任何观察器 | 3 次运行 3 次正常结束，输出 `DONE` |
   | 只挂写观察器 `observeWrite` | 3 次运行 3 次 `SIGABRT` |
   | 只挂读观察器 `observeRead` | 3 次运行中 2 次 `SIGABRT`，1 次 `SIGSEGV`（退出码 139） |

   读观察器变体里的那一次 `SIGSEGV` 没有单独分析。本工单的根因分析针对 `SIGABRT` 对应的停摆形态。
3. **中止时的现场**。以下内容取自该用例自身某次运行留下的 SysMon 转储（`al_watchdog_dump_<pid>.log`，
   运行时产物，不入库）。
   - 原因行：`GC safepoint barrier straggler: quorum 2/10 reached, no collect in flight`
   - 计数：`gcRequested_=1 collecting_=0 safepointCount_=2 waitPointCount_=0 totalWorkers_=10`
   - 各线程的原生栈（线程编号沿用转储中的编号）：

   | 线程 | 中止时所在位置 | 状态 |
   |---|---|---|
   | VM 主线程 | `MnEnterSafepointIfRequested` 的条件变量等待 | 已到达屏障 |
   | worker 2 | `InstLoadSubscript` → `NotifyContainerRead` → `CallSlotFunction` → `CallFunctionAndReturn` → `MnEnterSafepointIfRequested` | 已到达屏障，并且持有容器锁 |
   | worker 1、worker 3 至 worker 9（共 8 个） | `InstLoadSubscript` → `std::recursive_mutex::lock` | 正在等待容器锁，没有到达屏障 |

   这组数字的含义是：回收请求已经发出（`gcRequested_=1`），没有回收正在执行（`collecting_=0`），
   10 个执行者中只有 2 个到达屏障，其余 8 个全部阻塞在获取容器锁上。

## 期望

容器观察器回调是普通的用户函数。回调执行期间遇到回收请求时，程序仍应能完成回收并继续运行：
所有执行者都能到达安全点屏障，回收完成后各自恢复执行。复现用例应当在任何变体下都正常结束并输出 `DONE`。

## 实际

执行读观察器回调的线程带着容器锁进入屏障并睡眠。其它线程因为拿不到容器锁而停在各自的指令中途，
既不能前进，也不会到达屏障。屏障内外的线程互相等待，回收永远不会开始。
SysMon 在超时后输出转储并中止进程。

## 环境

- macOS（darwin，arm64）。
- 本仓库 master 分支的源码构建出的 `output/bin/al`。
- 没有设置 `AL_GC_MODE`、`AL_CO_MN`、`AL_CO_MAXPROCS`、`AL_VM_WATCHDOG` 等环境变量，即多工作线程并行调度的默认配置。

## 根因分析

### 相关的代码事实

1. **容器全局锁**。`lang/c/vm/vm.h` 第 1061 行的 `ContainerGuard` 在构造时锁定 `VM::containerMutex_`
   （`std::recursive_mutex`，同文件第 1055 行）。并行调度开启时，解释器对容器的操作都在这把锁的保护下执行。
   这个类的注释已经写明：会执行用户代码或者可能挂起的分支，不能在持锁状态下运行，否则会导致运行时死锁。
2. **读观察器的调用方式**。`lang/c/vm/core/ops/attr.cc` 第 166 行的 `NotifyContainerRead` 在确认容器挂有读观察器之后，
   直接调用 `CallSlotFunction(obs->readFn, args)` 执行用户的回调函数。
3. **持锁调用读观察器的代码位置**。下面这些地方先构造 `ContainerGuard`，再在同一个作用域内发出读通知：

   | 文件 | 持锁位置 | 发出读通知的位置 | 说明 |
   |---|---|---|---|
   | `lang/c/vm/core/ops/attr.cc` | 第 1448 行 | 第 1466 行 | 下标读取指令 `InstLoadSubscript` 的 dict 分支；复现现场里持锁的线程就在这里 |
   | `lang/c/vm/core/ops/attr.cc` | 第 1492 行 | 第 1510 行 | 同一指令的 list 分支 |
   | `lang/c/vm/core/ops/attr.cc` | 第 224 行 | 其后的循环内 | `NotifyContainerContentRead` 持锁遍历容器，对每个元素发出读通知 |
   | `lang/c/vm/core/ops/call.cc` | 第 1804 行 | 第 1809 行 | dict 内建方法的分发 |
   | `lang/c/vm/core/ops/call.cc` | 第 2754 行 | 第 2758 行 | dict 内建方法的另一处分发 |
   | `lang/c/vm/core/ops/call.cc` | 第 3888 行 | 第 3963 行 | 内建函数 `contains` |

   写通知 `NotifyContainerWrite` 由执行写入的指令在持锁状态下调用，形态相同；"只挂写观察器"的变体同样复现了停摆。
   本工单没有逐一核对写通知的全部调用位置。
4. **屏障入口不检查容器锁**。`lang/c/vm/core/mn/scheduler.cc` 第 1468 行的 `VM::MnEnterSafepointIfRequested`
   在有回收请求挂起时让当前线程进入屏障等待。它唯一的延迟条件是第 1498 行的 `GcCollector::DisableDepth() > 0`，
   即当前线程正处于 GcGuard 保护的区域内。线程是否持有 `containerMutex_` 不参与判断。
   记录线程持锁情况的 `lockLedger_`（`lang/c/vm/vm_exec.h` 第 291 行）只在异常展开时用来补做解锁
   （`lang/c/vm/core/ops/control.cc` 第 631 行附近），屏障逻辑从不读取它。
5. **屏障到齐的判定方式**。`lang/c/vm/core/mn/scheduler.cc` 第 1709 行判断所有执行者是否到齐，条件是
   `safepointCount_ + waitPointCount_ == totalWorkers_`。只有已经进入屏障等待的线程，以及已经登记为"处于原生长等待"的线程，
   会被计入。一个阻塞在 `containerMutex_.lock()` 上的线程两项都不计入。

### 死锁的形成过程

1. 线程 A 执行下标读取 `d[k]`，进入 dict 分支，构造 `ContainerGuard`，取得 `containerMutex_`。
2. 线程 A 调用 `NotifyContainerRead`，进入用户的观察器回调。回调函数的入口是 `CallFunctionAndReturn`，
   它会调用 `MnEnterSafepointIfRequested`。
3. 如果此时已有回收请求处于挂起状态，线程 A 就在屏障处睡眠。此时 `ContainerGuard` 还没有析构，
   `containerMutex_` 仍然由线程 A 持有。
4. 其它线程执行任何需要 `ContainerGuard` 的容器操作时，在 `containerMutex_.lock()` 上阻塞。
   这些线程停在指令执行的中途，不会到达屏障，也不会被计入到齐判定。
5. 屏障里的线程等待其余执行者到达；被锁挡住的线程等待屏障里的线程释放锁。双方都无法继续。

### 为什么最后是进程中止，而不是自行恢复

回收要等全部执行者到齐才会开始。到齐的条件永远不满足，就没有任何线程执行回收，也没有线程去唤醒屏障里的等待者。
SysMon 检测到"回收已请求、没有回收在执行、到达屏障的执行者不足"这一形态（`lang/c/vm/sysmon.cc` 第 734 行附近的判断），
按设计在超时后输出转储并中止进程。复现现场里的 `quorum 2/10` 对应的正是"主线程和持锁线程已到达屏障，另外 8 个线程在等待容器锁"。

### 触发条件

下面三个条件同时成立时就可能触发。观察器回调执行得越频繁、回收请求出现得越密集，触发的概率越高。

- 多工作线程并行调度处于开启状态。
- 被读写的容器挂有观察器，读观察器和写观察器都可以触发。
- 观察器回调正在执行时，恰好有回收请求处于挂起状态。

## 修复方向（供开发参考）

下面两个方向任选其一即可消除死锁。修复后的回归标准是：复现用例及其三种观察器变体连续多次运行都输出 `DONE`，
并以退出码 0 结束。

1. **调用观察器回调之前释放容器锁，回调返回之后再重新获取**。
   回调是用户代码，执行期间容器可能被其它线程修改。重新获取锁之后必须重新读取容器的状态（元素位置、长度等），
   不能继续使用回调之前取得的指针。"相关的代码事实"第 3 点列出的读通知调用位置，以及写通知的各个调用位置，
   都需要按这个要求检查。
2. **让屏障入口识别"持有容器锁"的状态**。
   持有 `containerMutex_` 的线程在有回收请求挂起时不进入屏障等待，等锁释放之后，在下一个检查点再进入。
   这与第 1498 行对 GcGuard 保护区域所做的延迟处理是同一种做法。采用这个方向时，必须保证延迟的时间是有界的：
   持锁的线程不能在持锁状态下无限期地等待。
