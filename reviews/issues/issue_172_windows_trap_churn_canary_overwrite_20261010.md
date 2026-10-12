# #172 — [gc 取证工具] Windows TRAP=1 churn 金丝雀捕获槽位覆写 + 后续 AV

- **分类**: VM/GC 内存安全（Windows 专属）× 取证工具
- **风险**: 高（canary 实证真实越界写存在；trap 工具 Windows 面不可用）
- **日期**: 2026-10-10
- **状态**: open（Windows 面待实机复核：W2 门禁直跑取证捕获，复现命令已中立化；与 #141 野写追猎同族候选）

## 现象（win-host，TRAP=1 + AL_GC_THRESHOLD=1，tests/gc/test_gc_slab_trap_churn.al）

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
  随后金丝雀捕获一个真实槽位覆写——**取证工具按设计工作**。
- 覆写值 `5afec0debaadf0d2` 与金丝雀基形仅尾字节差（0x0d vs 0x00）：指向"写入方
  写入了一个与金丝雀高度相似的值"或"金丝雀槽位被相邻写越界 8 字节击中"。
- #141（FA 野写追猎）金丝雀已捕获毒值 Free 指纹，独立写者实锤——本例为 Windows
  churn 面的第二个捕获点，疑似同族（陈旧写/野写），或 Windows 侧 trap 机制自身
  损坏（VirtualProtect 粒度/跨页槽位）——需甄别。

## 复现

```
ssh <windows-host>
cd /d <checkout>
set AL_SLAB_TRAP=1 && set AL_GC_THRESHOLD=1
output\bin\al.exe tests\gc\test_gc_slab_trap_churn.al
```

## 处置方向

1. 甄别覆写来源：trap 机制自身（VirtualProtect 调用面/对齐）vs 真实陈旧写者
   （#141 同族）——native 回溯 + 槽位归属分析（trap-churn 语料的分配点映射）。
2. macOS 面同一守卫 6/6 绿 + FA soak 15/15（#168 验收证据），Windows 面此前从未
   跑过 TRAP=1——本单为该面首次暴露。
3. #168 的 macOS 验收维持；Windows trap 面修复前，#141 的 TRAP soak 取证路径在
   Windows 不可用。
