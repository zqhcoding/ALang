# Issue #217 — [运行时 GC·模块系统/高] 属性查找失败对调用路径与代码布局敏感（跨函数中转的构造链丢属性）

- **分类**: 运行时（GC × 模块系统 × 调用约定）——缺陷
- **风险**: **高**（属性查找在特定调用路径/分配布局下丢失；同族已有 #112/#113/#137/#144/#171/#188/#190）
- **日期**: 2026-10-28
- **状态**: resolved（根因：导入绑定存于帧本地存储，帧复用即失锚；修复：模块帧回收时将全局 re-home 进命名空间 attrs。详见文末补充章节 v3）

## 观测行为（实测，全部可复验）

下游 FreeAccess（master `cf6c4eb`）`tests/ut/ut_findstrip.al` 中，
`fa/editor.al:299` 抛 `AttributeError: object has no attribute
'OccurrenceHighlighter'`（`HL` 为 editor.al 顶部 `import highlight as HL`）。

**判别性 A/B（2026-10-28，纯 HEAD、全新缓存、同二进制同环境，各跑 6 轮）**：

| 变体 | 结果 |
|---|---|
| 原版：`TestReplRow → MakeStrip(true) → PV.PreviewPane().Init(cfg, {}, ED.EditorController().Init(...))` | **6/6 失败**，AttributeError 于 editor.al:299 |
| 同一构造表达式**内联**进 TestReplRow 的帧（不经 MakeStrip 中转），其余逐字相同 | **3/0 通过** |
| 直接 `import ../../fa/highlight` 后读 `HL.OccurrenceHighlighter` | **存在**（true） |

即：**属性存在、构造表达式逐字相同，仅"是否跨一层模块级函数中转"决定成败**。
仅跑 TestReplRow（第 1 次构造）即失败——与构造次数无关；完整套件中同一路径
前 4 个测试成功、第 5 个失败——与累计分配历史相关。

**布局敏感性**：对 findbar/preview 做与 editor.al、highlight.al 及该调用链
完全无关的小实现改动（新增三个回调闭包与一次 relayout 调用）后，同一测试
文件**由失败翻转为通过**（31/0）——代码布局/分配布局翻转故障落点，与 #137
（VM 布局敏感覆写）形状一致。该敏感性也解释了"独立最小样张难收敛"。

复现命令（下游仓库，部署版 al + ASAN 构建）：

```bash
cd <FreeAccess checkout> && rm -rf tests/ut/.alc .alc fa/.alc
AL_MEM_DEBUG=0 AL_MODULE_PATH=$HOME/repo/atui/native/lib \
  <alang checkout>/output/bin/al tests/ut/ut_findstrip.al
# → editor.al:299 AttributeError；连续 6 轮稳定复现
```

相邻观测（同日同套件）：`tests/ut/ut_menubar.al` 失败于**实例属性**查找
（`editor.al:298` `this.cfg.previewSelectionHighlight`——Config 实例的普通
属性，默认 true），即属性丢失不限于模块对象；e2e 侧 menubar/quit_probe/smoke
的 8 个行为断言失败大概率同根。另：首次以内存取证门默认开启运行时 watchdog
ring dump 崩溃（dump 路径由运行时打印于系统临时目录，依下游访问策略未读取）。

## 根因方向（按证据权重）

1. **跨函数中转的直接实参调用链上，被调方法的模块/实例属性解析错误**——
   `Ctor().Init(直接实参)` 作为实参表达式经一层模块函数中转时，Init 方法体
   内的全局（模块属性 `HL`）与实例属性（`this.cfg.*`）查找指向错误的绑定
   上下文；内联到调用帧则正确。与 #144/#171 的直接实参调用优化、#112 的
   闭包模块绑定同族；
2. 该错误绑定**按代码布局/分配历史翻转**（#137 形状）——GC 或栈帧布局决定
   损坏是否落到目标对象；
3. 纯 stdlib 形状样张（模块全局读取 + 跨函数 `Ctor().Init(直接实参)`）未复现，
   需要 FA 组件图的分配历史——建议 ALang 侧沿"直接实参调用 + 跨函数中转 +
   持续分配"三条轴收敛。

## 影响分析

- 任何"模块函数中转构造 + 持续分配"的下游应用都可能间歇丢属性——长驻 TUI
  应用（FA/TIDE）正是该形态，且故障随无关代码改动翻转（不可稳定规避）。

## 复现与验收建议

- 复现：上述 FA 套件命令（6/6 稳定）；判别对照（内联变体 3/0）见上表，
  ALang 侧可从"TestReplRow→MakeStrip→EditorController().Init(直接实参)"的
  字节码/调用约定差异入手（对照内联版的编译产物）。
- 修复验收：FA `tests/ut/ut_findstrip.al` 全绿（连续 3 轮，且不依赖无关文件
  的布局改动），FA 全套无回归。


---

## 补充描述 v2（2026-10-28 深夜：插桩定位后的机制链修正与当前定位）

> 三轮插桩（属性失败点 / 模块创建+回收括号 rc 轨迹 / 回收 island 全成员清点 +
> 按边普查含闭包 upvalue 分支标记 + 单对象 ref 轨迹追踪 + 引用历史环导出）之后，
> 机制链修正如下。此前 v1 补充中"导入绑定存储不持引用"的漂移假设**被轨迹证伪**
> （导入括号的 rc 轨迹逐操作自洽：1→2→1→2→3→4 平衡）；"命名空间对象永久化"的
> 修复方案已按评审意见**放弃**（违背"任何对象用完即可释放"的原则）。

### 1. 实测事实（全部可复验，ASAN 构建 + AL_ATTR_TRACE/AL_REF_REC）

1. **导入括号无漂移**：每个模块命名空间在回收括号处的 rc 轨迹
   （GcNew(1) → GcRef@206(2) → newborn 释放(1) → MakeObject(2) → GcUnref(1，
   prevRc=2 触发 purple 候选登记 + BufferCandidate 的收集器 pin 回 +1 → 2) →
   cache GcRef(3) → 绑定存储 attrs/LocalVars 拷贝(+1/+1) → 栈弹出(−1)）
   **逐操作平衡，无缺失**。v1 的"漂移在导入绑定存储"假设不成立。
2. **命名空间在快照时 rc=5**（扣除收集器快照 pin 后 n.rc=4）：真实持有者 =
   moduleCache_(1) + 入口绑定(1) + editor/preview/search 三个导入方绑定(3)
   ——与持有者集合一致，**导入后的初始状态正确**。
3. **回收轮的 island 成员（748 个）包含**：4 个 PreviewPane 实例（rc=2
   internalIn=2）、highlight 命名空间（rc=4 internalIn=4）、若干
   **HeapFrame（type=2，rc=1 internalIn=1——含 VM 正在执行的主根帧，
   crash dump 的 hf=0x10c1b0010 fn=PreviewPane::OnDraw 与 island 成员同族）**、
   大量 dict/list/闭包。
4. **highlight 的 4 条 internalIn 边全部是 `upv` 分支**：4 个 CodeEditor 实例
   的 attrs 持有 highlighter 闭包（`HL.OccurrenceHighlighter` 的返回闭包），
   闭包的 upvalue 捕获了 highlight 命名空间槽（`extSole && uv->refcount==1`
   时计为内部边）。
5. **正在执行的第 5 个测试的调用链**（运行帧 → pv → controller → editor →
   闭包 → ns）**没有被计入 internalIn**（运行帧不是候选、BFS 不可达）——若它
   在场，aliveness 传播会救活 highlight。实测它**不在场且没有被算作外部锚**
   ——n.rc=4 中没有运行链的持有单位。

### 2. 修正后的缺陷定性（v2b：island 成员清点后的最终版）

**候选子图把活的跨模块组件图拉进了 island**：岛成员（776 个）= 4 条
"死测试链"（PreviewPane rc=2 internalIn=2——组件自引用闭包使 pv 链成为
真环垃圾，试删判定本没错）→ 各自的 ctrl/EditorController → CodeEditor →
highlighter 闭包 → **upvalue 捕获的 highlight 命名空间**（4 条 `upv` 内部
边）+ 大量 churn 瞬态容器（dict/list，rc=1，正确回收对象）。整岛闭合
后 highlight-ns 的 4 个 rc 单位（moduleCache_ + 3 个导入方绑定）**不在
rc 中**——即导入括号之后、回收轮之前，这 4 个锚定单位被某个释放路径
消耗掉了（轨迹逐操作平衡 → 漂移发生在轨迹覆盖之外的两处可能：非 AL_MEM_DEBUG
运行下被豁免记录的 native 路径，或试删快照与真实 rc 的窗口交错）。
无环对象因此被并入"正确回收的真环垃圾岛"——**误回收的本质是锚定单位
缺失 + 试删数学无法区分**。

看护性推论：修复必须恢复锚定单位的会计完整性（找到消耗点），任何
"豁免/永久化"式修补都会掩盖同一消耗路径对其它对象的潜在影响。

### 3. 根因与修复（已落地）

**根因（module_import.cc:286 + slice.cc 回收路径）**：`import` 绑定编译为
`Inst_StoreLocal`——只写入模块初始化帧的 LocalVars，**从不进入命名空间
attrs**（与 Inst_StoreGlobal 路径不同）。帧被池化复用时
`ClearDeadFrame → vars.clear() → GcUnref` 释放绑定单位，命名空间随即只剩
moduleCache_ 与闭包捕获单元格持有；下游组件链（pv→controller→editor→
highlighter 闭包→ns 的 upvalue 捕获）死亡时，试删 island 数学恰好归零，
把仍被 moduleCache_ 锚定的命名空间一并误回收。

**修复（slice.cc 模块帧回收路径）**：帧交还前将模块帧 vars 中的全部全局
（含导入绑定）按 InstStoreGlobal 相同的键规则 re-home 进命名空间对象
attrs——导入绑定获得 attrs 持有的永久单位，帧可安全复用；试删数学中
锚定单位恒在场，误判不再可能。非 flag、不改变任何对象的可释放语义
（模块命名空间本就是 moduleCache_ 语义下的进程级存活对象）。

**看护用例**（tests/module/，stdlib-only standalone）：传递导入链 +
命名空间捕获闭包 + churn 驱动回收轮 + 全链存活断言
（test_module_ns_gc_lifecycle.al / test_module_ns_gc_cycle.al 及三个链模块）。

### 4. 复现命令（不变）

```bash
cd <freeaccess-checkout> && rm -rf tests/ut/.alc .alc fa/.alc
AL_MEM_DEBUG=0 AL_MODULE_PATH=<atui-checkout>/native/lib \
  <alang-checkout>/output/bin/al tests/ut/ut_findstrip.al
# → 6/6 稳定：fa/editor.al:299 AttributeError（ns 被回收后的 UAF/查找失败）
```
