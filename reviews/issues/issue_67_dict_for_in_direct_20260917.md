# Issue #67 — `for k : d` 直接迭代字典未实现（SPEC §10.4 明文支持）

- **分类**: VM / 迭代协议
- **日期**: 2026-09-17
- **状态**: **resolved**（2026-09-18 红方修复合入 605aee73；2026-09-19 蓝军验收通过，守卫转正，见 tofix_issue_67_resolved.md）
- **风险等级**: 中

## 现象

```al
d = {"a": 1, "b": 2}
for k : d {        # TypeError: for-in requires a list, string, bytes, or
  <: k             #          iterator, got: object
}
```

SPEC §10.4 明文 `for k : d` 按插入序产出键；实现直接拒绝。
相关事实：`iter(d)` 可用且产出键（`next()` 逐键、耗尽抛 StopIteration），
说明迭代器协议已存在，仅 for-in 的类型分发未覆盖 dict/set。
`for x : s`（集合）同样被拒——SPEC §11 未承诺集合直接迭代，属设计缺口备注。

## 复现测试用例

- `tests/dict/test_dict_for_in_direct.al`（当前 RED，预期失败守卫）

## SPEC 引用

- §10.4（4354）：「`keys()`/`values()`/`items()` 及 `for k : d` 均按条目
  首次插入的顺序产出」；
- §10.1（4319）插入序规则。

## 源码证据

- `lang/c/vm/vm.cc:13931–14057`（`InstForInAdvance`）分发仅接受
  list/string/bytes/iterator；dict/set 对象（SlotObject）落到
  「for-in requires a list, string, bytes, or iterator, got: object」TypeError；
- `lang/c/vm/vm.cc:11040` 区（`iter` intrinsic）已支持 dict/set → iterator。

## 危害

SPEC 明文写法不可用；用户被迫改写 `d.keys()`，跨实现可移植性受损。

## 修复方案建议

`InstForInAdvance` 对 dict/set 对象先走与 `iter()` 相同的迭代器适配路径
（或编译器对 `for k : dict` 脱糖为 `for k : d.keys()`）。若所有者定案不支持，
则需同步修订 SPEC §10.4 删除 `for k : d` 表述（spec-first 二选一）。
