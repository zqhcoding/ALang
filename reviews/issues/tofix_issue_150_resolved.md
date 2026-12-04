# tofix_issue_150: 方法内出现同名成员读取后，裸属性写静默失效

- **根因**: 成员读取（`host.fm`）把 `fm` 以 `AddSymbol` 内联进方法符号池
  （LoadAttr/StoreAttr 的偏移复用符号池，但没有 `localDeclNames` 条目，也没有帧槽位）。
  CompileAssign 判断名字是否已是存量局部时使用普通池查找 `FindSymbolIndex(targetName)`，
  于是把这个内联条目误判为已有局部，`fm = t` 发射 `StoreLocalFast <idx>`，写入一个
  没有人读的槽位。属性因此保持原值，赋值之后连裸读取都取不到（读路径先查
  classAttrNames，仍然走 this.attr）。字节码证据是写为 StoreLocal、读为 LoadAttr，
  写和读的目标分叉。这违反 SPEC §7.5.7 的属性隐式写入等价性（`value = x`）。
- **修复**（`0a8a781d`，`lang/c/compiler/compiler.cc`）: CompileAssign 对 Name 目标的
  存量局部判定增加一条精确守卫：当名字是外围类的属性（`classAttrNames`），
  同时没有真实的局部绑定（`localDeclNames` 和参数里都没有）时，该池条目按不存在处理。
  写入因此落到 scope-chain 的 class 分支，经隐式 this 用 StoreAttr 存属性。
  前向引用与 eval/exec 的名字（同样没有 localDeclNames 条目）不受影响，
  因为它们不命中属性守卫，仍然走原路径。
- **验证**: 守卫 `tests/class/test_class_bare_write_member_read_shadow.al`
  由 RED 转为 GREEN（`a.fm == "from-host"`，`Run()` 返回 host 值）。最小复现矩阵
  （无成员读取、参数右值、调用右值等 10 种形态）的行为符合单据表格。
  回归期间发现首版守卫过宽：`FindRealLocalIndex` 让 forward-ref 与 eval 两个既有测试
  转为失败（`test_eval_complex.al`、`test_forward_ref_top_level.al`）。
  条件收窄为「属性成员并且非真局部」之后，两个测试都转为通过。
  聚焦回归 class/basic/functions/control_flow/type_annot/module 通过。
- **状态**: resolved（2026-10-08，同一会话兼任开发方与审计方，全量门禁见 README.md 7.7）
