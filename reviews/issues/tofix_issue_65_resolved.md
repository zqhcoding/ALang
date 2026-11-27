# tofix Issue #65: 列表下标写路径对齐读路径（负越界抛错 + 扩容填充定案 + 容量上限）

- **修复**: 2026-09-18（提交 `ee50476e`）
- **对应 issue**: `issue_65_list_store_oob_invalid_fill_20260917.md`
- **状态**: **resolved**（2026-09-19 审计方第二轮验收通过。首轮阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B（新旧版本对照）复验通过）

## 根因与修复

`InstStoreSubscript`（`lang/c/vm/vm.cc`）写路径三缺陷同根：

1. `index += listLen` 后 `if (index < 0) index = 0`：负越界写静默钳到 0，覆盖
   元素 0。读路径同参数抛 IndexError，读写分叉。
2. `index >= size` 时无上界 `resize(index + 1)`：单条语句即可把列表撑到任意大小。
3. 对象模式扩容以默认构造 Slot（SlotInvalid）填充：`<invalid>` 槽进入用户
   数据（int 模式填 0，两模式不一致）。

修复（按 issue 建议 A6 方案二「SPEC 化 + 填充值定案 + 上限」执行，与守卫固定的
行为一致。守卫断言 `s[2]="c"` 扩容保留、空隙不得为 void/invalid）：

- 负越界（归一化后 `index < 0`）抛 `IndexError("list index out of bounds: N")`，
  消息与读路径同形。
- 正越界扩容保留，空隙统一填 int 0（与 int 模式既有行为一致，杜绝
  SlotInvalid/void 进入数据）。
- 新增 `kListMaxElements = 1,000,000` 容量上限：超出抛 IndexError，异常下标
  得到有界诊断而非无界分配（1M 元素 = int 8MB / 对象 16MB 最坏情形）。

## 验证记录（开发方）

- 守卫 `tests/array/test_list_store_oob.al` 转正（负越界抛错、元素 0 不动、
  `s[2]="c"` 扩容为 3 且无 void 元素）。
- 探针：`a[-5]=99` 抛 IndexError 归一化值 -2；`b[999999]=7` 扩容成功
  （len=1000000、`b[500000]==0`）；`b[1000001]=7` 抛 IndexError（上限生效）；
  `tests/SPEC/8_list/4_assignment/test_list_assign.al` 与
  `test_list_methods_assert.al` / `test_list_slice_battery.al` 无回归。
