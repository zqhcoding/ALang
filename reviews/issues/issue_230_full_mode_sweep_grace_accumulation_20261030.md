# Issue #230 — [运行时 GC/中] FULL 模式 sweep grace 滞留：graced 对象跨轮累积不释放，轮末 live 线性爬升

- **分类**: 运行时（GC × FULL mark-sweep × sweep grace/deferred-destroy）——缺陷
- **风险**: **中**（FULL 模式专用路径：churn 负载下每轮 ~2400 个 graced 对象只标记不释放，轮末 live 以恒定速率线性爬升至退出；生产默认 cycle 模式不受影响——cycle 门 mem_suite 29/29 全绿。影响 AL_GC_FULL=1 用户与 FULL A/B 门禁）
- **日期**: 2026-10-30
- **状态**: open（由 cycle 门判定标定的 FULL A/B 揭露；本批 VM 改动未触碰 Collect/EndSweep/grace 路径——旧 monitor 对无 dip 序列的 "too few sweep dips" PASS 分支盲过，属旧判据盲区暴露而非回归；基线 worktree 复测待跑）

## 观测行为（实测，ASan 构建，AL_GC_FULL=1）

mem_rc_grow_drop（cycle 门同场景 29/29 全绿，FULL 门下爬升）：

- 轮末 live（[GCSTATS]，每轮采样）尾段精确等差爬升：3493 → 6467 → 8828 →
  … → 42162（+2370±30/轮，17 轮无一回落）；
- [GCROUND] 尾段每轮 `graced=2360/2400/2380`，而 `freedTotal=0 rc0=0
  rc>0=0 kept=0 ambig=0` 全程恒 0——graced 对象既未计入释放、也未在下一轮
  兑现释放（freedTotal 无一轮非零），与轮末 live 的 +2400/轮 爬升吻合；
- mem_gc_cycle_string_leaves 同形态：轮末 live 3691 → 152718 单调爬升
  （+10~13k/轮）；mem_rc_intrinsic_churn 同判 FAIL_LEAK。

## 根因方向

FULL `Collect()` 的 sweep 对判死对象发放 grace（deferred destroy，#221
EndSweep deferred-destroy 同族路径），churn 负载下 grace 的兑现点未到达：
graced 集合跨轮只增不减，轮末 live 计数含全部累积 graced 对象。方向：
(a) grace 队列在下一轮的清偿缺失/被重打标；(b) EndSweep 延迟析构与
freedTotal 记账脱节（销毁执行了但注册表/live 计数未回收）。

## 复现命令

```bash
AL_GC_FULL=1 ASAN_OPTIONS=quarantine_size_mb=32 AL_CO_MN=1 AL_CO_MAXPROCS=1 \
  AL_GC_THRESHOLD=5000 AL_GC_STATS=1 AL_MEM_SUITE_CHURN_ITERS=60 \
  timeout 200 output/bin/al tests/gc/mem_suite/src/mem_rc_grow_drop.al 2>&1 |
  grep -oE "live=[0-9]+|graced=[0-9]+ freedTotal=[0-9]+"
# 轮末 live 等差爬升；graced 每轮 ~2400 而 freedTotal 恒 0
# monitor 判定（轮末 live 包络 / running-max novelty）：
#   AL_GC_FULL=1 ... output/bin/al tests/gc/mem_suite/mem_monitor.al \
#     --verdict-mode asan --label full_gd --interval 0.002 -- \
#     output/bin/al tests/gc/mem_suite/src/mem_rc_grow_drop.al
```

## 判据语义说明

cycle 门标定（轮末 live 包络 / running-max novelty）对该形态的 FAIL 是
诚实判定：每轮都创轮末新高、从不回落，即"仅由进程退出释放的单调工作集
增长"。旧判据（ALLOC_TRACE 尾部 dip 斜率）在"无 dip"序列上走
"too few sweep dips → PASS" 分支，对 FULL 门的该形态从未有过判读力。
