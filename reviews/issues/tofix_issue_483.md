# tofix_issue_483 — full 模式经闭包捕获变量的引用环可回收

- **状态**: tofix（2026-12-16 开发方修复，待审计方验收；缺陷单中的"cycle 与 full 都不回收"以 full
  模式为修复面，cycle 模式维持原有的试探删除语义，见下文）
- **对应缺陷单**: `reviews/issues/issue_483_closure_capture_cycle_not_reclaimed_20261216.md`

## 根因

缺陷单的定性方向成立，且定位到两处代码事实（缺陷单按"未定位"登记，本次补齐）：

1. 容器持有闭包、闭包又捕获容器时，容器的引用单位在闭包的收拢 upvalue 里（C++ 内存），闭包的引用
   单位在容器的 callable 槽里。full 模式的批量孤岛判定（`SweepBatchIslandVerdicts`）构建反向图时
   跳过 callable 槽，容器在反向图里没有任何持有者，被 KeepAlive 永久保留（带缓存不再重判）。缺陷单
   实测的"full 模式稳定全部残留"即此。
2. 即使反向图闭合，判定把容器判成可回收后，释放级联才让闭包与 upvalue 死亡（引用计数路径），已死
   upvalue 的 heapValue 仍持有容器一个真实单位；旧的"清扫后再重收"次序会在对象已释放后对这个单位
   做 GcUnref（对已释放内存解引用）。本次改为在清槽级联之后、FreeObject 之前重收失效 upvalue，
   释放发生在每个成员还带清扫 pin 时，单位释放被 pin 吸收。

## 修复

- `SweepBatchIslandVerdicts` 的反向图记录经闭包的边：源对象持有 callable 槽时，把闭包的收拢
  upvalue 目标记为源对象的边。未标记源使持有成为孤岛内部持有；已标记源落入反向行走既有的
  KeepAlive 分支，行为不变。
- full 轮的清扫释放路径在 `UnrefChildSlots` 与 `FreeObject` 之间调用 `ReapDeadUpvalues`。屏障下
  没有变更方线程，级联的销毁推迟到 EndSweep，轮内不会出现新的死 upvalue。
- cycle 模式的试探删除不受本次改动影响：cycle 轮没有 mark/sweep 面，闭包经边在 cycle 收集器里的
  处理维持原有语义（缺陷单的 cycle 列残留在时序上波动，属既有行为，另行定性不在本单范围）。

## 守卫

`tests/gc/test_gc_full_closure_cycle_reclaim.al`（新增）：列表、字典、类实例三个形状各 800 组
（容器持有捕获自己的闭包），丢弃后用显式 full 回收轮断言 live 收敛回基线。修复前 full 模式下
这三个形状全部残留（缺陷单实测约 4000/4000/2000），修复后收敛。显式回收轮在下一个安全点完成，
守卫在搅动与短等待后读取 live 并以轮数上限断言。

## 验证记录（macOS arm64，release 与 ASan 构建，2026-12-16）

- 修复前：守卫失败，三个形状在任意轮数后全部残留。
- 修复后：守卫通过，连续三次运行通过；`test_gc_upvalue_cycle`、`test_gc_full_self_edge_reclaim`
  与 native 闭包登记守卫全部通过；ASan 内存套件 30/30；gc 与 native_module 聚焦套件除一个与本
  改动无关的既有时长型失败（stress 轮预算，旧二进制同样超时）外全部通过。
