# Issue #219 — [运行时 GC/高] 试探删除 island 误回收模块命名空间图（下游崩溃家族，四份 dump 闭环）

- **分类**: 运行时（GC 试探删除 × 模块系统引用锚点）——缺陷
- **风险**: **高**（活模块图被整图回收：活协程随后的模块符号读取/属性走查为 use-after-free；ASan 构建必崩，release 构建随机属性丢失/内存腐坏）
- **日期**: 2026-10-28（立案）/ 2026-10-29（修复落树）
- **状态**: **tofix → 已修复待全量门禁**（两个独立防御已同树：`07784cfc` 结构性锚点 kModuleNsFlag + `7389d154` 回收路径全局重定位（#217 侧）；取证层 `5ce84806` 使后续 dump 自证；守卫 `95f32259` / `95f32259` / tests/module/ns_guard_*）

## 观测行为（实测，全部离线符号化闭环）

四份崩溃 dump（两代构建，同签名）全部以同一前奏开始：gc 轮记录
`kind=collect freed=748 rc>0=748` —— **rc>0 只可能来自 CycleRound 的 island
回收**，即一整个 748 对象的"活图"被判死。随后 37-190ms 内进程 abort：

- **Face B**（无诊断构建 ×2）：abort 链
  `main → VM::Run → RunCoroUntilDone → RunCoroSlice → VM::InstLoadGlobal+1620
  → [ASan 运行时] → abort`（vm frame：`Widget::Bounds` / `CodeWidget::LineCount`
  读模块全局）。行级定案以崩溃构建（git fbcb3b8e 同源）重建后 atos 复核。
- **Face A**（含 [ATTRMISS] 诊断的构建 ×2）：abort 链同形，`InstLoadAttr+51460`；
  下游 ASan stderr 报告：`heap-use-after-free` 读 `obj->className`，
  **freed by: GcCollector::CycleRound()**（M:N worker 线程试探删除轮），
  **allocated by: VM::InitImportedModule**（`namespaceObj->className` —— 模块
  命名空间对象）。
- slab 段：127-128 页 mprotect-read-only（trap 层在效）+ `slab busts: none
  recorded`（ASan 信号 handler 先于自家 bust handler 接管）。

**定案过程的教训**：Face B 曾被错误符号化为 `InstDeclareVar+1940` ——
对重建后二进制用旧 dump 裸 pc 做 atos 映射产生幻影符号。该失效模式已被
`5ce84806` 结构性消除（dump 内嵌 dladdr 行内符号化 + LC_UUID +
`output/build_info.txt` 的 uuid→commit 台账）。

## 根因方向（已定案）

试探删除收集器无根集概念，存活判定 = `rc - internalIn > 0`。模块命名空间的
历史兜底锚点写明为"moduleCache_ 与 GC tracing"，但：

1. **GC tracing 在 cycle 模式从不运行**；
2. `cacheModule = (pairCount == 0)`：带初始化器对的 import（`import m(k=v)`）
   **不入 moduleCache_**；入口 root frame `cacheModule = false` 同样不入；
3. 帧与闭包对命名空间的 back-pointer 均为弱引用（遍历 refHeld=false）。

三者叠加：未缓存命名空间的全部真实引用都活在 GC 节点内部（帧槽、其他命名
空间的 attrs）。当一轮 island 把这些节点判死，顶层命名空间 `rc ==
internalIn` 被陪葬，island 级联吞掉整张 import 图（实测 748 对象）。活协程
唤醒后在已释放命名空间上继续 `InstLoadGlobal` / `InstLoadAttr` → UAF。
"是否损坏到查不到属性"取决于分配历史（Face B=ASan 崩溃面，Face A=诊断读取
踩尸面，下游=AttributeError 面），与 #137 形状的布局敏感性一致。

## 修复（两道独立防御 + 取证层）

1. `07784cfc` **结构性锚点**（本单主修复）：`kModuleNsFlag`（sweepGrace
   bit 7）在三个创建点打标（源码 import / 入口脚本 / 原生模块）；试探删除
   四处走查点（候选捕获、visit、slot/header 边）镜像 `IsInterned` 跳过——
   命名空间永不候选、永不入扫描图、永不 island。语义上命名空间本就是进程级
   生命周期，中途回收永远无用。
2. `7389d154`（#217 侧）：module frame 回收路径把全局重定位进命名空间
   attrs，消除"帧槽被池化复用即锚点蒸发"的源头。
3. `5ce84806` 取证层：ASan 报告内联入 dump、dladdr 行内符号化 + UUID 台账、
   常开 cycle-island 判定面包屑（island 成员数 + 命名空间成员的
   rc/internalIn/claimed）——once 崩溃零复现闭环。

## 影响分析

- 任何 import 密集的 M:N 长驻应用（TUI/agent 形态）在 GC 压力下可触发整图
  误回收；ASan 门禁恒崩、release 随机 AttributeError/腐坏，且随无关代码布局
  翻转（不可稳定规避）。

## 复现与验收

- 树内守卫：`tests/gc/test_gc_module_namespace_cycle.al`（未缓存 import +
  自引用容器 churn 驱动多轮试探删除 + 双锚点形状符号读取，默认/stress 双
  绿）；取证自守卫 `tests/gc/test_gc_forensics_dump_selfsufficiency.al`；
  #217 侧守卫 tests/module/ns_guard_*。
- 验收：`bash tests/run.sh --only gc,coroutine --double` 426/426 全绿
  （2026-10-29）；全量门禁随批次执行。
- 下游形状（需外部 checkout，路径取环境变量）：
  `AL_MEM_DEBUG=0 AL_MODULE_PATH=<atui-native-lib> <al-bin>
  <downstream-checkout>/tests/ut/ut_findstrip.al` —— 修复后不再 ASan 崩溃
  （AttributeError 功能面归 #217 车道跟踪）。
