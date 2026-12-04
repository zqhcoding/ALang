# tofix_issue_145: for 循环变量与类属性重名时写读不对称（循环值对裸名不可见）

- **根因**: for-in 元素绑定创建实际局部槽（`localDeclNames` 有条目、循环头每轮
  StoreLocal 写入），但 CompileName 的 class-attribute 优先判定只豁免参数
  （argNames 遍历）。同名属性存在时，裸名读取一律解析到属性：循环体读 `x`
  得属性值、循环头写元素槽、循环后裸读仍得属性值（SPEC §5.2.2 的保留语义落空），
  写读目标不一致。复合赋值同理：augassign 存储侧 `classAttrRefs_` 命中即走
  this.attr，无视局部遮蔽。
- **修复**（`8d5d375e`，`lang/c/compiler/compiler.cc`）:
  ① CompileName 的 isClassAttr 判定：实际局部（`localDeclNames` 有条目，即 for-in
  元素/声明局部/参数）压过同名属性，裸读取解析到局部；仅内联属性名串
  （无 localDeclNames 条目）保持属性解析。
  ② augassign 存储侧加同条件：classAttrRefs_ 命中但存在实际局部绑定时保持
  局部槽位（`CurrentCode().localDeclNames.count(name) == 0` 才走 attr 存储）。
- **验证**: 守卫 `tests/class/test_class_forvar_shadow_attr_read.al`
  RED → GREEN（循环体读 [1,2,3]、循环后 x==3、属性不被改写）；聚焦回归
  class/basic/functions/control_flow/type_annot/module/error/exception
  **331/331 ×2 全绿**（类簇五单齐后的收口数字）；win-host 实机通过。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 README.md 7.7）
