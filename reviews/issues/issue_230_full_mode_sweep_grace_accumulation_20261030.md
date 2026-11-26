# Issue #230 — [运行时 GC/中] FULL 模式 sweep 的 grace 对象未回收驻留：graced 对象跨轮累积不释放，轮末 live 线性爬升

- **分类**: 运行时（GC 的 FULL mark-sweep 模式，sweep grace/deferred-destroy 路径）。报告类型为缺陷
- **风险**: **中**。FULL 模式专用路径：churn（反复创建并丢弃对象）负载下每轮 ~2400 个 graced 对象只标记不释放，轮末 live 以恒定速率线性上升直到进程退出。生产默认的 cycle 模式不受影响，cycle 门禁下 mem_suite 29/29 全绿。受影响的是 AL_GC_FULL=1 的用户与 FULL 的 A/B（对照测试）门禁
- **日期**: 2026-10-30
- **状态**: resolved（2026-10-30，`41acc497`）。根因已确认并完成修复：keep 印记与 pending-pin 标志位发生位碰撞

## 根因（定案）

FULL 扫描把 KeepAlive 的裁定结果缓存为 `sweepGrace = kSweepGraceKeep(100 = 0x64)`，而 0x64
的位组合包含 kPendingPinFlag(0x20) 所在的位，同一个字段承载两种语义。被印记者（graced 容器
wrapper 的 listData 数据结构）随后在其 wrapper 死亡时走 `DeferDataChildRelease`：
`fetch_or(kPendingPinFlag)` 发现该位已经置起，去重逻辑提前返回，释放条目从未入队；
被延迟的 pin 条目一直悬置（rc 固定为 1），而裁定循环以 `grace >= 100` 静默跳过该对象，
每轮如此，永不释放。
嵌套容器 churn 每个迭代漏掉一整个由 21 个对象组成的成环结构：wrapper 正常回收，
只有数据结构未回收驻留（`[LEAKSTATE] 38080 × rc=1 grace=0x64`；`[GCROUND] freedTotal/rc0/rc>0/kept/ambig 全程恒 0`，
静默跳过的对象不进任何计数，这正是"grace 兑现缺失"观测的成因）。drain（排空待销毁队列）
每轮只放行 ~119 个外层列表：其 wrapper 被 HeapFrame 槽 mark，从未被印记，defers 路径正常。

定向排查链条（临时探针，均已移除）：`AL_LEAK_HOLDER` 反向持有链显示顶层全部为
`noHeapHolder|t6`（mainCoro 的 HeapFrame C++ 根）；`[KEEPWIPE]` 记录 38,080 次印记命中、
来自单一 parent 地址（slab 槽位复用）、`pend=0`（印记时刻队列中没有待处理条目）；
唯一写入方因此锁定为 `KeepDataChildrenAlive` 中裁定 KeepAlive 的 `store(100)`；
`[DRAINDIAG]` won=119/lost=0 说明丢失的条目根本不在队列里。

## 修复（`41acc497`）

1. grace 计数器收窄至 bit 0..1（`kSweepGraceCounterMask`，值域 0..2：grace 递增到 2 即停，
   不会再出现更高值，与任何标志位都不重叠）。
2. keep 印记改用专用位 `kSweepKeepFlag`(bit 8)（高于全部标志位），印记与清除都改为保留
   标志位的写法（`fetch_or` / 掩码 `fetch_and`）：marked 分支的 store(0) 与孤儿重置的
   store(0) 不再连带抹掉 kPendingPinFlag/kPendingRegFlag/kModuleNsFlag。
3. `GcUnrefImpl` 的推测性销毁认领位在存活递减时无条件清除：原先的 `SweepInProgress` 复检，
   如果在认领置位与复检之间恰好一轮结束，认领位会永久残留，污染后续所有 cycle 轮的
   环结构安全检查：一个被污染的幸存对象会让之后每一轮把整个环结构放弃回收（与 #206 同族）。

## 验证

- FULL 门禁下 mem_rc_grow_drop：monitor 判定由 FAIL_LEAK 转为 PASS。mb_nested 复现场景的
  轮末 live 从 42,177（每轮 +2370）收敛到 ~7,300 的平台，与 cycle 门禁下的 7,291 一致；
  graced 每轮 2×：wrapper 与数据结构都进入 grace 计数，即正常路径。
- 立案时判为失败的其余两个场景复验：mem_rc_intrinsic_churn 为 PASS，
  mem_gc_cycle_string_leaves 为 PASS（FULL 门禁 monitor，三个场景全部通过）。
- mem_suite cycle 门禁 29/29；tests `--only gc` 44/44 × 3 轮，含
  test_gc_root_anchor_census 的先失败后通过看护。

## 观测行为（实测，ASan 构建，AL_GC_FULL=1）

mem_rc_grow_drop（cycle 门禁下同场景 29/29 全绿，FULL 门禁下持续爬升）：

- 轮末 live（[GCSTATS]，每轮采样）尾段呈精确等差爬升：3493 → 6467 → 8828 →
  … → 42162（每轮 +2370±30，17 轮没有一次回落）；
- [GCROUND] 尾段每轮 `graced=2360/2400/2380`，而 `freedTotal=0 rc0=0
  rc>0=0 kept=0 ambig=0` 全程始终为 0：graced 对象既未计入释放，也没有在下一轮
  完成释放（freedTotal 没有一轮非零），与轮末 live 每轮 +2400 的爬升吻合；
- mem_gc_cycle_string_leaves 呈相同形态：轮末 live 3691 → 152718 单调爬升
  （每轮 +10~13k）；mem_rc_intrinsic_churn 同样判为 FAIL_LEAK。

## 根因方向

FULL `Collect()` 的 sweep 对判死对象发放 grace（deferred destroy，与 #221 中
EndSweep deferred-destroy 属于同族路径）。churn 负载下 grace 承诺的后续释放始终没有
到达执行点：graced 集合跨轮只增不减，轮末 live 计数包含全部累积的 graced 对象。
当时的怀疑方向有两个：(a) grace 队列在下一轮没有被处理掉，或对象被重新打标；
(b) EndSweep 的延迟析构与 freedTotal 记账脱节，即销毁执行了但注册表/live 计数没有回收。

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

cycle 门禁的标定指标（轮末 live 包络，以及 running-max novelty，即相对历史最大值的
增量）对这种形态给出 FAIL 是成立的判定：每一轮都创出轮末 live 的新高、从不回落，
即"仅由进程退出释放的单调工作集增长"。旧判据看的是 ALLOC_TRACE 尾部 dip（回落段）
的斜率，在"无 dip"的序列上会走 "too few sweep dips → PASS" 分支，对 FULL 门禁下的
这种形态从来没有有效的判读。
