# Issue #356: [vm·高] 原生持有引用泄漏/UAF 家族（RetainObject 语义 + 迭代器 pin 释放缺失）

- **分类**: 模块 API（原生持有引用生命周期）
- **风险**: 高（逐元素/逐调用单调泄漏；先销毁者触发另一持有者悬垂）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30，四项中三项落地、一项核实为非缺陷。1. RetainObject 改真实计数（gRetainedCallResults 集合→计数 map，每持有者独立 pin）——findIter 双迭代器 UAF 关闭，快照取键适配；ReleaseObject 重构：retainer 命中路径独立于 freed-guard（消费性 sink 不再压制 retain 的配对释放），registry 按次配对增删。2. 迭代器助手：ApiListIter/ApiDictIter/ApiSetIter 的元素释放统一 ReleaseIterElemLangSlot（GcUnref 与 NativeHeldRefsRemove 配对 + 异常路径先释放再重抛）。3. 原生迭代器机制：产出值经 producedHandout 传递至值安顿点（for-in 入栈/嵌入对/收集容器）后消费（ConsumeIteratorProducedRef，不走 call-scope freed 集防跨作用域地址复用压制）——walk 元组/match 的逐个产出 pin 泄漏关闭，串行 full-mode 金丝雀普查 leak=0；GC stress 组合下的普查 islands 分离至 reviews/issues/issue_418_stress_census_walk_islands_20261130.md。4. debug.locals：金丝雀核实 frame dict 由 VM 侧 frame-info 缓存持有（可达、有界），普查 leak=0，非缺陷不改。5. fs.walk：产出元组不再额外 RetainObject（item 创建引用随 producedHandout 交接，dirs/files retain/release 配对保留）。守卫 `tests/gc/test_gc_native_pinned_leaks.al`：full-mode 金丝雀 census 零泄漏臂 + findIter 双迭代器跨销毁矩阵；gc/re/debug 焦点回归全轮绿）

## 现象

1. **fs.walk**：每个产出元组 `RetainObject(item)`（以及 dirs/files 的创建引用）无一释放路径，留存集合仅在 VM 退出清空 → 遍历多少目录泄漏多少列表（RSS 单调增长）。
2. **re.findIter**：两个迭代器共享一次 `RetainObject(regexObj)`（集合插入语义使第二次为 no-op），先销毁者的 `ReleaseObject` 使引用计数归零释放对象，另一迭代器下次步进使用悬垂指针。
3. **debug.locals**：每次调用 `GetFrameInfo` 返回的字典无释放路径（`DebugWhere` 走 ListAppend 消费而 locals 不消费）。
4. **ApiListIter/ApiDictIter**：正常路径对元素 `GcUnref` 但漏 `NativeHeldRefsRemove`（注册表持续标记 → 收集器永不回收）；回调内抛出时当前元素 pin 也不释放。

## 影响

长驻进程按调用次数/遍历规模单调泄漏；#2 是 UAF 面。

## 根因方向

`RetainObject` 是集合插入语义（同对象只记一次），与"每持有者一次 Release"的调用约定不匹配；迭代器/读取器助手缺少对称释放。

## 修复方向

RetainObject 改为真实计数（或在头文件契约中写明集合语义并修正误用方）；fs.walk 改为 yield 时移交所有权（借 `MakeList` 创建引用 + 文档化）；findIter 每迭代器独立 retain（计数语义后自然成立）或复制 pattern 而不持对象；debug.locals 显式释放；迭代器助手补 `NativeHeldRefsRemove` 与异常安全（try/catch 或 RAII）。守卫：walk/locals 循环 N 次后 gc.liveCount 不增长；findIter 双迭代器生命周期矩阵；迭代回调抛异常后注册表清零。
