# Issue #67: `for k : d` 直接迭代字典未实现（SPEC §10.4 明文支持）

- **分类**: VM / 迭代协议
- **日期**: 2026-09-17
- **状态**: resolved（2026-09-18 开发方修复合入 605aee73；2026-09-19 审计方验收通过，守卫转正，见 tofix_issue_67_resolved.md）
- **风险等级**: 中

## 现象

```al
d = {"a": 1, "b": 2}
for k : d {        # TypeError: for-in requires a list, string, bytes, or
  <: k             #          iterator, got: object
}
```

SPEC §10.4 明文规定 `for k : d` 按插入序产出键，实现直接拒绝。
相关事实：`iter(d)` 可用并且产出键（`next()` 逐键返回、耗尽时抛 StopIteration），
说明迭代器协议已经存在，只是 for-in 的类型分发没有覆盖 dict 和 set。
`for x : s`（集合）同样被拒绝。SPEC §11 没有承诺集合可以直接迭代，这里只作为
设计缺口的备注记录。

## 复现测试用例

- `tests/dict/test_dict_for_in_direct.al`（当前 RED，预期失败守卫）

## SPEC 引用

- §10.4（4354）：「`keys()`/`values()`/`items()` 及 `for k : d` 均按条目
  首次插入的顺序产出」；
- §10.1（4319）插入序规则。

## 源码证据

- `lang/c/vm/vm.cc:13931–14057`（`InstForInAdvance`）的分发只接受
  list/string/bytes/iterator。dict 和 set 对象（SlotObject）落到
  「for-in requires a list, string, bytes, or iterator, got: object」这条 TypeError；
- `lang/c/vm/vm.cc:11040` 附近的 `iter` intrinsic 已经支持把 dict/set 转成 iterator。

## 危害

SPEC 明文写出的用法不可用，用户只能改写成 `d.keys()`，跨实现的可移植性因此受损。

## 修复方案建议

`InstForInAdvance` 对 dict/set 对象先走与 `iter()` 相同的迭代器适配路径，
或者由编译器把 `for k : dict` 脱糖为 `for k : d.keys()`。如果所有者定论为不支持，
就要同步修订 SPEC §10.4，删掉 `for k : d` 的表述。按 spec-first 原则，两种做法只能选一种。
