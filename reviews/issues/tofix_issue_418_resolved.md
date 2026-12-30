# tofix_issue_418 — 退出时延迟的数据子对象引用没有排空（#418）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收；守卫普查臂按发现单修复方向 3
  解除 stress 环境跳过）
- **对应缺陷单**: `reviews/issues/issue_418_stress_census_walk_islands_20261130.md`

## 重新定界

发现单把触发条件记为 M:N stress 组合。按当前树实测（macOS arm64，release 构建，6 目录树
10 轮 `for e : fs.walk(BASE)`，`AL_GC_MODE=full`，`AL_GC_LEAKCANARY=1`），逐个环境变量对照，
每次单独设置：

| 环境 | 普查 leak objects |
|---|---|
| 串行 | 0 |
| 仅 `AL_CO_SCHED_STRESS=on` | 0 |
| 仅 `AL_CO_MN=2` | 0 |
| 仅 `AL_GC_THRESHOLD=64` | 197 |
| `AL_CO_MN=2` 加 `AL_GC_THRESHOLD=64` | 197 |
| stress 加 `AL_CO_MN=2`，不设阈值 | 0 |
| stress 加 `AL_GC_THRESHOLD=64` | 210 |

触发条件是低 GC 阈值，与 M:N 迁移无关。

## 根因

容器的数据子对象（`listData` 等）由父对象持有一根真实引用。父对象死亡时不就地释放这根引用，
而是经 `DeferDataChildRelease` 推迟到下一次 `DrainPendingDataReleases`。

进程退出时 `GcCollector::ReleaseAll` 只调用一次 `DrainPendingDataReleases`，随后立即运行普查。
排空过程中被释放的子对象如果自身也是容器，它的销毁又会把下一层子对象的引用推迟到同一条
管线。这一批条目排在本次排空之后，普查之前没有任何代码再排空它们。它们在普查里表现为
`rc=1 margin=1` 的单成员 island。

引用记录（`AL_REF_REC=1 AL_REFNODE_TRACE=List`）与临时日志确认了两点。泄漏的 List 只有
创建时父对象 `SetDataChild` 的一次引用，此后没有任何释放。父对象的 `UnrefChildSlots` 调用了
`DeferDataChildRelease`，调用发生在退出时那次排空的级联之内，排空之后不再有第二次排空。
低阈值下运行期有 GC 轮次，退出时因此有积压条目可排。串行运行没有积压，所有引用在同一次
排空中释放，所以不出现。

发现单 2026-12-16 一节的结论需要更正："多数元组 Object 的死亡路径既没走 SetDataChild
detach 排队、也没走 UnrefChildSlots 排队"不成立。死亡路径完整，缺失的是退出时排空的收敛。

## 修复

- `GcCollector::DrainPipelinesToFixpoint` 的退出条件改为同时检查调用线程的推迟批次
  （`HasPendingDataReleases`），原来只检查 `pendingDataReleases_`。
- `GcCollector::ReleaseAll` 改为循环排空两条推迟管线（数据子对象引用与推迟销毁），直到两条
  都为空。循环没有次数上限：堆已静止，每一轮消费整个待处理列表，新条目只来自本轮引起的
  销毁，最深的一层嵌套对应最后一轮。

## 守卫

- `tests/gc/test_gc_native_pinned_leaks.al`：按发现单修复方向 3 移除普查臂对 stress 环境的
  跳过，GC stress 轮直接执行普查臂。
- 新增 `tests/gc/test_gc_exit_drain_nested_lists.al`：子进程构造两份 40 层嵌套列表，一份中途
  丢弃，一份保留到退出，退出普查必须报告零泄漏。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 修复前，同一个 walk 负载在 `AL_GC_THRESHOLD=64` 下的普查为 `leak objects=197`。
  修复后，在 `AL_GC_THRESHOLD=64`、stress 组合，以及 `AL_GC_MODE` 为 rc、cycle、full 下
  普查均为 `leak objects=0`。
- `test_gc_native_pinned_leaks.al` 移除跳过后在 stress 环境下修复前为
  `leak objects=189 components=189 danglingRoots=134`（rc=1）；修复后在默认环境、stress 环境
  和 `AL_GC_THRESHOLD=16` 下均 PASS。
- `test_gc_exit_drain_nested_lists.al` 修复前为 `leak objects=154 components=2
  islandMembers=154 danglingRoots=2`（rc=1）；修复后在 rc、cycle、full 与 stress 环境下均 PASS。
- 循环加上次数上限 8 轮的中间版本在 30 层嵌套的探针下仍报 35 个泄漏对象，改为无上限循环后
  30 层与 60 层均为 0。

## 审计方验收记录（2026-12-30）

守卫 `tests/gc/test_gc_exit_drain_nested_lists.al`、`tests/gc/test_gc_native_pinned_leaks.al` 直跑通过；ASan 构建下 rc、cycle、full 三种模式均通过，无 AddressSanitizer 报告。
