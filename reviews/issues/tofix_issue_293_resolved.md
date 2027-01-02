# tofix_issue_293 — 类方法形态 `__finalize` 的延迟派发管线（#293）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-11-24 开发方修复完成，待审计方验收；同批引入的伙伴死引用回归已由 #325 修复）
- **对应缺陷单**: `reviews/issues/issue_293_class_method_finalize_never_fires_20261117.md`

## 根因

`CallFinalizer` 仅走 native-handle 注册路径，method 形态的 `__finalize` 从未执行
（SPEC §17.1.2 偏差）。

## 修复内容

按 2026-11-23 试探记录第 5 条实现延迟派发管线：

1. 级联打标（FinalizeOrDefer）：三处级联入口对 native 形态与无 finalizer 形态维持内联
   执行（native 分支提取为 RunNativeFinalizer，语义逐字不变）；method 形态让整个级联
   停车，队列持有按 GcRef 记账的 retain 单位，对象与属性槽原样保留，子图引用计数固定在
   不低于 1，任何 condemn 环节都触不到它。
2. 安全点排水（DrainPendingFinalizes）：RunCoroSlice 入口、dispatch cadence 门、
   RequestExplicitCollect 顶部三个触发点；每个条目在屏障外以嵌套调用执行方法体，随后
   释放队列单位让普通级联完成销毁；kPendingFinalizeFlag 兼作去重与存活标记。
3. 解析路径（VM::ResolveFinalizer）：动态属性闭包 → 类 flat 属性闭包 → 类方法表
   （含链接继承），全程不加锁；模块归属与内联派发同一规则；每类惰性缓存解析结果。
4. condemn 阶段语义：island 成员与死亡伙伴同轮批量销毁，维持 native 内联路径；
   EndSweep 停车条目先清已死伙伴的槽再入队。
5. 收尾排水（Run 尾部）：单线程窗口先排空既有队列，再由 QueueLiveMethodFinalizers
   入队并排空全表存活对象的 method 形态；exit()/panic 路径不执行 method 形态
   （native 形态照旧），为已记录限制。

## 守卫

`tests/SPEC/` 下 `test_finalize.al` 的 method 形态信号转 assert（断言触发恰好一次），
异常吞没分支保持。

## 验证记录（2026-11-24，macOS arm64）

- 守卫 rc=0；gc 聚焦套件 433/433 × 3 轮（vm_mechanics_rc 活性谷、refbalance 记账平衡、
  forensics_full ambig 收敛三项检查全部通过）。
- 同批引入的伙伴死引用回归（full 模式 method-finalize 提取保留同轮已释放伙伴属性槽）
  后经 #325 立单并修复。

## 审计方验收记录（2026-12-30）

验收不通过。行为与守卫通过（`tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al` 三种模式通过），阻塞项是文档：`SPEC_en.md` §17.1.2 仍写类方法形态尚未接通、终结器不得复活对象，与中文版和实现相反。英文版同步后重新送验。

## 开发方处置记录（2026-12-30）

`SPEC_en.md` §17.1.2 已按中文版同步：类内方法形态经延迟终结队列在下一个 mutator 安全点运行；终结器复活对象的规则；终结器
在一次生命周期内至多运行一次，对象下次真正失去全部引用时直接析构。

## 审计方验收记录（2027-01-02）

12-30 验收不通过的 SPEC 阻塞项已消除：两种语言的 SPEC 写明了方法形 `__finalize` 的延迟派发规则（`SPEC_en.md` 第 15043、
15045 行与中文对应条款）。守卫 `tests/gc/test_gc_finalize_method_revive.al` 在三平台全量套件运行的每一轮通过（macOS arm64
6 轮、Linux x86_64 6 轮、Windows x64 3 轮）。
