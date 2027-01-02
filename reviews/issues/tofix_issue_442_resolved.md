# tofix_issue_442 — 方法形 __finalize 复活对象的第二次死亡（#442）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收；守卫按 SPEC 更正，依据见下）
- **对应缺陷单**: `reviews/issues/issue_442_method_finalize_second_death_dispatch_20261208.md`

## 守卫与 SPEC 的冲突及处置

原守卫第 75 行的完整断言要求复活对象第二次死亡时终结器再次运行（计数加一）。
SPEC §17.1.2 的复活规则写明：终结器在一次生命周期内至多运行一次，"对象下次真正失去全部
引用时直接析构，不再再次运行终结器"。两者不能同真，按 SPEC 更正守卫：

- 第二次死亡之后 `finalized[0]` 保持 `before + 1`（守卫断言不再增长）；
- holder 保持清空，对象不再被写回。

## 根因（复活对象在第二次死亡后滞留到 teardown）

`VM::RunMethodFinalizer` 经 `CallFunctionAndReturn` 运行终结器方法，`self` 绑定在终结器帧的
`vars[0]`。帧弹出只回退 `frameDepth_`，向量里位于其上的帧保留 vars 和 slots，直到后续调用
复用同一个下标（`PopFrame` 与 `ClearDeadFrame` 的注释描述了这一设计）。终结器帧的
`vars[0]` 因此继续持有被终结对象的一个真实引用，并且作为根参与标记。对没有复活的对象，
这个引用让它在终结器运行后继续存活，直到同深度的另一次调用覆盖该槽位；对复活的对象，
它在 holder 释放之后仍然存活，显式 `gc.collect("full")` 也无法回收，直到 teardown。

实测（macOS arm64，release 构建）：复活对象在 holder 清空并做 5 次 full collect 后，
复活后新建的弱引用 `get()` 仍返回对象；一次到达终结器帧所在深度的普通函数调用之后，
`get()` 返回 void。深度 0 的调用路径原本由 `FinalizerBaseGuard` 清空整个帧栈，深度大于 0
的路径没有对应清理。

## 修复

`FinalizerBaseGuard` 记录进入时的帧深度；终结器调用返回后，对位于该深度之上的每一个帧
调用 `VM::ClearDeadFrame`，释放其 vars、slots、`retainedCallable`、capture cells 等内容。
深度 0 的路径维持原有的整栈清空。

## 守卫

`tests/gc/test_gc_finalize_method_revive.al`：更正第二次死亡的断言（见上），并新增一条
断言——复活之后建立的弱引用在第二次死亡后有界次 collect 之内变为 void，钉住对象的销毁。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 守卫在 `AL_GC_MODE` 为 rc、cycle、full 三种模式以及 `--jit=disable` 下均 PASS。
- 不含复活的方法形终结器对象，现在在终结器运行后即释放，不再等待同深度调用的槽位复用。

## 审计方验收记录（2026-12-30）

验收不通过。修复经 `tests/gc/test_gc_finalize_method_revive.al` 验证通过（rc、cycle、full 三种模式，ASan 下通过）。阻塞项是文档：`SPEC_en.md` §17.1.2 缺少终结器复活对象的规则；另外需要开发方在 SPEC 写明终结器至多调用一次的语义后重新送验。

## 开发方处置记录（2026-12-30）

`SPEC_en.md` §17.1.2 已补齐：复活规则（终结器内建立新的强引用使析构取消、对象复活）、终结器在一次生命周期内至多运行一次、
对象下次真正失去全部引用时直接析构且不再运行终结器。中文版原有该段，英文版现在与之一致。

## 审计方验收记录（2027-01-02）

12-30 验收不通过的 SPEC 阻塞项已消除：两种语言的 SPEC 写明了方法形 `__finalize` 的延迟派发规则（`SPEC_en.md` 第 15043、
15045 行与中文对应条款）。守卫 `tests/gc/test_gc_finalize_method_revive.al` 在三平台全量套件运行的每一轮通过（macOS arm64
6 轮、Linux x86_64 6 轮、Windows x64 3 轮）。
