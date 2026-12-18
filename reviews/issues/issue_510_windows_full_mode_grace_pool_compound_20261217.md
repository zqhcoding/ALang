# 510 — [VM GC/高] Windows 下 FULL 模式 sweep-grace 池按自适应阈值的几何速率膨胀，RSS 持续爬升到退出

- **类别**: GC 行为（Windows FULL mark-sweep 与自适应阈值的复合效应）
- **风险**: 高（长驻 Windows 宿主可能持有数百 MB 悬挂池；mem_suite 的 rc_intrinsic_churn 在 Windows
  判 FAIL_LEAK）
- **日期**: 2026-12-17
- **状态**: open（2026-12-17 开发方取证立案；未修复）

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
