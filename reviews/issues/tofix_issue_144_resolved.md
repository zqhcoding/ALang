# tofix_issue_144: 类方法内 NewObject 首实参为裸调用时整个实参表被静默丢弃

- **根因**: 类实例化（顺序初始化器）路径的形态选择器把「首实参为任意
  `Name(...)` 裸调用」判成遗留 `name(list)` 命名初始化器糖
  （compiler.cc `isNamedInitializer`，`argsList.values[0]->type == ExprType_Call &&
  function->type == ExprType_Name` 即命中）。`Inner(Get())` 因此被分类为
  「绑定属性 Get = ()」。`Get` 不是 Inner 的属性：属性序推循环里该绑定无处落位，
  `v` 回落默认值，对象以全默认值构造，实参表整体被静默丢弃（字节码证据：
  `Mk()` 只剩 `LoadGlobal Inner / LoadConst 0 / NewObject 1`，无任何 Get 调用）。
  违反 SPEC §7.5.7（裸调用在一切表达式位置等价 `this.Get()`）。
- **修复**（`b50abafd`，`lang/c/compiler/compiler.cc`）: 四处糖判定点统一加
  `legacySugarTarget` 属性成员守卫，即被调名必须是目标类的真实属性
  （本类 `ClassInfo.attrNames` 或导入类 `importedClassInits_` 初始化表）：
  ① 形态选择器 `isNamedInitializer`；② 导入类运行时 kw 路径选择器
  `argsHaveKwPairs`；③ 运行时 kw 对收集 `runKwPairs`；④ 命名模式收集器
  `userValues`。未命中属性的裸调用按普通位置实参求值。
- **验证**: 守卫 `tests/class/test_class_barename_method_call_direct_arg.al`
  RED → GREEN（`Mk().v == 7`）；`/tmp` 最小复现（`Inner(Get())` → 7）；
  遗留糖正向形态（`Contact(email("x"))`）与后续位置的内联类构造
  （`test_class_mixed_named_args.al`）保持原行为；聚焦回归
  class/basic/functions/control_flow/type_annot/module 仅剩当期其他 open 单的已知 RED。
- **状态**: resolved（2026-10-08 验收，红蓝由同一人兼任；全量门禁 1113+1097+246 见 README.md 7.7）
