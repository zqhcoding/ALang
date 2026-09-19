# Issue #66 — list.min()/max() 跨类型排序与 sort() 及 SPEC 规则矛盾

- **分类**: VM / 容器方法
- **日期**: 2026-09-17
- **状态**: **resolved**（2026-09-18 红方修复合入 fc44d17f；2026-09-19 蓝军验收通过，守卫转正，见 tofix_issue_66_resolved.md）
- **风险等级**: 中

## 现象

混合类型列表上 min()/max() 的跨类型排序采用 SlotType **枚举 tag 序**
（bool < int < float < str），与 sort() 的 SPEC 排序规则
**int < float < string < bool** 矛盾：

```al
lst = [3, 1.5, "b", true, "a", 2]
lst.sort()        # [2, 3, 1.5, a, b, true]   —— 符合 SPEC 规则
lst.min()         # true   —— 期望 2（int 最小）
lst.max()         # "b"    —— 期望 true（bool 最大）
[2, true].min()   # true   —— bool 反而最小
```

同一文件内两套跨类型排序并存；min 的结果甚至不是 sort 后的首元素。

## 复现测试用例

- `tests/array/test_list_minmax_typerank.al`（当前 RED，预期失败守卫）

## SPEC 引用

- §8.7（3544）：sort「排序规则：int < float < string < bool」；
- §8.7 min()/max()（3594 区）未单独定义跨类型规则——按同章一致性预期应与
  sort 同序。min/max 跨类型语义标注 spec-ambiguous，但与 sort() 的内部矛盾
  在任何定案下都应消除。

## 源码证据

- `lang/c/vm/vm.cc:2786–2802`（min）、`:2809–2825`（max）：比较器
  `if (a.Type() != b.Type()) return a.Type() < b.Type();` —— 直接用枚举 tag 序
  （`vm.h:100–103`：SlotBool, SlotInt, SlotFloat, SlotString, ...）；
- `lang/c/vm/vm.cc:2726–2758`（sort）：显式 `typeRank`（int=0, float=1,
  string=2, bool=3）—— 与 SPEC 一致。

## 危害

混合类型列表（来自 JSON/用户输入）取 min/max 得到类型错乱的结果且无报错。

## 修复方案建议

把 sort() 的 `typeRank` lambda 提为共享辅助函数，min/max 比较器改用同一
rank（同类型内保持现有 int/float/string/bool 比较）。同时建议所有者定案并
在 §8.7 min/max 行补记跨类型规则。
