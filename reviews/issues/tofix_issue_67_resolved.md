# tofix Issue #67: for k : d 直接迭代字典（按插入序产出键）

- **修复**: 2026-09-18（提交 `605aee73`）
- **对应 issue**: `issue_67_dict_for_in_direct_20260917.md`
- **状态**: **resolved**（2026-09-19 审计方第二轮验收通过；首轮阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B（新旧两种构建的对照）复验通过）

## 根因与修复

SPEC §10.4 明文 `keys()`/`values()`/`items()` 及 `for k : d` 均按条目首次插入
顺序产出，但 `InstForInAdvance` 只接受 list/string/bytes/iterator，dict/set
一律 TypeError（而 `iter(d)` 可用：迭代协议已存在，只是分发未覆盖）。

修复：`InstForInAdvance` 对 dict 对象把隐藏 idx 局部直接用作游标，按
OrderedHashMap 的稠密插入序条目存储定位第 cursor 条活跃条目并产出键：

- 不创建迭代器对象：即使循环源每轮重新求值（简单 Name 源的既有形态），
  游标仍单调推进，不会重启遍历；
- 活跃条目数每轮重读，与列表路径的 live-view 语义一致；
- set 直接迭代维持拒绝（SPEC §5.2.2 封闭形态清单未承诺，`iter(s)` 路径
  保留）。for-in 错误消息更新为
  `for-in requires a list, string, bytes, dict, or iterator`。

## 守卫/文档同步（在案）

- 阶段 5 测试 `tests/control_flow/test_forin_dict_set_reject.al` 曾断言
  「dict/set for-in 必抛 TypeError」；#67 按 SPEC §10.4 使 dict 直接迭代
  转正，该测试按 tofix 流程同步：dict 段改为插入序迭代断言（含空 dict
  零次迭代），set 段维持 TypeError 断言不变。
- SPEC §5.2.2「可迭代对象」由四种形态扩为五种（新增 Dict 行）并同步
  错误消息文本；§10.4 无需改动（本修复即向其收敛）。

## 验证记录（开发方）

- 守卫 `tests/dict/test_dict_for_in_direct.al` 转正（`for k : d` 键序
  "abc"；`d2` 求和 30）；同步后的 `test_forin_dict_set_reject.al` 全过。
- `test_dict_methods_battery.al`、`test_builtin_iter_battery.al`、
  `test_late_binding_pin.al`、control_flow 全目录无回归。
