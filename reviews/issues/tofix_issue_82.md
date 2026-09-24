# tofix Issue #82: 反射四件套绕过私有成员保护

- **修复**: 2026-09-24
- **对应 issue**: `issue_82_reflection_private_bypass_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

内建反射面（getattr/setattr/delattr/hasattr/vars/dir）在 intrinsic 分派
中直达 `FindObjectAttr`/`SetObjectAttr`/attrs 遍历，从不调用
`CheckPrivateAccess`；同一下标/属性指令路径却有模块/类两级运行时校验，
两条属性访问路径不对称，`_` 契约可被公开 API 完全绕过（含写入）。

修复（`lang/c/vm/vm.cc` + `vm.h`）：

1. 提取 `VM::IsInternalObjectAccess(obj)`：current frame 的 moduleObject
   即目标对象，或 `this`（LocalVars()[0]）即目标对象时为内部访问。
   `CheckPrivateAccess` 重构为使用该唯一允许表（行为不变）。
2. `getattr`：外部私有名 → 带 default 形态返 default（软探测，不泄露）；
   双参形态经 `CheckPrivateAccess` 抛 `AttributeError`（消息与属性指令
   一致，指认模块/成员）。
3. `setattr`/`delattr`：`SetObjectAttr`/`DelObjectAttr` 前置
   `CheckPrivateAccess`——外部篡改/删除私有状态被拒。
4. `hasattr`：外部私有名报 absent（bool false），存在性本身不泄露；
   内部访问照常探测。
5. `vars`/`dir`：按 issue 建议（剔除而非整体拒绝）对外部调用者剔除
   `_` 前缀名；内部调用者（模块自身/方法内 this）枚举保持完整。
6. SPEC §18.6 两处表格（类型与属性分类行 + 内建函数表）同步记载私有
   语义（抛错形态 + 枚举剔除），兑现「同步 SPEC §18.6」授权。

## 语义定案说明（验收关注点）

- 软/硬分界：**直接形态**（getattr 双参/setattr/delattr）= 硬隔离，抛
  `AttributeError`（与编译期 `.attr` 拒绝同向）；**探测/枚举形态**
  （getattr 带 default、hasattr、vars、dir）= 软呈现，不泄露存在性。
  依据：守卫用例第 2 段明确要求 default 形态返回 default 而非抛错。
- `E().frame_->moduleObject` / `this` 判定与属性指令的
  `CheckPrivateAccess` 允许表逐字一致；native 对象沿用既有
  `codes_[classCodeIndex]` 分型路径，无新增豁免。

## 验证记录（红方）

- 守卫 `tests/module/test_reflection_private_bypass.al` 转正（getattr
  读拒 / default 不泄露 / setattr 写拒且状态不变 / 类实例读写双拒）。
- `tests/builtin/test_builtin_new_interfaces.al`（公开名 hasattr/getattr/
  setattr 正用 + AttributeError MRO 可捕获）全绿。
