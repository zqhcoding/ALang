# 563 — [GC/高] Windows Forced-Parallel 轮中 vm-mechanics-rc 子进程读取已释放的字符串对象（ACCESS_VIOLATION）

- **分类**: GC（字符串槽的引用计数路径）/ 调度（Windows 强并行模式）
- **风险**: 高（进程崩溃。非确定性：Windows 全量轮的三个模式轮中只在 Forced-Parallel 轮出现一次）
- **日期**: 2026-12-24
- **状态**: tofix（2026-12-29 开发方修复完成（drain 级联并入 dead-set），待审计方验收）（取证立案；未修复）

## 现象（实测，Windows 主机，树 `8b577d2a6` 全量验证轮，Forced-Parallel 轮）

`tests/gc/test_gc_vm_mechanics_rc.al` 在 Forced-Parallel 轮判负，父进程在第 189 行断言
`child did not pass`。子进程的输出以 Windows 崩溃报告结尾：

- `code : 0xC0000005  ACCESS_VIOLATION`，访问类型为读，故障地址 `0x0000022aff7b5a10`。
- 崩溃线程是工作线程（线程号 12536），不是进程主线程。
- 寄存器：`RAX = RBX = 0x0000022aff7b5a10`（与故障地址相同），`RCX = 0xfff2000000000000`，
  `RDX = 0xfff2022aff7b5a10`，`R9 = 0xfffc000000000000`。`0xfff2` 与 `0xfffc` 是 Slot 的字符串
  标签与整数标签（`lang/c/vm/slot.h`），所以 `RDX` 是一个指向故障地址的字符串槽。
- 同一轮次的 ALang Test Suite 轮与 Single-Worker 轮中该测试通过。同一棵树在 Linux 上的全量轮
  （七个模式轮）与 macOS 上的聚焦轮中未出现。

## 崩溃点

该构建不产生 PDB。用 `dumpbin` 定位：故障指令在 `al.exe` 中的 RVA 为 `0x11C83F`，所在函数的
RVA 范围为 `0x11C828` 到 `0x11C856`。调用链上另外四个返回地址所在的函数 RVA 范围为
`0x11D0A0` 到 `0x11D674`、`0x11AD70` 到 `0x11B5AD`、`0x11BA40` 到 `0x11BA8E`、
`0x120080` 到 `0x1203AF`，同属一个编译单元的代码区间。

故障函数的反汇编：

```
call  0x14011C110            ; 返回一个对象指针
mov   rbx, rax
test  rax, rax
je    ...
mov   eax, dword ptr [rax]   ; 崩溃：读对象头部的引用计数与标志字
bt    eax, 1Eh               ; 测试第 30 位，即 kInternedFlag
jb    ...
mov   ecx, dword ptr [全局变量]
mov   rax, gs:[58h]          ; 访问线程局部存储
```

崩溃指令读取一个字符串对象头部的引用计数与标志字，用于判断该字符串是否为驻留字符串；该字符串
所在的内存此时已不可读。

这段指令序列与 `lang/c/vm/gc_destroy.cc` 中 `ReleaseChildSlot` 的形状一致：先调用 `Slot::GcPtr()`
取子槽指向的对象头，判空后用 `IsInterned` 读引用计数与标志字的第 30 位，再访问线程局部变量
`GcCollector::t_endSweepDeadSet`。该定位依据是指令形状的比对，没有符号确认；调用链上的另外四帧
落在同一编译单元的销毁级联里。

## 根因方向（未定论）

正在销毁的对象带有一个指向已释放字符串的子槽：`ReleaseChildSlot` 在释放该子槽的引用时读到已经
不可访问的字符串。也就是这个字符串槽的引用在别处已经被释放过（重复释放），或者该槽被复制到这个
对象时没有增加引用计数。该工作负载覆盖深层返回链、逃逸闭包、被遗弃后由饥饿阀完成的协程、异常值
与临时迭代器；Forced-Parallel 轮下这些对象在多个工作线程之间交接。候选面是协程帧或其槽数组在
工作线程之间交接时的引用计数交接。#445 修复过同一调度模式下提前释放协程帧的问题，本单是否同族
尚未验证。

## 复现命令（Windows 主机）

```
cd <checkout>
set AL_RC_MECHANICS_CHILD=1
set AL_CO_MN=2
output\bin\al.exe tests\gc\test_gc_vm_mechanics_rc.al
```

复现率尚未测得：全量轮中该子进程每个模式轮运行一次，本次只在一个 Forced-Parallel 轮出现。

## 下一步

1. 在 Windows 主机上循环运行上述命令并累计非零退出次数，取得复现率；输出写入文件后再读取。
2. 打开 `AL_DEAD_REF=1`（release 构建的死引用哨兵）与 `AL_REF_REC` 复跑，尝试在释放已释放
   对象的当场取得归属链，而不是等到访问时崩溃。
3. 需要一份能复现的带符号构建（Windows 带调试信息的构建，或在 macOS 或 Linux 的 sanitizer
   构建下复现同一工作负载）才能取得符号化调用栈。

## 探针记录（2026-12-24，macOS arm64，ASan 构建）

套件外以 `AL_RC_MECHANICS_CHILD=1 AL_CO_MN=2` 连续 200 次直跑同一子进程工作负载
（ASan 构建，detect_leaks=0）：零崩溃、零 sanitizer 报告。未在 macOS 复现，与三平台画像一致
（Windows 专属面，或时序窗口在 macOS 的 ASan 下未命中）。

## 探针记录（2026-12-26，Windows 主机，树 253d250df，带符号 Release 构建）

按本单取证清单第 3 步完成带符号构建（build-sym，/Zi + /DEBUG，收集
output-sym/bin 含 PDB 与全部模块 DLL），`AL_CO_MN=2` 直跑
test_gc_vm_mechanics_rc 连续 100 次：零崩溃、零非零退出（NO-CRASH-100）。
立案时的单次 ACCESS_VIOLATION 未复现；崩溃点所在的操作面与本窗口内落库的
temp-root 移除 no-op 契约修正与就绪队列身份 erase（#552 修正批次）重叠，属
销毁级联/引用交接的候选面。窗口未重开，维持 open 观察项：随下次 Windows
全量轮（Forced-Parallel 模式照常行使该工作负载）继续累计；若再崩溃，带符号
构建已就绪，崩溃报告器的 PDB 符号化栈可直接定位（勿再依赖 dumpbin RVA 比对）。

## 2026-12-28 负样本追加

stdin 修复批次后的两轮 Windows 全量套件（含 gc 类目全部用例 × 默认/Single-Worker/
Forced-Parallel/Stress 四轮）全绿，vm-mechanics-rc 子进程无 AV（累计多轮 FP 负样本）。
本单维持 open（需要复现才能定位；带符号构建与 output-sym 就绪）。

## 2026-12-29 捕获（stderr 取证镜像首例命中，形态定性）

Windows 验证环境（验证树，c7ac714d，release）按工单复现命令循环
40 次（AL_RC_MECHANICS_CHILD=1 AL_CO_MN=2 AL_DEAD_REF=1），命中 2 例（31/40、38/40，
复现率 5%），均为**同一确定性签名**：

1. 崩溃前一行：`[SLABBAD] foreign free: ptr=... size=1688 bucket=9 foundIn=-1`
   —— slab 簿记对一次 free 调用找不到属主页（外来释放），块大小 1688 字节、桶 9。
2. 紧接 ACCESS_VIOLATION（0xC0000005，faulting addr=0x0），RBX 恰为该外来释放指针
   —— 对外来释放块的解引用即崩。
3. 两例 RIP 与栈完全同形（模块基址不同、偏移一致）：#0=al+0x11924B，#2=+0x11D272，
   #3=+0x11DB64，#4=+0x1A8DE，#5=+0x247B5，#6=+0x10169，#7=+0x12F258，#8=+0x174EB8
   （release 无 PDB，符号化待带符号构建）。
4. minidump 双份落在验证树根（al_crash_20261229_003409_22304.dmp / _004022_14996.dmp，
   各约 26 MB，未随工单归档）。取证文本曾以 issue_563_hunt563_31.log 与 issue_563_hunt563_38.log 随工单存档，2026-12-30 审计验收时按原始日志不随仓库的规则移除，决定性行保留在本单正文中。

1688 字节 = 桶 9 的固定尺寸类，候选为 VM 核心状态结构（Vm/解释器帧族）。带符号
debug 构建复现同一负载即可取得符号栈，定位外来释放点。

## 2026-12-29 根因窗口（符号化栈 + 仪器语义更正）

### 仪器语义更正

`[SLABBAD] foreign free` 之后的空指针写是 memdbg 的**故意中止**（检测命中即
`*(volatile int*)0=0`，见 memdbg.cc free 所有权走查尾部）——release 的两例"崩溃"
实为外来释放仪器按设计处决了一次真实命中，而非撞出的 AV。该走查运行于
MemDebugOn（AL_DEAD_REF=1 开启），RWDI/debug/ASan 环境差异由此解释：
ASan 构建替换 slab 分配器 → 缺陷结构性不可复现（0/20）；debug 0/40；RWDI（O2
+符号，slab 与仪器活跃）1/40 命中**真 AV**。

### 符号化栈（RWDI 构建，al.pdb 随二进制收集，build.ps1 -S 新特性）

```
#0  lang::vm::(anonymous)::ReleaseChildSlot +0x3f          ← AV（堆地址解引用）
#2  lang::vm::GcCollector::UnrefChildSlots +0x2f8
#3  lang::vm::GcCollector::DrainDeferredDestroys +0x381
#4  lang::vm::GcCollector::DrainPipelinesToFixpoint +0x20
#5  lang::vm::GcCollector::DrainOnlyRound +0x1ba
#6  VM::MnEnterSafepointIfRequested lambda_2
#8  VM::MnWorkerLoop +0x308（M:N worker 线程）
```

### 机制窗口

deferred-destroy drain 的内联腿对条目 h 走 UnrefChildSlots：h 的守卫链
（drainSeen 去重、sweptSet 跳过、代际带、rc!=0）全部验证的是 **h 自身**，
而其子槽指向的子对象可能已被**同一 drain 的前序级联消费**——前序条目 P1 的
解引用把共享子 C 的 rc 打到 0 并入队（内存尚在），后序条目 P2 的
ReleaseChildSlot 对 C 再次解引用（t_endSweepDeadSet 只含本轮 sweepBuffer_ 的
成员，drain 自己的级联不入集）→ 欠额解引用/重入已释放内存。release 面的
foreign free 亦同窗：错配后的指针以合法桶尺寸走 slab 释放路径，所有权走查
找不到属主页。

### 修复方向（下一步会话的具体事项）

drain 自身的级联消费必须并入 ReleaseChildSlot 查询的 dead-set：条目
FreeObject 后将 h 加入 sweptSet，且级联中 rc 打零并入队的子对象同样记账
（或 UnrefChildSlots 的 drain 形态带 per-drain 已消费子集合）。多 pass
收敛（DrainPipelinesToFixpoint）的跨 pass 复用同一 set 亦需覆盖。

### 状态

复现命令、复现率、符号化栈、机制窗口齐备；修复实现与验证为下一会话首项。
取证文本曾随工单存档为 issue_563_rwdi563_35.log（前序 issue_563_hunt563_31/38.log
为 release 面）。minidump 与 rwdi 崩溃转储留在验证树根，未归档。

## 2026-12-29 修复落地

DrainDeferredDestroys 的释放 dead-set 改为收集器持有的 drainConsumed_：
吸收调用方已安装的 freed 集（EndSweep 的 sweepBuffer_ / 显式 collect 的
toFree），随 drain 级联增长（每个条目 FreeObject 后并入、级联新入队的
子对象即时并入），跨 fixpoint 多 pass 累积；直调返回时按旧契约清空指针。
共享子对象被前序级联消费后，后序条目的 ReleaseChildSlot 经
t_endSweepDeadSet 命中即退化为清槽，欠额解引用/重入释放内存的窗口关闭。

验证：macOS gc 全量轮（475/475 ×2、mem suite 133/95/94 全绿）；Windows
RWDI 复现负载修复前 1/40 崩溃、修复后 60/60 全净（[SLABBAD]/[CRASH]/
[SLABDEAD] 零命中）。
