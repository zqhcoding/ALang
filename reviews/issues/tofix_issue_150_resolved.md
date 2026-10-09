# tofix_issue_150 — 方法内出现同名成员读取后，裸属性写静默失效

- **根因**: 成员读取（`host.fm`）把 `fm` 以 `AddSymbol` 内联进方法符号池
  （LoadAttr/StoreAttr 偏移复用符号池，但无 `localDeclNames` 条目、无帧槽位）。
  CompileAssign 的存量局部判定用普通池查找 `FindSymbolIndex(targetName)`——
  把该内联串误判为已有局部，`fm = t` 发射 `StoreLocalFast <idx>` 写入无人读的
  槽位：属性保持原值，赋值后连裸读取都取不到（读路径先查 classAttrNames →
  仍走 this.attr）。字节码证据：写=StoreLocal、读=LoadAttr，写读目标分叉。
  违反 SPEC §7.5.7 属性隐式写入等价性（`value = x`）。
- **修复**（`0a8a781d`，`lang/c/compiler/compiler.cc`）: CompileAssign 的
  Name 目标存量局部判定加外科守卫——当名字是外围类的属性
  （`classAttrNames`）、无真局部绑定（`localDeclNames`/参数均无）时，
  该池条目按不存在处理：写入落穿到 scope-chain class 分支，经隐式 this
  StoreAttr 存属性。前向引用与 eval/exec 名字（同样无 localDeclNames 条目）
  不受影响（不命中属性守卫，保持原路径）。
- **验证**: 守卫 `tests/class/test_class_bare_write_member_read_shadow.al`
  RED → GREEN（`a.fm == "from-host"`，`Run()` 返回 host 值）；最小复现矩阵
  （无成员读取/参数右值/调用右值等 10 形态）行为符合单据表格；**回归期当场
  抓获首版守卫过宽**（`FindRealLocalIndex` 波及 forward-ref/eval 两个既有测试
  RED：`test_eval_complex.al`、`test_forward_ref_top_level.al`）→ 收窄为
  「属性成员 + 非真局部」复合条件后双双转绿；聚焦回归 class/basic/functions/
  control_flow/type_annot/module 通过。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 plan.md 7.7）
