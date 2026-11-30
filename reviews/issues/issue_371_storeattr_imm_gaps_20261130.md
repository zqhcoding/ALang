# Issue #371: [vm·中] StoreAttrImm 越界静默丢弃属性写且漏 GC 注记；LoadAttrImm 异常类型/私有检查与基础路径不一致

- **分类**: VM 融合指令（属性访问）
- **风险**: 中（写静默丢失 + 仅经该路径形成的引用环在 cycle 模式不可回收；异常类型变化破坏 catch : AttributeError）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. `StoreAttrImm`：flat 索引越界时**丢弃写并照常弹出两槽**（无错误）；漏 `NoteAttrValue`（attrsEverHeldGc 不置位 → cycle 收集器视为无环证据，`this.x = node` 形态的环不可回收）与 `CycleInsertionCheck`。基础路径两者都做。
2. `LoadAttrImm`：越界抛 RuntimeError（基础路径抛带 did-you-mean 的 AttributeError）；跳过 `_` 私有访问检查；不落 dict-sugar/字符串/异常/coro/class 接收者（变 TypeError/RuntimeError）。

## 影响

多态/鸭子类型场景下属性写静默丢失；GC 循环泄漏；catch 类型不再匹配。

## 修复方向

StoreAttrImm 越界回退基础路径（或抛 AttributeError 族）；补 NoteAttrValue + CycleInsertionCheck；LoadAttrImm 对齐基础路径异常与检查。守卫：跨类布局写丢断言、`this.x` 环回收（cycle 模式）、`catch : AttributeError` 匹配。
