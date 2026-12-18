# tofix_issue_515 — 终结器复活后清除弱引用 dying 标志

- **对应缺陷单**: `reviews/issues/issue_515_resurrected_object_new_weakref_dead_20261218.md`
- **状态**: 2026-12-18 开发方修复，守卫同提交，待审计方验收

## 根因

弱引用 dying 标志（`kWeakDyingFlag`）在终结器运行前置位、节点同步清空；该标志只在 `FreeObject` 清除。
终结器复活使对象不再走到 `FreeObject`，标志在整个剩余生命周期内保持置位，升级入口一律拒绝——复活后
新建的弱引用也读到 `void`。

## 修复内容

两条复活路径在确认对象存活后清除 dying 标志：

- 原生终结器内联路径：`refcount > 0` 的复活分支补一次 `sweepGrace.fetch_and(~kWeakDyingFlag)`；
- 方法形终结器排队路径：`DrainPendingFinalizes` 在释放队列保留单位之后，`refcount > 0` 时同样清除。

旧弱引用保持失效（节点已在 dying 时刻清空，与主流一致）；标志清除在分片锁外进行，竞态方向只会多
拒绝一次升级，对象存活时后续升级都成立。cycle 模式下候选捕获窗口推迟弱侧清理，复活使旧弱引用保持
解析——模式相关行为，守卫以诊断输出记录，不作为断言契约。

## 验证记录

- 守卫 `tests/gc/test_gc_weakref_resurrect.al`：复活成立、复活对象可用、复活后新建弱引用解析、持有者
  释放后真实二次死亡；修复前 RED（新建弱引用解析失败），修复后 rc/cycle/full 三种模式多次通过。
- 修复探针实测（守卫同形态）：复活前旧弱引用 void（rc 模式）、新建弱引用修复前 false、修复后 true。
