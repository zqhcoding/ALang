# issue_584: cycle 进程模式下显式 gc.collect("cycle") 不回收不可达环

- **类别**: GC（lang/c/vm/gc_cycle.cc，ExplicitCycleRound）
- **风险**: 高（SPEC 17.2.3 承诺显式环回收在每个模式下收敛；cycle 模式下显式回收报告 completed 但释放 0 个对象，
  调用方据此判定环已清理，实际对象一直存活）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

模块级环与函数帧内的环结果相同。探针：

```al
import gc
class Node { next = void }
a = Node()
b = Node()
a.next = b
b.next = a
a = 0
b = 0
gc.collect("cycle")
println(gc.liveCount("Node"), gc.stats()["lastCollect"])
```

| 进程模式 | liveCount | lastCollect |
|---|---|---|
| `AL_GC_MODE=rc` | 0 | `{state: completed, kind: cycle, rounds: 2, freed: 2, ...}` |
| `AL_GC_MODE=full` | 0 | `{state: completed, kind: cycle, rounds: 2, freed: 2, ...}` |
| `AL_GC_MODE=cycle` | 2 | `{state: completed, kind: cycle, rounds: 1, freed: 0, ...}` |

仓库自带的 SPEC 守卫 `tests/SPEC/17_memory_governance/4_explicit_break/test_explicit_break.al` 在 cycle 模式下连续三次
运行均判负：

```
[AL3001] test_explicit_break.al:24:8: AssertionError: explicit collect reclaims the island: 2
```

该守卫在 rc 与 full 模式下通过。套件的 cycle 轮跳过 SPEC 套件，所以这一失败没有进入过套件结果。

非确定性说明：在负载较重的机器上（同机并行运行内存套件时）同一探针偶尔得到 freed 2。安静机器上 3 次运行均
为 freed 0。显式回收的结果依赖于自动回收轮次是否先运行过。

## 根因方向

`ExplicitCycleRound`（`lang/c/vm/gc_cycle.cc:316-338`）以根标记后的全部未标记对象为候选集，跳过带
`kBirthPinFlag` 的对象，注释写明"新生对象网保留从未被引用的临时对象"。自动回收轮次在取候选之前执行一次新生对象
修剪并更新纪元；显式轮次读取 `newbornEpoch_` 但不做修剪，刚离开新生网的环成员仍带出生标记，全部被跳过，候选集
为空，于是报告 completed、rounds 1、freed 0。自动轮次运行过一次之后出生标记被清除，显式回收才生效。需要以插桩
确认候选集大小与出生标记状态。

## 影响

依赖 `gc.collect("cycle")` 回收长生命周期环的程序在 `AL_GC_MODE=cycle` 下不回收任何环，且 `lastCollect.state`
为 completed，无法从统计面发现问题。

## 复现测试用例

`tests/gc/test_gc_cycle_mode_explicit_collect.al`（当前状态：`AL_GC_MODE=cycle` 下预期失败，rc=1；rc 与 full 模式下
通过）。

## 复现命令

```
cd <checkout>
AL_GC_MODE=cycle output/bin/al tests/gc/test_gc_cycle_mode_explicit_collect.al
AL_GC_MODE=cycle output/bin/al tests/SPEC/17_memory_governance/4_explicit_break/test_explicit_break.al
```

## 修复方向

显式环回收轮次在取候选集之前执行与自动轮次相同的出生对象修剪，或对带出生标记但已不可达且引用计数全部来自环内的
对象同样进入候选集。修复后把 `tests/SPEC/17_memory_governance` 的 cycle 轮纳入套件。

## 验收标准

1. 守卫在 rc、cycle、full 三种模式下均通过。
2. `tests/SPEC/17_memory_governance/4_explicit_break/test_explicit_break.al` 在 cycle 模式下通过。
3. gc 类目聚焦套件在三种模式下通过。
