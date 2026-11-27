# Issue #69: dict/set 未拒绝嵌套 list 键/元素（SPEC §18.6 明文 TypeError），身份 hash 下键变异后条目无法找回

- **分类**: VM / 容器语义
- **日期**: 2026-09-17
- **状态**: **resolved**（2026-09-18 开发方修复合入 2599f701；2026-09-19 审计方验收通过，守卫转正，见 tofix_issue_69_resolved.md）
- **风险等级**: 中

## 波及范围补记（2026-09-19，Windows 实机门槛期间发现）

契约修正后 `tests/gc/mem_suite/src/mem_gc_cycle_key_member.al` 的
`d[d] = 2`（dict 自引用作键）与 `s.add(inner)`（容器作 set 成员）两条
构环方式变为非法，mem_suite 降到 28/29，FAIL_CRASH 一项即该 TypeError。
此前双平台都把它误记为「mem_suite VmRSS 既有误判」，实际是这次修正的波及，
且 macOS/Windows 行为完全一致。已将该测试重写为合法等价构环（类实例键
背指针、类实例 set 成员背指针、dict 值槽自引用），mem_suite 29/29、
全量 910/910（提交 `2ad95e11`）。

## 现象

SPEC §18.6 明文「`dict`/`set` 不支持的键/元素类型（如嵌套 list）：`TypeError`」，
实现却在**所有入口**接受 list 键/元素，并以对象身份为 hash：

```al
dict([1, 2], 3)      # {[1, 2]: 3}   —— 应 TypeError
set([1, 2])          # {[1, 2]}      —— 应 TypeError
{[1, 2]: 3}          # 字面量同放行
d = {}; d[[1, 2]] = 3   # 下标写放行

# 身份 hash 的搁浅效应
k = [1, 2]
d[k] = "v"
d[[1, 2]]            # KeyError（内容相等但身份不同）
k.append(3)
d[k]                 # "v"  —— 条目跟随变异后的键，keys() 显示 [1, 2, 3]
```

## 复现测试用例

- `tests/dict/test_dict_list_key_reject.al`（当前 RED，预期失败守卫）

## SPEC 引用

- §18.6（12821）：`dict`/`set` 不支持的键/元素类型（如嵌套 list）→ `TypeError`；
- §10.1（4317）：「整数、浮点数、布尔值、字符串、类对象均可作为键」——
  封闭式清单不含 list。

## 源码证据

- `lang/c/vm/vm.cc:14088–14096`（`InstStoreSubscript` dict 分支）：任意 Slot
  直接作键，没有键类型校验；
- `dict()`/`set()` 构造与字面量路径同样没有校验。这些路径的哈希走 SlotHash 的
  对象身份：键变异后哈希不变，`d[k]` 仍命中旧条目；内容相等的新 list 键反而
  无法命中。

## 危害

- SPEC 明文要求拒绝而实现放行，键语义被污染；
- 身份 hash 配合可变键：内容相等查不到，键变异后原条目无法找回，
  delete 与遍历的行为难以推理。

## 修复方案建议

在 dict 键写入与 dict()/set() 构造/字面量入口复用统一键合法性检查
（int/float/bool/str/bytes/类对象；拒绝 list/dict/set/tensor 等容器键），
非法键抛 `TypeError`（信息给出合法键类型清单，参照 §10.1）。
