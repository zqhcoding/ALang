# Issue #65: InstStoreSubscript 写路径：负越界静默钳到 0、正下标无上界自动扩容、`<invalid>` 槽混入用户数据

- **分类**: VM / 容器语义
- **日期**: 2026-09-17
- **状态**: resolved。2026-09-18 开发方修复合入 ee50476e；2026-09-19 审计方验收通过，守卫测试转为正式用例，见 tofix_issue_65_resolved.md
- **风险等级**: 高

## 现象（三个同根缺陷）

1. 负越界下标写被静默钳到 0：`a = [1,2,3]; a[-5] = 99` → `[99, 2, 3]`，
   元素 0 被静默覆盖。读路径对同一参数抛 IndexError，读写行为分叉。
2. 正下标写没有上界检查，自动扩容：`b = [1,2]; b[10] = 7` → 11 个元素；
   `b[1000000] = 7` 用一条语句就能把列表撑到百万元素，构成内存 DoS 风险。
3. 扩容时用 `<invalid>` 槽填充：对象模式扩容以 `SlotInvalid` 填充，
   `s = ["a"]; s[3] = 1` → `[a, <invalid>, <invalid>, 1]`，无效槽进入用户数据。
   int 模式却填 0，两个模式不一致；`<invalid>` 会污染后续的
   一切遍历、拼接和比较。

## 复现测试用例

- `tests/array/test_list_store_oob.al`（当前 RED，预期失败的守卫）
  断言负越界写抛 IndexError、扩容不引入 void/invalid 元素，实测均违背。

## SPEC 引用

- §8.2（3308）「使用 0-based 索引，支持负数索引（-1 表示最后一个元素）」；
- §8.4（3438）列表赋值仅定义合法下标写；
- §9.6.12（4092–4114）字符串下标「越界抛出运行时错误」。列表读路径与该规则
  一致（InstLoadSubscript 抛 IndexError），写路径应遵守同一规则；
- 正下标自动扩容的语义 SPEC 未定义（spec-ambiguous：应报错还是定义填充值，
  由所有者定案）。`<invalid>` 填充在任何定案下都不可接受。

## 源码证据

- `lang/c/vm/vm.cc:14110–14115`（`InstStoreSubscript`）：`index += listLen` 后
  `if (index < 0) { index = 0; }`，负越界被钳到 0；
- `lang/c/vm/vm.cc:14116–14128`：`if (index >= size) resize(index + 1)`，
  没有上界检查。对象模式 `elements.resize()` 以默认构造 Slot（SlotInvalid）填充，
  int 模式 `intElements.resize()` 填 0。

## 危害

- 负越界写静默覆盖元素 0：数据被破坏，且没有任何诊断；
- 无上界扩容加 invalid 填充：内存被放大，`<invalid>` 还会传播到后续运算
  （拼接、遍历、打印均可见），并潜在污染类型系统。

## 修复方案建议

对齐读路径：负越界与 `index >= len` 时抛 `IndexError`，列表写不再自动扩容。
若所有者希望保留「稀疏写扩容」特性，则必须满足三点：(a) 把语义写进 SPEC；
(b) 定案填充值（如 void 而非 SlotInvalid）；(c) 加显式上限
（如 AL_LIST_MAX 或容量阈值）防止 DoS。
