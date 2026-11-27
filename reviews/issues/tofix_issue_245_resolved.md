# tofix_issue_245: list.unique() 按字符串形式去重，跨类型误合并

- **状态**: tofix（2026-11-02 修复落树，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_245_list_unique_tostring_dedup_20261102.md`；守卫 `tests/SPEC/9_list/7_methods/18_unique/test_method_unique.al`（跨类型组新增）

## 定案

`unique()` 以 `ToString(elem)` 为去重键，违反 SPEC 自身原则（§10.1 字典键、
§11.1 集合成员：不同类型相互独立）：`[1, 2, 2, "2", 1].unique()` 返回
`[1, 2]`（`"2"` 与 `2` 合并）、`[1, 1.0].unique()` 返回 `[1]`。SPEC §8.7.18
此前标注「已知缺陷」。

## 修复

`lang/c/vm/core/builtin/list_methods.cc` `unique` 分支：`unordered_set<string>`
改 `FlatHashSet<Slot, SlotHash, SlotEqual, SlabAlloc>`（与 set 成员同构的
类型化等值/内容哈希），并沿用 `IsLegalContainerKey` 语义：容器元素报引导性
TypeError（与 `set.add` 一致）。顺序保持元素首次出现的顺序不变；类实例按对象同一性
（set 同款）判定。

SPEC §8.7.18 的已知缺陷标注已移除，按新契约改写；SPEC 守卫同步更新。

## 验证

- SPEC 守卫：跨类型独立（int/str/float/bool 各自为成员）、容器元素拒绝、
  原纯 int 去重不回归；
- `bash tests/run.sh --only list,array,set,dict --spec --fresh` 全绿。
