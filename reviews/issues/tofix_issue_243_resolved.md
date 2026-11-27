# tofix_issue_243: 模块级 for-in 元素与 import 同名时遮蔽不恢复

- **状态**: tofix（2026-11-02 修复入库，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_243_forin_module_shadow_restore_20261102.md`；守卫 `tests/control_flow/test_forin_module_shadow_restore.al`

## 定案

模块顶层 `for path : xs` 时，元素复用 import 的既有符号槽位
（`FindSymbolIndex` 命中，`elemSymbolIsNew == false`）——既有的
`elemShadowsModuleNamespace` 恢复分支仅覆盖新符号形态，复用形态的每轮
元素 store 直接写进 import 槽位，循环后 `path` 持最后一次迭代值：
`path.toSlash(...)` 报 `TypeError: expected object or string slot`。
模块命名空间从此不可用（中风险等级）。

## 修复（改用槽值保存/恢复方案）

首个尝试（循环出口重发 `ImportModule` 恢复）在验证期撞上 RC 模型——
VM 模块缓存不持强引用，import 槽位是命名空间对象的唯一持有者，元素
store 已将其释放，re-import 引用已释放对象触发 SLABDEAD。定案方案：

- `lang/c/compiler/stmt_control.cc` 通用路径 + range 特化路径双站点：
  元素复用 import 槽位时，循环入口先把命名空间存入隐藏 temp
  （`__for_ns_<seq>_<name>`），循环出口 `LoadLocal(temp)` +
  `StoreLocal(elemIndex)` 存回——不触碰 import 机制，引用计数自动平衡
  （temp 在整个循环期间持有引用，命名空间始终不会被释放）；
- 循环体内元素遮蔽语义不变（body 读写仍解析到该槽位的元素值）。

SPEC §5.2.2 双语同步：模块级 import 遮蔽循环后恢复（原「已知限制」
移除）；函数内 import 保持既有例外记录。

## 验证

- 守卫：循环内元素遮蔽（seen=[7,8,9]）、循环后命名空间恢复
  （type==object、toSlash 分发）、range 特化路径同恢复、第二个
  import（json）同恢复；
- `bash tests/run.sh --only control_flow,module --fresh` 双轮全绿。
