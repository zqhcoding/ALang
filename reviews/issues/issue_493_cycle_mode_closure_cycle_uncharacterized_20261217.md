# Issue #493: [GC/定性] cycle 模式对容器-闭包引用环的回收行为未定性

- **分类**: GC（cycle 收集器；经闭包 upvalue 持有的引用在候选判定与试探删除中的处理）。
- **风险**: 低。cycle 是诊断模式，生产默认的 rc 模式按设计不回收环；同类环在 full 模式已修复（#483）。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-18 开发方定性收口，non-issue：试探删除的闭包边规则实测正确；批量探针
  的残留归属 `reviews/issues/issue_517_cycle_mode_batch_strand_wrapper_datachild_20261218.md`）

## 定性结论（2026-12-18 实测）

本单的定性问题（"试探删除把闭包捕获的单位当作外部引用是否有意为之"）已回答：**有意为之且实现
正确**。`gc_cycle.cc` 的边解析对 callable 槽解析到 upvalue 边：callable 被岛内节点唯一持有
（refcount==1）且 upvalue 被该闭包唯一持有（refcount==1）时，经闭包的边计为内部边；共享持有时计
外部（保守方向）。根命名 census 明确不把捕获值当根（ClosureRootSink 的 Upvalue/Cell/Callable 钩子
为空），避免钉死不可达闭包的捕获。

实测证据（macOS arm64 Release，AL_GC_MODE=cycle）：

- 对批量探针的全部被访问环节点全量打印判定数学：每个环 `rcSnap=1 internalIn=1 mathDead=1`——
  经闭包的边**被正确计为内部边**，环被正确识别为死岛。
- 单环（无批次）必回收；健康交错下的批次整批回收（2000 环 freedTotal=2000 量级的轮次实测）。
- self-list 对照形状持续正常回收。

批量探针的时序相关残留**不属于收集器**：滞留批的真实持有者是记账列表的原始 List 节点（Object
包装层销毁后经 DeferDataChildRelease 延迟释放链滞留，rc=0 + kDestroyDeferredFlag 卡死、2000 个
元素单位永不释放），环判定在这些真实外部单位面前保守存活，方向正确。该滞留面已单独立
`reviews/issues/issue_517_cycle_mode_batch_strand_wrapper_datachild_20261218.md`（含复现命令、
backtrace 证据与修复方向）。

## SPEC 17.2.3 对齐

"显式 collect 在任意模式下均可回收环"对收集器本身成立（闭包环的判定与回收实测正确）；滞留批的
不回收源于本单之外的延迟释放链缺陷（#517），不构成收集器的边界。SPEC 无需按"设计限制"改写；
#517 修复后该条对全部形状成立。

## 处置

按 non-issue 关闭。定性过程中沉淀的两项诊断增强随本结论保留：`gc.retainers`/`gc.auditObject` 的
heapFrame 持有者帧身份与具体持有槽位输出（`gc_diag.cc` 的 `HeapFrameHolderDetail`），以及容器
持有者的元素数输出。
