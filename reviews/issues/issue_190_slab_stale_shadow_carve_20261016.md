# 190 — [vm/gc] 新 slab 页经 `::mmap` 绕过 ASan 拦截器继承陈旧毒 shadow：carve 交付的首槽带 f7（VM 构造期 use-after-poison，交互会话 1-in-N）

- **问题编号**: 190
- **问题分类**: GC 分配器 × ASan shadow 生命周期
- **风险等级**: 中高（ASan 构建启动/交互会话 1-in-N abort；release 不受影响——manual poison 仅 ASan 生效）
- **日期**: 2026-10-16
- **状态**: open（修复已落树待验收，见下）

## SPEC 中预期行为引用

`A_LANG_SPECIFICATION.md` §21.7（GC 对象分配：slab 槽位生命周期 live→freed→
handed out 必须伴随毒 shadow 的建立与解除成对）；§22.3（Slot/GC 分配器）。

## 现象（实测，下游 FA 交互会话 ASan 构建）

`StabilizeConstants → GcStringPool::Intern → GcNew<GcString>` 的构造写入
（SSO 24 字节）命中 f7 毒 shadow，WRITE of size 24，fault 槽位毒窗口恰为标准
free-poison 形态 [8..size)。触发于 VM 构造函数启动期（main 线程，无并发），
交互会话 1-in-N 概率（VA 布局相关）。

关键辅助证据：转储中 `thread cache lens: [1021,680]` 恰为两页（64B/96B）全部
槽位减去已交付者——即两页刚 carve、页内槽位经 SpliceToCache 全量进缓存。

## 根因（源码证据）

- `lang/c/vm/gc.h` AllocPage：`::mmap`（**绕过 ASan 拦截器**，注释意图 = 页面
  独立于 ASan 分配器避免 munmap 连带释放）。ASan 的手工毒按**地址**记录：
  `::mmap` 落在先前被毒过的虚拟范围（ASan 堆释放残留 fd/f7）时，新映射**继承
  陈旧毒 shadow**，且没有任何组件解除它；
- `CarveNewSlot`：slot 0 直接返回（**无 unpoison**），slot 1..N 经
  `SealSharedSlot` 封毒后进 freelist/缓存——缓存槽在 pop 时解除（MemDebugOn
  门控），但 slot 0 的交付路径（Refill carve 分支直返）没有对应解除；
- 两者叠加：新页 slot 0 带继承的陈旧毒交付 → 首个构造写入即 abort。
- 触发链与 #188 修复（bytes 常量 Intern，`2e98a3a6`）相关但非其缺陷：
  `StabilizeConstants → Intern` 只是当轮新增的分配调用点（栈上可见），根因在
  shadow 生命周期。

## 复现测试用例

- **守卫（已落盘）**：`tests/cache/test_string_const_cache_uaf.al`（`--double`
  两轮约定：冷编译 + 缓存命中各一次 VM 构造，正好压过修复的分配路径；ASan
  构建下此前可触发，修复后必须保持绿）；
- 等价现场：FA 冷/暖启动循环（用户命令）+ 放大器浸泡
  （stress+GC1+终端事件，`agent/fa_refill_av/fa_soak137.al` 驱动）。

## 修复（已落树）

1. AllocPage：mmap 后对整页 `AsanUnpoisonRange`（清除任何继承的陈旧 shadow；
   槽位生命周期随后的 seal/free 重建立 [8..size) 毒，语义不变）；
2. Refill carve 分支：slot 0 交付前显式解除 [8..size)（镜像 shared 分支的
   unpoison-before-canary-read 不变量）。

## 验证

- FA 冷/暖启动 ×12（ASan，poison_history_size 武装）0 崩；
- 放大器浸泡 ×2（ASan，253/184 轮，终端路径）0 崩 0 报告；
- （验收时补）全量套件三轮。

## 危害

ASan 构建下交互会话随机 abort（1-in-N）；release 构建不受影响（poison 为
no-op），但同一 VA 复用若未来引入其它 shadow 语义同样暴露。
