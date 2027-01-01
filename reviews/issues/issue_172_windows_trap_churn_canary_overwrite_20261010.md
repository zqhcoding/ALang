# #172: [gc 现场排查工具] Windows TRAP=1 churn（反复创建并丢弃对象）金丝雀捕获槽位覆写 + 后续 AV（access violation，访问违例）

- **分类**: VM/GC 内存安全（Windows 专属）× 现场排查工具
- **风险**: 高。金丝雀的输出证明确实存在越界写；trap 工具在 Windows 上不可用
- **日期**: 2026-10-10
- **状态**: open（待实机复核 Windows 行为：在 W2 验证上直接运行现场排查捕获，复现命令已中立化；与 #141 野写追猎疑似同族）

## 现象（Windows 主机，TRAP=1 + AL_GC_THRESHOLD=1，tests/gc/test_gc_slab_trap_churn.al）

```
[SLABTRAP] page not fully accounted, protection skipped (live/re-allocated slots
  or premature free): bucket=0 page=0000023CD77E0000 accounted=281~303/1023   × 16+ 行
[SLABCANARY] slot 0000023CD77DFFF0 bucket 0 qword 2 overwritten
  [+08] 5afec0debaadf00d (canary)
  [+16] 5afec0debaadf00d (canary)
  [+24] 5afec0debaadf0d2        ← 覆写值（非金丝雀）
  [+32..+56] 5afec0debaadf00d (canary)
[CRASH] 0xC0000005 ACCESS_VIOLATION（write, faulting addr 0x0；RDI=R14=canary 值，
  RIP 落在 al.exe 映像内 +0xF4E30）
```

- #168 修复的"保护前存在性核验"正确工作（大量 page not fully accounted → 跳过保护），
  随后金丝雀捕获一个真实槽位覆写。现场排查工具按设计工作。
- 覆写值 `5afec0debaadf0d2` 与金丝雀值只差尾字节（0x0d vs 0x00）：要么写入方
  写入了一个与金丝雀高度相似的值，要么金丝雀槽位被相邻写越界 8 字节击中。
- #141（FA 野写追猎）的金丝雀已捕获毒值 Free 指纹，证实存在独立写者。本例是
  Windows 上 churn 场景的第二个捕获点：疑似同族（陈旧写或野写），也可能是
  Windows 侧 trap 机制自身损坏（VirtualProtect 粒度或跨页槽位）。需要甄别。

## 复现

```
ssh <windows-host>
cd /d <checkout>
set AL_SLAB_TRAP=1 && set AL_GC_THRESHOLD=1
output\bin\al.exe tests\gc\test_gc_slab_trap_churn.al
```

## 处置方向

1. 甄别覆写来源：是 trap 机制自身（VirtualProtect 调用或对齐问题），还是真实存在的
   陈旧写者（#141 同族）。手段：native 回溯 + 槽位归属分析（trap-churn 语料的分配点映射）。
2. 同一守卫在 macOS 上 6/6 绿，FA soak（长时间浸泡测试）15/15（#168 验收证据）。
   Windows 此前从未跑过 TRAP=1，本单是该平台上的首次暴露。
3. #168 的 macOS 验收维持；Windows trap 问题修复前，#141 的 TRAP soak
   现场排查路径在 Windows 不可用。

## 2026-12-28 实测（Windows 主机，当前 head）

`AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1` 下 `tests/gc/test_gc_slab_trap_churn.al` 连续 5 轮全部
干净通过（rc=0，无 SLABCANARY/TRAP/CRASH 输出）。工单记录的 TRAP=1 churn 金丝雀捕获
槽位覆写形态在当前树未复现（2026-10-10 立单以来的 GC/slab 批次覆盖）。本单维持 open：
金丝雀按设计工作这一点仍然成立，复现需当时的负载形态或新的触发。

## 2026-12-29 复核

验证树 c7ac714d（release）`AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1 AL_SLAB_TRAP_ROUNDS=3`
下 test_gc_slab_trap_churn.al 连续 10 轮全部 PASS（seen=300），槽位覆写形态继续
未复现；金丝雀按设计工作。维持 open。

## 2027-01-01 复核（Windows 构建主机，当前树）

`AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1 AL_SLAB_TRAP_ROUNDS=3` 下 `tests/gc/test_gc_slab_trap_churn.al` 连续 10 轮全部通过
（退出码 0），输出中没有 `SLABCANARY`、`SLABTRAP`、`CRASH` 行。加上 2026-12-28 的 5 轮与 2026-12-29 的 10 轮，立单记录的
槽位覆写形态在三个日期的 25 轮里都没有出现，trap 模式在 Windows 上可以运行。本单维持 open，是否按现象消失处置由审计方裁定。
