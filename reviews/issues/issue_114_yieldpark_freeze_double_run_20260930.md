# Issue #114 — [协程/高] yieldParked 冻结阀门释放与观察者驱动竞态 → double-run 守卫 abort（#111 修复回归面）

- **分类**: 协程运行时（M:N 调度器 / 所有权 CAS，与 #107 同族）
- **风险**: **高**（进程 SIGABRT 无兜底；但低频——default 模式 ~12%/run，无需 stress）
- **日期**: 2026-09-30
- **状态**: resolved（2026-10-01 修复闭环，`tofix_issue_114_resolved.md`；根因与 #107 同族——入队路径缺失 parkTeardown 握手，阀门非根因本体）
- **引入提交**: `48228524`（yield-parked 所有权规则：refcount>=2 冻结 + kYieldParkFreezeMs 阀门 + 阻塞泵释放）

## 现象与 A/B 判决

`tests/coroutine/test_co_yieldpark_wedge.al`（yield 停泊观察链 20 深 × 40 轮 + 定时器闭包 +
select churn）default 模式随机 SIGABRT：

| 构建 | 结果 |
|---|---|
| `61e0880c`（48228524^，楔死修复前） | **0/30**（default ×20 + 单worker+stress ×10） |
| `35aa2918^`（pre109） | 0/10（default） |
| `48228524..`（当前） | **5/40**（default，12.5%）+ 2/144（6 模式矩阵：default、jit0+stress 各 1） |

## 守卫转储（两次独立命中）

```
FATAL [vm.cc:20325 RunCoroSlice] double-run detected hf=0xcb499ac08 id=516 state=4 stack=0
  depth=2 lastRunner=3 schedOwned=1 entryThreadPar=1 tid=0x16dc9b000 currCoro=0
FATAL [vm.cc:20325 RunCoroSlice] double-run detected hf=0x8be975a08 id=177 state=4 stack=0
  depth=0 lastRunner=5 schedOwned=1 entryThreadPar=1 tid=0x16b4e7000 currCoro=0
```

特征：`state=4` + `stack=0`（栈已换出的停泊帧）、`lastRunner` 与命中线程不同、`currCoro=0`
——第二 runner 进入时首 runner 仍持有该帧。与 #107 转储（state=2/SUSPENDED、stress-only）
不同：**无 stress 即命中、帧处于换出停泊态**。

## 根因方向（供排查）

阀门/阻塞泵两类释放路径与轮转派发的竞窗：kYieldParkFreezeMs 到期释放"持有但未观察"的
yield-parked 帧（或 BLOCKED 泵目标立即派发）与观察者经 HandleCoroMethod/泵驱动同一帧并发
——释放后帧重入 readyQueue_ 与观察者驱动互相竞争，所有权 CAS（READY/SUSPENDED → RUNNING）
被绕过。#107 列出的候选 1（c4897bb1 后 currentCoro_ 恢复语义）同样适用于本形状。

## 复现

```bash
for i in $(seq 1 40); do output/bin/al tests/coroutine/test_co_yieldpark_wedge.al; done
# ~12% 概率 SIGABRT(134)，AL_VM_WATCHDOG=on 抓转储
```

## 复现用例

- **驱动**（2026-10-05 整改移除）：原
  `tests/coroutine/scheduler_probes/probe_double_run_hunt.al` —— 循环跑 wedge 形状守卫
  N 次子进程并统计 abort 命中（`double-run detected` / `[ABORT]` 签名），支持
  parallel/single/stress/single+stress 四模式参数。红方修复后该驱动须三模式全 0 命中。
  套件不收集探针且其看护职责由守卫承担，随测试卫生批次移除；等价验证 =
  `output/bin/al tests/coroutine/test_co_yieldpark_wedge.al` × 3 轮（default/单worker/stress）。
- **守卫**：`tests/coroutine/test_co_yieldpark_wedge.al`（原名
  `test_co_yieldpark_wedge_repro.al`，套件三轮常驻；default 模式
  ~12%/run，`AL_VM_WATCHDOG=on` 抓转储）。
- 注意：命中率随机（本次复核轮 0/40 也属正常分布），判定以多轮聚合为准。
