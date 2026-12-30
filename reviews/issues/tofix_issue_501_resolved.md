# tofix_issue_501 — getattr/vars/原生 GetAttr 读 weak 属性解包为目标值

- **对应缺陷单**: `reviews/issues/issue_501_getattr_returns_weak_holder_20261217.md`
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: 2026-12-17 开发方修复，待审计方验收

## 根因

反射读取路径取属性槽后原样返回：`IntrAttr` 的 getattr 分支直接把 `FindObjectAttr` 的结果作为返回值，
`vars` 把 `it.Value()` 原样插入快照字典，`ApiGetAttr`（原生 `GetAttr`）把 flat 槽与动态属性槽原样交给
`ConvertVmSlotToLangSlot`。三处都没有经过 `WeakAttrUnwrap`，所以 `weak` 声明字段在这三条路上读到的
是内部 weakref 持有者对象，而点号读取路径（attr 指令）有解包，读写不对称。

## 修复内容

- `IntrAttr` 的 getattr 分支：返回前过 `WeakAttrUnwrap`，目标已死返回 `void`。
- `IntrSeq` 的 vars 分支：快照值先解包再插入；快照条目持有自己的引用单位，与普通容器拷贝一致，
  所以快照会延长目标的存活（与其他容器副本语义相同）。
- `ApiGetAttr`：flat 路径与动态属性路径都先解包再转换；原生读取方看到的是目标值。`WeakAttrUnwrap`
  从 private 提升为 public（module_api.cc 不是 VM 成员）。
- 规范中英文同步：原生 ABI 表的 `GetAttr` 行改为"`weak` 声明字段解包为目标值、目标已死返回 `void`"。

## 验证记录

- 守卫 `tests/gc/test_gc_weak_attr_reflection.al`：getattr/vars 存活时解析目标（tag 断言）、vars 快照
  延长存活、强引用与快照都丢弃后三条路径全部返回 `void`、点号读取行为不变；修复前 getattr/vars 返回
  `<object:weakref>`（实测），修复后守卫通过。
- gc、native_module、debug 三类聚焦回归（含 SPEC/UT/mem 子套件的七轮形态）：119×3 + 26 + 82×3 全绿。
- 修复过程中的守卫曾出现"死亡断言立即失败"的现象，定位为既有的悬空返回路径单位延迟释放族（守卫改为
  先搅动一轮再断言），非本次改动引入。

## 待审计方

- ASan 构建下跑一次本守卫与 gc 聚焦套件（快照解包涉及升级单位的取得与释放路径）。

## 2026-12-19 重新送验

2026-12-19 审计方验收退回的阻塞面（反射读取对非 weak 声明属性也无条件解包，`issue_530_weak_attr_reflection_asymmetry_20261219.md`）已修复：三条反射路径的解包按类声明的 weak 集合门控（`WeakAttrOn`），非 weak 声明属性原样返回。修复记录见 `reviews/issues/tofix_issue_530.md`。本单待随 #530 一并由审计方重新验收，ASan 维度的待审计方项不变。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/gc/test_gc_weak_attr_reflection.al` 直跑通过，ASan 构建下 rc、cycle、full 三种模式通过，无 AddressSanitizer 报告。
