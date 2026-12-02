# Issue #371: [vm·中] StoreAttrImm 越界静默丢弃属性写且漏 GC 注记；LoadAttrImm 异常类型/私有检查与基础路径不一致

- **分类**: VM 融合指令（属性访问）
- **风险**: 中（写静默丢失 + 仅经该路径形成的引用环在 cycle 模式不可回收；异常类型变化破坏 catch : AttributeError）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02。修复分四层：① StoreAttrImm 平坦写路径补齐通用 store 的 GC 纪律（weak 包裹/CycleInsertionCheck/NoteAttrValue）；② 两个融合 handler 在非对象接收者与布局未命中时按恢复出的符号索引回退通用 handler——LoadAttrImm 的类接收者 TypeError 与越界 RuntimeError 均变为带类名的 AttributeError，StoreAttrImm 越界不再静默丢写而是落到动态属性桶；③ RemapAttrFlatIdx 名字重映射失败改返回失效哨兵（原实现原样返回父布局索引，接收者布局错位时写同号异名槽）；④ 通用 load/store 的平坦快路径信任已记录索引前先校验该槽位仍叫此名（守卫 A/B 实证：陈旧条目缓存下 `this.w = 41` 把值写进接收者 z 槽、getattr 读回 z=41，修复后 w 动态落桶、z 保持 5，JIT 开/关双模式一致）。编译期 AttrImmFusionPass 把 `_` 前缀属性留在通用路径（私有检查所在）。守卫：tests/gc/test_gc_attr_cycle_method_store.al（仅经融合 store 成环的 candidacy 网）、tests/class/test_attr_imm_error_alignment.al（catch : AttributeError 对齐，旧二进制 TypeError/RuntimeError 判别）、tests/class/test_attr_imm_layout_fallback.al + stale_layout/ 夹具（陈旧布局两阶段子进程，旧二进制 z=41 判别）。焦点回归 17 类 820×3 轮 + stress/GC 三模式轮全绿）

## 现象

1. `StoreAttrImm`：flat 索引越界时**丢弃写并照常弹出两槽**（无错误）；漏 `NoteAttrValue`（attrsEverHeldGc 不置位 → cycle 收集器视为无环证据，`this.x = node` 形态的环不可回收）与 `CycleInsertionCheck`。基础路径两者都做。
2. `LoadAttrImm`：越界抛 RuntimeError（基础路径抛带 did-you-mean 的 AttributeError）；跳过 `_` 私有访问检查；不落 dict-sugar/字符串/异常/coro/class 接收者（变 TypeError/RuntimeError）。

## 影响

多态/鸭子类型场景下属性写静默丢失；GC 循环泄漏；catch 类型不再匹配。

## 修复方向

StoreAttrImm 越界回退基础路径（或抛 AttributeError 族）；补 NoteAttrValue + CycleInsertionCheck；LoadAttrImm 对齐基础路径异常与检查。守卫：跨类布局写丢断言、`this.x` 环回收（cycle 模式）、`catch : AttributeError` 匹配。
