# Issue #114: [协程/高] yieldParked 冻结阀门释放与观察者驱动竞争，触发 double-run 守卫 abort（#111 修复引入的回归）

- **分类**: 协程运行时（M:N 调度器 / 所有权 CAS，与 #107 同族）
- **风险**: 高（进程直接 SIGABRT，没有拦截处理；但发生频率低：default 模式每次运行约 ~12%，无需 stress 压力测试）
- **日期**: 2026-09-30
- **状态**: resolved（2026-10-01 修复完成并验证，见 `tofix_issue_114_resolved.md`。根因与 #107 同族：入队路径缺少 parkTeardown 握手，冻结阀门本身不是根因）
- **引入提交**: `48228524`（yield-parked 所有权规则：refcount>=2 时冻结，另有 kYieldParkFreezeMs 超时阀门与阻塞泵释放两条路径）

## 现象与 A/B 判决

`tests/coroutine/test_co_yieldpark_wedge.al`（yield 停泊观察链 20 深 × 40 轮，加定时器闭包与
select churn（反复创建并丢弃通道对象））在 default 模式下随机出现 SIGABRT：

| 构建 | 结果 |
|---|---|
| `61e0880c`（48228524^，楔死修复前） | 0/30（default ×20 + 单worker+stress ×10） |
| `35aa2918^`（pre109） | 0/10（default） |
| `48228524..`（当前） | 5/40（default，12.5%）+ 2/144（6 模式矩阵：default、jit0+stress 各 1） |

## 守卫转储（两次独立命中）

```
FATAL [vm.cc:20325 RunCoroSlice] double-run detected hf=0xcb499ac08 id=516 state=4 stack=0
  depth=2 lastRunner=3 schedOwned=1 entryThreadPar=1 tid=0x16dc9b000 currCoro=0
FATAL [vm.cc:20325 RunCoroSlice] double-run detected hf=0x8be975a08 id=177 state=4 stack=0
  depth=0 lastRunner=5 schedOwned=1 entryThreadPar=1 tid=0x16b4e7000 currCoro=0
```

特征是 `state=4` 且 `stack=0`（栈已换出的停泊帧）、`lastRunner` 与命中线程不同、`currCoro=0`，
即第二个 runner 进入时第一个 runner 仍持有该帧。这与 #107 的转储（state=2/SUSPENDED、只在
stress 下出现）不同：不开 stress 也会命中，且帧处于换出停泊态。

## 根因方向（供排查）

怀疑点是两类释放路径与轮转派发之间的竞争窗口：kYieldParkFreezeMs 到期后释放"持有但未观察"的
yield-parked 帧（或 BLOCKED 泵目标立即派发）时，观察者可能正经 HandleCoroMethod 或泵驱动同一
帧。释放后帧重新进入 readyQueue_，与观察者驱动互相竞争，所有权 CAS（READY/SUSPENDED →
RUNNING）被绕过。#107 列出的候选 1（c4897bb1 后 currentCoro_ 恢复语义）同样适用于本形状。

## 复现

```bash
for i in $(seq 1 40); do output/bin/al tests/coroutine/test_co_yieldpark_wedge.al; done
# ~12% 概率 SIGABRT(134)，AL_VM_WATCHDOG=on 抓转储
```

## 复现用例

- **驱动**（2026-10-05 整改移除）：原
  `tests/coroutine/scheduler_probes/probe_double_run_hunt.al`，循环以子进程方式跑 wedge 形状守卫
  N 次并统计 abort 命中（`double-run detected` / `[ABORT]` 签名），支持
  parallel/single/stress/single+stress 四模式参数。开发方修复后该驱动须三模式全 0 命中。
  套件不收集探针，其看护职责已由守卫用例承担，故随测试卫生批次移除；等价验证为
  `output/bin/al tests/coroutine/test_co_yieldpark_wedge.al` × 3 轮（default/单worker/stress）。
- **守卫**：`tests/coroutine/test_co_yieldpark_wedge.al`（原名
  `test_co_yieldpark_wedge_repro.al`，套件三轮常驻；default 模式
  ~12%/run，`AL_VM_WATCHDOG=on` 抓转储）。
- 注意：命中率随机（本次复核轮 0/40 也属正常分布），判定以多轮聚合为准。
