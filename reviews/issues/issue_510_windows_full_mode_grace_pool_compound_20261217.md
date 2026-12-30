# 510 — [VM GC/高] Windows 下 FULL 模式 sweep-grace 池按自适应阈值的几何速率膨胀，RSS 持续爬升到退出

- **类别**: GC 行为（Windows FULL mark-sweep 与自适应阈值的复合效应）
- **风险**: 高（长驻 Windows 宿主可能持有数百 MB 悬挂池；mem_suite 的 rc_intrinsic_churn 在 Windows
  判 FAIL_LEAK）
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-26 实测定论：复利形态在当前树不再复现，441 轮 graced=0 且 live/slab
  稳态；残余 string_join 红定性为 verdict 半窗误读设计内相位台阶并已修正，记录见下方解决记录节）

## 实测行为（全部实测，2026-12-17，Windows 主机）

`tests/gc/mem_suite` 的 `rc_intrinsic_churn` 在 Windows 判 FAIL_LEAK（"Memory growing steadily:
2.77 -> 51.22kB/sample"，917 个 RSS 采样，峰值 67.0MB / 基线 15.2MB / 终值 63.6MB）。macOS 同用例
297ms 通过（短进程豁免，RSS 峰值 35.7MB / 基线 23.3MB）。

直接跑子进程（不经 monitor，`AL_GC_MODE=full AL_GC_STATS=1`）在 Windows 复现同样的形状，且加
`AL_CO_MN=1 AL_CO_MAXPROCS=1`（与 run.sh 的单 worker 钉死一致）不改变结论——不是调度器差异：

```
[GCSTATS] live=31393 ... slabPages=111
[GCSTATS] live=61163 ... slabPages=190      # 逐轮翻倍
[GCSTATS] live=120170 ... slabPages=354
[GCSTATS] live=125658 ... slabPages=390
[GCSTATS] live=38335 ...（退出回收后塌缩）
```

对应 GCROUND：`freedTotal=0 rc0=0 rc>0=0 graced=46608/38320/0`，rcFreed=36127/70940/105870/80784。

macOS 对照（同用例同环境）：75 轮，round_live 首段 ~11k、中段 ~1.6k、尾段 ~14k 稳态平台（不翻倍），
最后一轮塌缩到 1455；每轮间隔 rcFreed≈14.5k；graced 每轮 5.5k/1.4k/0。slabPages=106。

两平台池构成比例一致（obj≈20%、list≈30%、dict≈2.5%、str≈49%），Windows 规模约 7 倍。

## 根因方向

1. FULL mark-sweep 的 sweep-grace 规则（`lang/c/vm/gc_full.cc`）：未标记且 rc>0 的对象不回收，
   给两轮宽限——防"标记根看不见的 C++ 持有者"的 premature-sweep UAF。Windows 上每轮有 3.8-4.6 万
   个"已丢弃但 rc 仍 >0"的工作负载对象落入宽限池（rcFreed 同时在大量释放，说明 RC 主路径在工作，
   但被宽限的那部分占挤了本轮的释放量）。
2. 自适应阈值以 `liveCount × 2` 定下一轮触发量（`GcCollector::AdjustThreshold`，上限 4M）。宽限池
   计入 liveCount，于是"轮间隔 ≈ 池大小 × 2"，池在轮间按几何速率复利膨胀（实测逐轮 ×2，被 4M
   上限与用例结束截断）。macOS 上宽限占比低（~25-50%），轮间隔与池达到稳态均衡不发散。
3. 待查明的问题：为什么 Windows 上同一工作负载的"已丢弃对象在轮时刻 rc 仍 >0"占比远高于 macOS。
   候选持有者：候选/紫色缓冲的收集器 pin（`GcHookPurpleDecrement`/`GcHookClaimCandidateFloor`，
   pin 让对象 rc 读数 >0 且 pin 是标记根看不见的 C++ 内存）、共享 temp-root 登记簿、或 pin 记账在
   Windows 路径上的竞争。需要用 `AL_SWEEPLIVE_ECHO` + MemDebug 在 Windows 上对宽限对象取持有者
   画像（SWEEPLIVE 记录含 cls/rc，ref-rec 环可回放获取来源）。

退出时全池塌缩（live → 1.4k-38k）说明不是泄漏；但轮间复利意味着长驻 Windows 宿主的池会涨到
gcMaxThreshold_ 对应的量级（数百 MB RSS），FAIL_LEAK 的"not stabilizing"判词对长驻宿主成立。

## 影响

- Windows 的 `gc/mem_suite`（rc_intrinsic_churn，预计同族的 string_join、rc_grow_drop 等
  高频候选产生用例）持续 FAIL_LEAK。
- 长驻 Windows 宿主的内存驻留量不可预期。

## 复现命令（Windows 主机）

```
$env:AL_GC_MODE='full'; $env:AL_GC_STATS='1'
& output\bin\al.exe tests\gc\mem_suite\src\mem_rc_intrinsic_churn.al 2> rcstats.log
# 看 rcstats.log 尾部 [GCSTATS] live= 逐轮翻倍与 [GCROUND] graced= 大额、freedTotal=0
```

## 下一步

1. Windows 上以 MemDebug + SWEEPLIVE 取宽限对象的持有者画像，确认 rc>0 的来源（pin/temp-root/
   其他）。
2. 依画像修 pin 记账或排空节奏（Windows 特有路径）。
3. 若确认修复面在自适应阈值（池计入 liveCount 的复利），评估把 `AdjustThreshold` 的基数改为
   真实工作负载存活量（扣除收集器自身 pin）对基准套件的影响后再动。

## 第 1 步取证完成（2026-12-23，Windows 主机，MemDebug + SWEEPLIVE 持有者画像）

`AL_GC_MODE=full AL_GC_STATS=1 AL_MEM_DEBUG=1 AL_SWEEPLIVE_ECHO=20 AL_SWEEPLIVE_SCAN=1`
直跑 `mem_rc_intrinsic_churn.al`（7362c75d3 构建），持有者岛扫描给出决定性画像：

```
[SWEEPLIVE] obj=... type=0 cls=list count=1
[SWEEPLIVE-SCAN] level=0 node=...(list) <- holder=000002B420C99D10 type=2 cls=Dict rc=0 marked=0 path=victim edge=entry[7].value
[SWEEPLIVE-SCAN] level=1 node=000002B420C99D10 (Dict, path=entry[7].value) EXTERNAL: no GC-object holder - the reference lives in C++ memory outside every traced surface
[SWEEPLIVE-SCAN] slab scan: 2 hit(s) for 000002B420C99D10
```

- 宽限池对象的持有者是工作负载 `BuildNested` 的字典（`d = {}` + `d["k"+j] = [j, str(j)]`
  × 8，entry[4..7].value 与 8 键形态吻合）：list 的 rc>0 来自字典槽位。
- 该字典自身 rc=0、marked=0、无任何被追踪的 GC 持有者——引用活在 GC 追踪面之外的 C++
  内存里；raw mem 扫描在其地址上命中 2 处 slab 残迹（mem scan 的 /proc/self/maps 段在
  Windows 不可用，指针级归因到此为止）。
- live 曲线（GCSTATS）：91669 → 75004 → 73285 → 71620 → 76604 → 127707 → 186985 → 62368
  （退出塌缩）——中段逐轮翻倍，与"宽限池计入 liveCount 的自适应阈值复利"一致。

结论：Windows 上每轮有一批"字典已被回收视图判死、但其槽位引用的 list 仍 rc>0"的对象
落入宽限池，且字典指针残迹指向一个未被追踪的 C++ 持有面（候选：裸指针持有未 GcRef 的
字典——#171/#187/#188 家族的镜像形态；或 freelist 残迹被 raw 扫描误判）。下一步：在
macOS 上跑同一 SWEEPLIVE 画像对照（若 macOS 同样 EXTERNAL 则差异在数量而非来源；若
macOS 无 EXTERNAL 则锁 Windows 特有路径），再循裸指针持有面定位。

状态维持 open：第 1 步完成，第 2 步（持有面定位）继续。

## 解决记录（2026-12-26，树 6910bf7d1 实测，Windows 主机）

复利形态不再复现。`mem_gc_string_join.al` 直跑（AL_GC_MODE=full AL_GC_STATS=1，
AL_SWEEPLIVE_ECHO=40，含与不含 AL_CO_MN=1 两次）：441 个 GCROUND 全部
`graced=0 kept=0`（修复前画像 graced=46608/38320/0）；live 振荡 7k-36k 后稳态平台，
slabPages 稳定在 330 不再逐轮翻倍；退出塌缩正常。套件侧 rc_intrinsic_churn 与全部
29 项检查在 Windows 全量轮通过（修复前判负的正是本单）。2026-12-17 立案时的
"已丢弃对象轮时刻 rc>0"群体在此窗口内已不存在；按时间线，同窗口落库的 #552 批次
（temp-root 登记簿全模式 pin + 就绪队列 swap-remove 改身份 erase——后者的六处
清理循环竞争正是"队列残留帧悬挂临时对象"的机制面）与本单候选方向 3 的
"pin 记账竞争"高度重叠，具体归因以审计方复核为准，本记录只固定实测行为。

残余红另案定性：本单立案后窗口内 string_join 的 FAIL_LEAK 是 verdict 半窗误读
设计内两阶段用例的相位切换 carve 台阶（轨迹实测 42MB 平台→40ms 台阶→130MB
平台稳定，非连续增长）——`mem_monitor.al` 两处判负分支增加 final-8% 短尾窗
复检（真实泄漏短窗仍爬升，收敛爆发短窗平坦），Windows 29/29 与 macOS 30/30
复跑全绿，无误判翻转。
