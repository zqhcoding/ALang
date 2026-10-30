# Issue #230 — [运行时 GC/中] FULL 模式 sweep grace 滞留：graced 对象跨轮累积不释放，轮末 live 线性爬升

- **分类**: 运行时（GC × FULL mark-sweep × sweep grace/deferred-destroy）——缺陷
- **风险**: **中**（FULL 模式专用路径：churn 负载下每轮 ~2400 个 graced 对象只标记不释放，轮末 live 以恒定速率线性爬升至退出；生产默认 cycle 模式不受影响——cycle 门 mem_suite 29/29 全绿。影响 AL_GC_FULL=1 用户与 FULL A/B 门禁）
- **日期**: 2026-10-30
- **状态**: **resolved（2026-10-30，`41acc497`）——根因定案并修复：keep 印记与 pending-pin 标志位碰撞**

## 根因（定案）

FULL 扫描把 KeepAlive 裁定缓存为 `sweepGrace = kSweepGraceKeep(100 = 0x64)`，而 0x64
的位组合**包含 kPendingPinFlag(0x20)**——同一字双语义。被印记者（graced 容器 wrapper 的
listData 数据结构）随后在其 wrapper 死亡时走 `DeferDataChildRelease`：
`fetch_or(kPendingPinFlag)` 发现位已置 → 去重早退，**释放条目从未入队**；延迟 pin 单位
永远悬置（rc 钉在 1），而裁定循环以 `grace >= 100` 静默跳过该对象——每轮如此，永不释放。
嵌套容器 churn 每迭代漏一整个 21 对象岛（wrapper 不滞留，仅数据结构滞留）：
`[LEAKSTATE] 38080 × rc=1 grace=0x64`；`[GCROUND] freedTotal/rc0/rc>0/kept/ambig 全程恒 0`
（静默跳过不进任何计数，这正是"grace 兑现缺失"观测的成因）；drain 每轮只放行 ~119
（外层列表——其 wrapper 被 HeapFrame 槽 mark，从未被印记，defers 正常）。

定向取证链（临时探针，均已移除）：`AL_LEAK_HOLDER` 反向持有链 → 顶层全部为
`noHeapHolder|t6`（mainCoro HeapFrame C++ 根）；`[KEEPWIPE]` 38,080 次印记命中、单一
parent 地址（slab 槽位复用）、`pend=0`（印记时刻无在队条目）→ 唯一写入方为
`KeepDataChildrenAlive`/裁定 KeepAlive 的 `store(100)`；`[DRAINDIAG]` won=119/lost=0 →
被吃条目根本不在队列。

## 修复（`41acc497`）

1. grace 计数器收窄至 bit 0..1（`kSweepGraceCounterMask`，值域 0..2——grace 分支到 2 即停，
   无更高值，与任何标志位零重叠）。
2. keep 印记改为专位 `kSweepKeepFlag`(bit 8)（高于全部标志位），印记/清除全部改为保标志
   （`fetch_or` / 掩码 `fetch_and`）：marked 分支 store(0) 与孤儿重置 store(0) 不再连带抹掉
   kPendingPinFlag/kPendingRegFlag/kModuleNsFlag。
3. `GcUnrefImpl` 的推测性销毁认领在存活递减上**无条件**清除：原 `SweepInProgress` 复检在
   认领置位与复检之间若轮次结束，认领位永久残留，毒化后续所有 cycle 轮的岛安全检查
   （一个被投毒的幸存者使之后每轮整岛弃收——#206 同族）。

## 验证

- FULL 门 mem_rc_grow_drop：monitor 判定 FAIL_LEAK → **PASS**；mb_nested 复现 live
  42,177（+2370/轮）→ 收敛 ~7,300 平台（与 cycle 门 7,291 一致）；graced 每轮 2×
  （wrapper + 数据结构均入 grace 计数，正常路径）。
- 立案时点名红的其余两场景复验：mem_rc_intrinsic_churn → **PASS**、
  mem_gc_cycle_string_leaves → **PASS**（FULL 门 monitor，三场景全绿）。
- mem_suite cycle 门 29/29；tests `--only gc` 44/44 × 3 轮（含 test_gc_root_anchor_census
  先红后绿看护）。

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
