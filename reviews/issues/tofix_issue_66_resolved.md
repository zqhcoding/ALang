# tofix Issue #66: min/max 跨类型排序与 sort() 统一（共享 typeRank 比较器）

- **修复**: 2026-09-18（提交 `fc44d17f`）
- **对应 issue**: `issue_66_list_minmax_typerank_20260917.md`
- **状态**: resolved（2026-09-19 审计方第二轮验收通过；首轮阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B 复验通过）

## 根因与修复

`HandleListMethod` 内三处比较器并存：sort() 显式 `typeRank`
（int=0, float=1, string=2, bool=3，符合 §8.7），min()/max() 直接比较
SlotType 枚举 tag 序（bool < int < float < str）。混合列表
`[3, 1.5, "b", true, "a", 2]` 的 min() 返回 true、max() 返回 "b"，既违反
§8.7 规则又与同一列表 sort() 的首/尾元素矛盾。

修复：把 sort 的 rank + 同类型值比较提取为文件级
`ListSortTypeRank` / `ListSortLess`，sort()（`std::stable_sort`）、
min()/max()（`std::min_element` / `max_element`）三者共用同一比较器。
空列表 IndexError 行为不变。

## 验证记录（开发方）

- 守卫 `tests/array/test_list_minmax_typerank.al` 转为通过（混合 min()==2、
  max()==true、与 sort 规则一致；同类型 min/max 不回归）。
- `test_list_methods_assert.al`（排序稳定性固定测试）、
  `test_builtin_iter_battery.al`（sorted 契约）无回归。
